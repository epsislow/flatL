#include "flat_native_mod.h"
#include "flat_dblm_runtime.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_dblm_key_query.h"
#include "flat_dblm_key_segments.h"
#include "flat_dblm_key_match.h"
#include "flat_dblm_binary_json.h"
#include "flat_json_binary.h"

#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include <stdint.h>

typedef struct DblmJsonPathProfile {
    unsigned format;
    uint64_t calls;
    uint64_t load_us;
    uint64_t parse_us;
    uint64_t modify_us;
    uint64_t stringify_us;
    uint64_t store_us;
    uint64_t total_us;
    uint64_t source_bytes;
    uint64_t replacement_bytes;
} DblmJsonPathProfile;

static DblmJsonPathProfile dblm_json_path_profile;
static int dblm_json_path_profile_registered;

static uint64_t dblm_json_path_now_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000) +
           (uint64_t)ts.tv_nsec / UINT64_C(1000);
}

static void dblm_json_path_profile_report(void) {
    const DblmJsonPathProfile *p = &dblm_json_path_profile;
    if (!p->calls) return;
    fprintf(stderr,
        "DBLM-JSON-PATH-PROFILE|op=set_path|format=%u|calls=%llu|load_total_us=%llu|"
        "parse_total_us=%llu|modify_total_us=%llu|stringify_total_us=%llu|"
        "store_total_us=%llu|total_us=%llu|avg_total_us=%llu|"
        "source_bytes=%llu|replacement_bytes=%llu\n",
        p->format,
        (unsigned long long)p->calls,
        (unsigned long long)p->load_us,
        (unsigned long long)p->parse_us,
        (unsigned long long)p->modify_us,
        (unsigned long long)p->stringify_us,
        (unsigned long long)p->store_us,
        (unsigned long long)p->total_us,
        (unsigned long long)(p->total_us / p->calls),
        (unsigned long long)p->source_bytes,
        (unsigned long long)p->replacement_bytes);
}

static int dblm_json_path_profile_enabled(void) {
    const char *value = getenv("FLAT_DBLM_JSON_PATH_PROFILE");
    if (!value || !value[0] || value[0] == '0') return 0;
    if (!dblm_json_path_profile_registered) {
        if (atexit(dblm_json_path_profile_report) != 0) return 0;
        dblm_json_path_profile_registered = 1;
    }
    return 1;
}

static int dblm_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason && reason != ctx->panic_detail)
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static uint64_t dblm_task_id(const FlatNativeCtx *ctx) {
    return ctx && ctx->task_bridge ? ctx->task_bridge->task_id : 0;
}

static int dblm_lmdb_fail(FlatNativeCtx *ctx, const char *fallback, int code) {
    if (ctx && ctx->external_error && code)
        (void)flat_external_error_set(ctx->external_error, "lmdb", ctx->panic_detail,
                                      1, code, 0, 0);
    return dblm_fail(ctx, ctx && ctx->panic_detail[0] ? ctx->panic_detail : fallback);
}

static int dblm_split_args(const char *src, char *buf, size_t buf_sz,
                           char **args, int max_args, int *out_count) {
    size_t n;
    char *p, *start;
    int depth = 0, quote = 0, escape = 0, count = 0;
    if (!src || !buf || !buf_sz || !args || !out_count) return -1;
    n = strlen(src);
    if (n >= buf_sz) return -1;
    memcpy(buf, src, n + 1);
    start = buf;
    for (p = buf;; ++p) {
        char ch = *p;
        if (quote) {
            if (escape) escape = 0;
            else if (ch == '\\') escape = 1;
            else if (ch == quote) quote = 0;
        } else if (ch == '\'' || ch == '"') quote = ch;
        else if (ch == '(' || ch == '[' || ch == '{') depth++;
        else if (ch == ')' || ch == ']' || ch == '}') { if (--depth < 0) return -1; }
        else if ((ch == ',' && depth == 0) || ch == '\0') {
            char *part;
            if (quote || depth != 0 || count >= max_args) return -1;
            if (ch) *p = '\0';
            part = flat_native_trim(start);
            if (!part[0]) return -1;
            args[count++] = part;
            if (!ch) break;
            start = p + 1;
        }
        if (!ch) break;
    }
    *out_count = count;
    return 0;
}

static int dblm_parse_id(FlatNativeCtx *ctx, const char *expr, uint32_t *out) {
    FlatValue v;
    double n;
    if (!ctx || !expr || !out || flat_native_parse_expr(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER)
        return -1;
    n = flat_number_as_f64(&v);
    if (n < 1 || n > 4294967295.0 || n != (double)(uint32_t)n) return -1;
    *out = (uint32_t)n;
    return 0;
}

static int dblm_value_view(FlatNativeCtx *ctx, const FlatValue *v,
                           const void **out_data, size_t *out_len) {
    if (!ctx || !v || !out_data || !out_len) return -1;
    if (v->tag == VAL_STR_INLINE) {
        *out_data = v->u.ins.bytes;
        *out_len = v->u.ins.len;
        return 0;
    }
    if (v->tag == VAL_STR_REF) {
        const uint8_t *p = flat_pool_read(ctx->pool, v->u.ref_id, out_len);
        if (!p) return -1;
        *out_data = p;
        return 0;
    }
    return -1;
}

static int dblm_parse_key(FlatNativeCtx *ctx, const char *expr,
                          FlatValue *value, const void **data, size_t *len) {
    if (flat_native_parse_expr(ctx, expr, value) != 0 ||
        dblm_value_view(ctx, value, data, len) != 0 || *len == 0) return -1;
    return 0;
}

static void dblm_record_lmdb_error(FlatNativeCtx *ctx, int code) {
    if (ctx && ctx->external_error && code)
        (void)flat_external_error_set(ctx->external_error, "lmdb", ctx->panic_detail,
                                      1, code, 0, 0);
}

#define DBLM_QUERY_DEFAULT_MAX_CANDIDATES UINT64_C(262144)
#define DBLM_QUERY_DEFAULT_MAX_BYTES (UINT64_C(64) * 1024u * 1024u)

static int dblm_parse_open_options(FlatNativeCtx *ctx, const char *expr,
                                   uint64_t *map_size, uint64_t *max_candidates,
                                   uint64_t *max_bytes, uint64_t *journal_max_entries,
                                   uint64_t *journal_max_bytes, unsigned *key_tag_mode, unsigned *numeric_key_index, unsigned *index_cache, unsigned *json_format) {
    FlatValue options;
    int count = 0, i, rc = -1;
    unsigned seen = 0;
    int key_tag_mode_seen = 0;
    *map_size = 0;
    *max_candidates = DBLM_QUERY_DEFAULT_MAX_CANDIDATES;
    *max_bytes = DBLM_QUERY_DEFAULT_MAX_BYTES;
    *journal_max_entries = 0;
    *journal_max_bytes = 0;
    *key_tag_mode = 0;
    *numeric_key_index = 0;
    *index_cache = 1u;
    *json_format = 0u;
    memset(&options, 0, sizeof options);
    if (flat_native_parse_rhs(ctx, expr, &options) != 0 || options.tag != VAL_OBJECT ||
        flat_obj_len(ctx->coll, options.u.coll_id, &count) != 0 || count > 9) goto done;
    for (i = 0; i < count; ++i) {
        const char *key = NULL;
        FlatValue value;
        double number;
        uint64_t parsed;
        unsigned bit;
        memset(&value, 0, sizeof value);
        if (flat_obj_entry_at(ctx->coll, options.u.coll_id, i, &key, &value) != 0 ||
            !key || value.tag != VAL_NUMBER) goto done;
        if (strcmp(key, "mapSize") == 0) bit = 1u;
        else if (strcmp(key, "queryMaxCandidates") == 0) bit = 2u;
        else if (strcmp(key, "queryMaxBytes") == 0) bit = 4u;
        else if (strcmp(key, "rebuildJournalMaxEntries") == 0) bit = 8u;
        else if (strcmp(key, "rebuildJournalMaxBytes") == 0) bit = 16u;
        else if (strcmp(key, "keyTagMode") == 0 || strcmp(key, "keyTagsMode") == 0) bit = 32u;
        else if (strcmp(key, "numericKeyIndex") == 0) bit = 64u;
        else if (strcmp(key, "indexCache") == 0) bit = 128u;
        else if (strcmp(key, "jsonFormat") == 0) bit = 256u;
        else goto done;
        if ((seen & bit) && bit != 32u) goto done;
        seen |= bit;
        number = flat_number_as_f64(&value);
        if (number < 0.0 || number != number || number > 9007199254740991.0 ||
            number != (double)(uint64_t)number ||
            (number == 0.0 && bit != 8u && bit != 16u && bit != 32u && bit != 64u && bit != 128u && bit != 256u)) goto done;
        parsed = (uint64_t)number;
        if (bit == 1u) {
            if (parsed > (uint64_t)SIZE_MAX) goto done;
            *map_size = parsed;
        } else if (bit == 2u) {
            if (parsed > UINT32_MAX) goto done;
            *max_candidates = parsed;
        } else if (bit == 4u) {
            if (parsed > (uint64_t)SIZE_MAX) goto done;
            *max_bytes = parsed;
        } else if (bit == 8u) {
            *journal_max_entries = parsed;
        } else if (bit == 16u) {
            *journal_max_bytes = parsed;
        } else if (bit == 32u) {
            if (parsed > 1u || (key_tag_mode_seen && *key_tag_mode != (unsigned)parsed)) goto done;
            *key_tag_mode = (unsigned)parsed;
            key_tag_mode_seen = 1;
        } else if (bit == 64u) {
            if (parsed > 1u) goto done;
            *numeric_key_index = (unsigned)parsed;
        } else if (bit == 128u) {
            if (parsed > 1u) goto done;
            *index_cache = (unsigned)parsed;
        } else {
            if (parsed > 2u) goto done;
            *json_format = (unsigned)parsed;
        }
    }
    rc = 0;
done:
    flat_native_parse_rhs_release(ctx, &options);
    return rc;
}

int flat_native_dblm_open(FlatNativeCtx *ctx) {
    char buf[2048], path[FLAT_DBLM_PATH_MAX], *args[2];
    int count, code = 0;
    FlatValue value;
    const void *bytes;
    size_t len;
    uint64_t map_size = 0, query_max_candidates = DBLM_QUERY_DEFAULT_MAX_CANDIDATES;
    uint64_t query_max_bytes = DBLM_QUERY_DEFAULT_MAX_BYTES;
    uint64_t rebuild_journal_max_entries = 0, rebuild_journal_max_bytes = 0;
    unsigned key_tag_mode = 0, numeric_key_index = 0, index_cache = 1u, json_format = 0u;
    uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        (count != 1 && count != 2) || flat_native_parse_expr(ctx, args[0], &value) != 0 ||
        dblm_value_view(ctx, &value, &bytes, &len) != 0 || !len || len >= sizeof path ||
        memchr(bytes, 0, len) != NULL)
        return dblm_fail(ctx, "dblm.open.args");
    if (count == 2 && dblm_parse_open_options(ctx, args[1], &map_size, &query_max_candidates, &query_max_bytes,
                                &rebuild_journal_max_entries, &rebuild_journal_max_bytes, &key_tag_mode, &numeric_key_index, &index_cache, &json_format) != 0)
        return dblm_fail(ctx, "dblm.open.options");
    if (numeric_key_index && !key_tag_mode) return dblm_fail(ctx, "dblm.open.numeric_key_index_requires_key_tags");
    memcpy(path, bytes, len); path[len] = '\0';
    ctx->panic_detail[0] = 0;
    if (flat_dblm_open_ex_cache_format(ctx->dblm, path, map_size, query_max_candidates, query_max_bytes,
                                rebuild_journal_max_entries, rebuild_journal_max_bytes, key_tag_mode, numeric_key_index,
                                index_cache, json_format, &id, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) {
        dblm_record_lmdb_error(ctx, code);
        return dblm_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dblm.open.failed");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)id);
}

int flat_native_dblm_close(FlatNativeCtx *ctx) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &id) != 0) return dblm_fail(ctx, "dblm.close.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_close(ctx->dblm, id, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.close.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_begin(FlatNativeCtx *ctx) {
    char buf[512], *args[2];
    int count, code = 0, readonly = 0;
    uint32_t db_id, tx_id;
    FlatValue mode_value;
    const void *mode_bytes;
    size_t mode_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        (count != 1 && count != 2) || dblm_parse_id(ctx, args[0], &db_id) != 0)
        return dblm_fail(ctx, "dblm.begin.args");
    if (count == 2) {
        if (flat_native_parse_expr(ctx, args[1], &mode_value) != 0 ||
            dblm_value_view(ctx, &mode_value, &mode_bytes, &mode_len) != 0)
            return dblm_fail(ctx, "dblm.begin.mode");
        if (mode_len == 4 && memcmp(mode_bytes, "read", 4) == 0) readonly = 1;
        else if (!(mode_len == 5 && memcmp(mode_bytes, "write", 5) == 0))
            return dblm_fail(ctx, "dblm.begin.mode");
    }
    ctx->panic_detail[0] = 0;
    if (flat_dblm_begin(ctx->dblm, db_id, readonly, dblm_task_id(ctx), &tx_id,
                        ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.begin.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)tx_id);
}

int flat_native_dblm_set(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int count, code = 0;
    uint32_t id;
    FlatValue key_value, data_value;
    const void *key, *data;
    size_t key_len, data_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        flat_native_parse_expr(ctx, args[2], &data_value) != 0 ||
        dblm_value_view(ctx, &data_value, &data, &data_len) != 0)
        return dblm_fail(ctx, "dblm.set.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_set(ctx->dblm, id, dblm_task_id(ctx), key, key_len, data, data_len,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.set.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dblm_parse_db_key(FlatNativeCtx *ctx, char *buf, char **args,
                             uint32_t *id, FlatValue *key_value,
                             const void **key, size_t *key_len) {
    int count;
    if (dblm_split_args(ctx->inner, buf, 4096, args, 2, &count) != 0 || count != 2 ||
        dblm_parse_id(ctx, args[0], id) != 0 ||
        dblm_parse_key(ctx, args[1], key_value, key, key_len) != 0) return -1;
    return 0;
}

typedef struct DblmGetViewContext {
    FlatNativeCtx *ctx;
    FlatValue result;
    const char *error;
} DblmGetViewContext;

static int dblm_get_view_to_json(const void *stored, size_t stored_len, void *user) {
    DblmGetViewContext *state = (DblmGetViewContext *)user;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    size_t capacity, json_len = 0;
    char *json_text;
    int stringify_rc;
    if (!state || !state->ctx || (!stored && stored_len != 0)) return -1;
    if (stored_len > (SIZE_MAX - 64u) / 6u) {
        state->error = "dblm.get.binary_value";
        return -1;
    }
    memset(&doc, 0, sizeof(doc));
    memset(&root, 0, sizeof(root));
    if (flat_json_binary_open_fast(&doc, stored, stored_len) != 0 ||
        flat_json_binary_root(&doc, &root) != 0) {
        flat_json_binary_close(&doc);
        state->error = "dblm.get.binary_corrupt";
        return -1;
    }
    capacity = stored_len * 6u + 64u;
    json_text = (char *)malloc(capacity);
    if (!json_text) {
        flat_json_binary_close(&doc);
        state->error = "dblm.get.memory";
        return -1;
    }
    stringify_rc = flat_dblm_bjson_stringify_view(&root, json_text, capacity, &json_len);
    flat_json_binary_close(&doc);
    /* Preserve the established STRING boundary: old decode/stringify measured
     * its result with strlen(), so embedded NUL terminates the public text. */
    if (stringify_rc == 0) json_len = strlen(json_text);
    if (stringify_rc != 0) {
        free(json_text);
        state->error = "dblm.get.stringify";
        return -1;
    }
    if (json_len <= FLAT_INLINE_STR_MAX) {
        if (flat_value_set_str_inline(&state->result, json_text, json_len) != 0) {
            free(json_text);
            state->error = "dblm.get.memory";
            return -1;
        }
        free(json_text);
    } else {
        uint32_t ref_id;
        if (flat_pool_alloc_take(state->ctx->pool, json_text, json_len, &ref_id) != 0) {
            free(json_text);
            state->error = "dblm.get.memory";
            return -1;
        }
        if (flat_value_set_str_ref(&state->result, ref_id) != 0) {
            flat_pool_release(state->ctx->pool, ref_id);
            state->error = "dblm.get.memory";
            return -1;
        }
    }
    return 0;
}

int flat_native_dblm_get(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    unsigned json_format = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.get.args");
    if (flat_dblm_json_format(ctx->dblm, id, &json_format) != 0)
        return dblm_fail(ctx, "dblm.get.handle");
    ctx->panic_detail[0] = 0;
    if (json_format == 1u) {
        DblmGetViewContext state;
        memset(&state, 0, sizeof(state));
        state.ctx = ctx;
        if (flat_dblm_get_view(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                               dblm_get_view_to_json, &state, &found,
                               ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) {
            if (code != 0) return dblm_lmdb_fail(ctx, "dblm.get.failed", code);
            return dblm_fail(ctx, state.error ? state.error : "dblm.get.view_failed");
        }
        if (found) {
            flat_value_release(ctx->coll, ctx->pool, ctx->out);
            *ctx->out = state.result;
        } else {
            flat_value_release(ctx->coll, ctx->pool, ctx->out);
            flat_value_set_null(ctx->out);
        }
    } else {
        if (flat_dblm_get(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                          ctx->out, ctx->pool, &found,
                          ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
            return dblm_lmdb_fail(ctx, "dblm.get.failed", code);
    }
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

/* DBLM JSON path operations. The path grammar is intentionally narrower than
 * JSON_QUERY: '$', .property, [index], and the operation-specific [<]/[>]. */
typedef struct DblmPathPart {
    int kind; /* 1=property, 2=index, 3=first, 4=last */
    int index;
    char key[FLAT_OBJ_KEY_MAX + 1];
} DblmPathPart;

static int dblm_path_parse(const char *s, size_t n, DblmPathPart *parts,
                           int cap, int *out_n) {
    size_t i = 0;
    int count = 0;
    if (!s || !parts || !out_n || n == 0 || s[0] != '$') return -1;
    i = 1;
    while (i < n) {
        DblmPathPart *p;
        if (count >= cap) return -1;
        p = &parts[count]; memset(p, 0, sizeof(*p));
        if (s[i] == '.') {
            size_t start, len;
            i++; start = i;
            if (i < n && s[i] == '"') {
                /* Quoted property names use JSON string escaping. */
                char tmp[FLAT_OBJ_KEY_MAX + 1]; size_t w = 0;
                i++;
                while (i < n && s[i] != '"') {
                    unsigned char c = (unsigned char)s[i++];
                    if (c == '\\') {
                        if (i >= n) return -1;
                        c = (unsigned char)s[i++];
                        if (c == 'n') c='\n'; else if (c=='r') c='\r';
                        else if (c=='t') c='\t';
                    }
                    if (w >= FLAT_OBJ_KEY_MAX || c == 0) return -1;
                    tmp[w++] = (char)c;
                }
                if (i >= n || s[i++] != '"') return -1;
                memcpy(p->key, tmp, w); p->key[w] = 0;
            } else {
                while (i < n && s[i] != '.' && s[i] != '[') i++;
                len = i - start;
                if (!len || len > FLAT_OBJ_KEY_MAX ||
                    !(isalpha((unsigned char)s[start]) || s[start] == '_')) return -1;
                { size_t k; for (k = 1; k < len; ++k)
                    if (!(isalnum((unsigned char)s[start + k]) || s[start + k] == '_')) return -1; }
                memcpy(p->key, s + start, len); p->key[len] = 0;
            }
            p->kind = 1;
        } else if (s[i] == '[') {
            size_t start; unsigned long v = 0;
            i++; start = i;
            if (i < n && (s[i] == '<' || s[i] == '>')) {
                p->kind = s[i] == '<' ? 3 : 4; i++;
                if (i >= n || s[i++] != ']') return -1;
            } else {
                if (i >= n || !isdigit((unsigned char)s[i])) return -1;
                while (i < n && isdigit((unsigned char)s[i])) {
                    unsigned d = (unsigned)(s[i++] - '0');
                    if (v > ((unsigned long)INT_MAX - d) / 10u) return -1;
                    v = v * 10u + d;
                }
                if (i >= n || s[i++] != ']' || (i - start > 2 && s[start] == '0')) return -1;
                p->kind = 2; p->index = (int)v;
            }
        } else return -1;
        count++;
    }
    *out_n = count; return 0;
}

static int dblm_path_get_value(const FlatValue *root, const DblmPathPart *p,
                               int n, FlatStringPool *sp, FlatCollectionPool *cp,
                               FlatValue *out) {
    FlatValue cur = *root; int i;
    for (i=0;i<n;i++) {
        if (p[i].kind == 1) {
            if (cur.tag != VAL_OBJECT || flat_obj_get(cp, cur.u.coll_id, p[i].key, &cur) != 0) return 1;
        } else if (p[i].kind == 2) {
            int len;
            if (cur.tag != VAL_LIST || flat_list_len(cp, cur.u.coll_id, &len) != 0 ||
                p[i].index >= len || flat_list_get(cp, cur.u.coll_id, p[i].index, &cur) != 0) return 1;
        } else return -1;
    }
    *out = cur; (void)sp; return 0;
}

static int dblm_path_modify_rec(const FlatValue *node, const DblmPathPart *p,
                                int n, int at, int op, const FlatValue *value,
                                FlatStringPool *sp, FlatCollectionPool *cp,
                                FlatValue *out) {
    const DblmPathPart *part = &p[at];
    int last = at == n - 1;
    uint32_t id;
    FlatValue child, changed;
    if (last) {
        if (part->kind == 1 && node->tag == VAL_OBJECT) {
            int exists = flat_obj_get(cp, node->u.coll_id, part->key, &child) == 0;
            if (op == 1) {
                if (flat_obj_set_copy(cp, sp, node->u.coll_id, part->key, value, &id) != 0) return -1;
            } else {
                if (!exists || flat_obj_remove_copy(cp, sp, node->u.coll_id, part->key, &id) != 0) return -1;
            }
            return flat_value_set_object(out, id);
        }
        if (node->tag != VAL_LIST) return -1;
        if (part->kind == 2) {
            int len;
            if (flat_list_len(cp, node->u.coll_id, &len) != 0 || part->index >= len) return -1;
            if (op == 1) {
                if (flat_list_set_copy(cp, sp, node->u.coll_id, part->index, value, &id) != 0) return -1;
            } else if (flat_list_remove_at_copy(cp, sp, node->u.coll_id, part->index, &id) != 0) return -1;
        } else if (part->kind == 3 || part->kind == 4) {
            int len;
            if (op == 1) {
                if (part->kind == 3) {
                    if (flat_list_prepend_copy(cp, sp, node->u.coll_id, value, &id) != 0) return -1;
                } else if (flat_list_push_copy(cp, sp, node->u.coll_id, value, &id) != 0) return -1;
            } else {
                if (flat_list_len(cp, node->u.coll_id, &len) != 0 || len == 0) return -1;
                if (flat_list_remove_at_copy(cp, sp, node->u.coll_id, part->kind == 3 ? 0 : len - 1, &id) != 0) return -1;
            }
        } else return -1;
        return flat_value_set_list(out, id);
    }
    if (part->kind == 1 && node->tag == VAL_OBJECT) {
        if (flat_obj_get(cp, node->u.coll_id, part->key, &child) != 0) return -1;
        if (dblm_path_modify_rec(&child, p, n, at + 1, op, value, sp, cp, &changed) != 0) return -1;
        if (flat_obj_set_copy(cp, sp, node->u.coll_id, part->key, &changed, &id) != 0) return -1;
        return flat_value_set_object(out, id);
    }
    if (part->kind == 2 && node->tag == VAL_LIST) {
        int len;
        if (flat_list_len(cp, node->u.coll_id, &len) != 0 || part->index >= len ||
            flat_list_get(cp, node->u.coll_id, part->index, &child) != 0) return -1;
        if (dblm_path_modify_rec(&child, p, n, at + 1, op, value, sp, cp, &changed) != 0) return -1;
        if (flat_list_set_copy(cp, sp, node->u.coll_id, part->index, &changed, &id) != 0) return -1;
        return flat_value_set_list(out, id);
    }
    return -1;
}

static int dblm_json_text_has_value(const char *s, size_t n) {
    size_t i;
    if (!s || !n) return 0;
    for (i = 0; i < n; ++i) {
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') return 1;
    }
    return 0;
}

static int dblm_path_load_root(FlatNativeCtx *ctx, uint32_t id,
                               const void *key, size_t key_len,
                               unsigned json_format, FlatValue *root,
                               int *found, size_t *source_len) {
    int code = 0;
    const void *stored = NULL;
    size_t stored_len = 0;
    char *text = NULL;
    int rc;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_get(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                      ctx->out, ctx->pool, found, ctx->panic_detail,
                      sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.getPath.read", code);
    if (!*found) return 0;
    if (dblm_value_view(ctx, ctx->out, &stored, &stored_len) != 0 ||
        stored_len == SIZE_MAX) return -1;
    if (source_len) *source_len = stored_len;
    if (json_format == 1u) {
        /* The stored value may live in ctx->pool. Decoding allocates strings
         * in that same pool, so keep the input bytes stable while it runs. */
        unsigned char *binary_copy = (unsigned char *)malloc(stored_len ? stored_len : 1u);
        if (!binary_copy) return -1;
        if (stored_len) memcpy(binary_copy, stored, stored_len);
        rc = flat_dblm_bjson_decode(binary_copy, stored_len, ctx->pool, ctx->coll, root);
        free(binary_copy);
        return rc == 0 ? 0 : -1;
    }
    /* Format 0 is JSON text and must not contain embedded NUL. FLJ1 is a
     * binary envelope and necessarily contains zero bytes in its header. */
    if (memchr(stored, 0, stored_len) != NULL ||
        !dblm_json_text_has_value((const char *)stored, stored_len)) return -1;
    text = (char *)malloc(stored_len + 1u);
    if (!text) return -1;
    memcpy(text, stored, stored_len); text[stored_len] = 0;
    rc = flat_json_parse(text, root, ctx->pool, ctx->coll);
    free(text);
    return rc == 0 ? 0 : -1;
}

static int dblm_path_parse_arg(FlatNativeCtx *ctx, const char *expr,
                               DblmPathPart *parts, int *part_count) {
    FlatValue v; const void *bytes; size_t len;
    if (flat_native_parse_expr(ctx, expr, &v) != 0 ||
        dblm_value_view(ctx, &v, &bytes, &len) != 0 ||
        (v.tag != VAL_STR_INLINE && v.tag != VAL_STR_REF) ||
        (len && memchr(bytes, 0, len))) return -1;
    return dblm_path_parse((const char *)bytes, len, parts, 128, part_count);
}

static int dblm_path_output_json(FlatNativeCtx *ctx, const FlatValue *value,
                                 size_t capacity) {
    char *text; size_t len; int rc; FlatValue result;
    if (capacity < 128u) capacity = 128u;
    text = (char *)malloc(capacity); if (!text) return -1;
    rc = flat_json_stringify(value, ctx->pool, ctx->coll, text, capacity);
    if (rc != 0) { free(text); return -1; }
    len = strlen(text);
    if (len <= FLAT_INLINE_STR_MAX) rc = flat_value_set_str_inline(&result, text, len);
    else { uint32_t rid; rc = flat_pool_alloc_copy(ctx->pool, text, len, &rid); if (!rc) rc = flat_value_set_str_ref(&result, rid); }
    free(text); if (rc != 0) return -1;
    flat_value_release(ctx->coll, ctx->pool, ctx->out); *ctx->out = result;
    *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_dblm_get_path(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int count, found = 0, pn = 0, rc, code = 0, i;
    uint32_t id;
    FlatValue key_value, root, selected;
    const void *key, *stored = NULL;
    size_t key_len, stored_len = 0, source_len = 0;
    unsigned json_format = 0;
    DblmPathPart parts[128];

    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        dblm_path_parse_arg(ctx, args[2], parts, &pn) != 0)
        return dblm_fail(ctx, "dblm.getPath.args");
    if (flat_dblm_json_format(ctx->dblm, id, &json_format) != 0)
        return dblm_fail(ctx, "dblm.getPath.handle");
    memset(&root, 0, sizeof root);
    memset(&selected, 0, sizeof selected);

    if (json_format == 1u) {
        FlatJsonBinaryDoc doc;
        FlatJsonBinaryValue cur, next;
        FlatJsonBinaryType type;
        memset(&doc, 0, sizeof doc);
        ctx->panic_detail[0] = 0;
        if (flat_dblm_get(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                          ctx->out, ctx->pool, &found, ctx->panic_detail,
                          sizeof ctx->panic_detail, &code) != 0)
            return dblm_lmdb_fail(ctx, "dblm.getPath.read", code);
        if (!found) { *ctx->io_status = FLAT_IO_OK; return flat_value_set_null(ctx->out); }
        if (dblm_value_view(ctx, ctx->out, &stored, &stored_len) != 0 ||
            flat_json_binary_open_fast(&doc, stored, stored_len) != 0 ||
            flat_json_binary_root(&doc, &cur) != 0) {
            flat_json_binary_close(&doc);
            return dblm_fail(ctx, "dblm.getPath.binary_corrupt");
        }
        for (i = 0; i < pn; ++i) {
            if (flat_json_binary_type(&cur, &type) != 0) { rc = -1; break; }
            if (parts[i].kind == 1) {
                if (type != FLAT_JSON_BINARY_OBJECT) rc = 1;
                else rc = flat_json_binary_object_get(&cur, parts[i].key,
                                                       strlen(parts[i].key), &next) == 0 ? 0 : 1;
            } else if (parts[i].kind == 2) {
                if (type != FLAT_JSON_BINARY_ARRAY) rc = 1;
                else rc = flat_json_binary_array_get(&cur, (uint64_t)parts[i].index, &next) == 0 ? 0 : 1;
            } else rc = -1;
            if (rc != 0) break;
            cur = next;
        }
        if (i != pn) {
            flat_json_binary_close(&doc);
            if (rc == 1) { *ctx->io_status = FLAT_IO_OK; return flat_value_set_null(ctx->out); }
            return dblm_fail(ctx, "dblm.getPath.path");
        }
        if (stored_len > (SIZE_MAX - 128u) / 8u ||
            flat_dblm_bjson_decode_view(&cur, ctx->pool, ctx->coll, &selected) != 0) {
            flat_json_binary_close(&doc);
            return dblm_fail(ctx, "dblm.getPath.decode");
        }
        flat_json_binary_close(&doc);
        source_len = stored_len;
    } else {
        if (dblm_path_load_root(ctx, id, key, key_len, json_format,
                                &root, &found, &source_len) != 0)
            return dblm_fail(ctx, "dblm.getPath.invalid_json");
        if (!found) { *ctx->io_status = FLAT_IO_OK; return flat_value_set_null(ctx->out); }
        rc = dblm_path_get_value(&root, parts, pn, ctx->pool, ctx->coll, &selected);
        if (rc == 1) { *ctx->io_status = FLAT_IO_OK; return flat_value_set_null(ctx->out); }
        if (rc != 0) return dblm_fail(ctx, "dblm.getPath.path");
    }
    if (source_len > (SIZE_MAX - 128u) / 8u)
        return dblm_fail(ctx, "dblm.getPath.size");
    if (dblm_path_output_json(ctx, &selected, source_len * 8u + 128u) != 0)
        return dblm_fail(ctx, "dblm.getPath.stringify");
    return 0;
}

static int dblm_require_json_format1(FlatNativeCtx *ctx, uint32_t id,
                                     const char *reason) {
    unsigned json_format = 0;
    if (flat_dblm_json_format(ctx->dblm, id, &json_format) != 0)
        return dblm_fail(ctx, "dblm.context");
    if (json_format != 1u)
        return dblm_fail(ctx, reason);
    return 0;
}

static int dblm_flat_value_is_json(const FlatValue *v) {
    if (!v) return 0;
    switch (v->tag) {
    case VAL_NULL: case VAL_BOOL: case VAL_NUMBER:
    case VAL_STR_INLINE: case VAL_STR_REF:
    case VAL_LIST: case VAL_OBJECT:
        return 1;
    default:
        return 0;
    }
}

typedef struct DblmGetValViewState {
    FlatNativeCtx *ctx;
    FlatValue result;
    const char *error;
} DblmGetValViewState;

static int dblm_get_val_view_cb(const void *stored, size_t stored_len, void *user) {
    DblmGetValViewState *state = (DblmGetValViewState *)user;
    if (flat_dblm_bjson_decode(stored, stored_len, state->ctx->pool, state->ctx->coll,
                               &state->result) != 0) {
        state->error = "dblm.getVal.decode";
        return -1;
    }
    flat_value_retain(state->ctx->coll, state->ctx->pool, &state->result);
    return 0;
}

typedef struct DblmGetPathValViewState {
    FlatNativeCtx *ctx;
    DblmPathPart parts[128];
    int pn;
    FlatValue result;
    const char *error;
    int missing_path;
} DblmGetPathValViewState;

static int dblm_get_path_val_view_cb(const void *stored, size_t stored_len, void *user) {
    DblmGetPathValViewState *state = (DblmGetPathValViewState *)user;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue cur, next;
    FlatJsonBinaryType type;
    int rc = -1, i;
    if (!state) return -1;
    memset(&doc, 0, sizeof(doc));
    memset(&cur, 0, sizeof(cur));
    if (flat_json_binary_open_fast(&doc, stored, stored_len) != 0 ||
        flat_json_binary_root(&doc, &cur) != 0) {
        state->error = "dblm.getPathVal.binary_corrupt";
        flat_json_binary_close(&doc);
        return -1;
    }
    for (i = 0; i < state->pn; ++i) {
        if (flat_json_binary_type(&cur, &type) != 0) { rc = -1; break; }
        if (state->parts[i].kind == 1) {
            if (type != FLAT_JSON_BINARY_OBJECT) rc = 1;
            else rc = flat_json_binary_object_get(&cur, state->parts[i].key,
                                                   strlen(state->parts[i].key),
                                                   &next) == 0 ? 0 : 1;
        } else if (state->parts[i].kind == 2) {
            if (type != FLAT_JSON_BINARY_ARRAY) rc = 1;
            else rc = flat_json_binary_array_get(&cur, (uint64_t)state->parts[i].index,
                                                   &next) == 0 ? 0 : 1;
        } else { rc = -1; break; }
        if (rc != 0) break;
        cur = next;
    }
    if (i != state->pn) {
        flat_json_binary_close(&doc);
        if (rc == 1) { state->missing_path = 1; return 0; }
        state->error = "dblm.getPathVal.path";
        return -1;
    }
    memset(&state->result, 0, sizeof(state->result));
    if (flat_dblm_bjson_decode_view(&cur, state->ctx->pool, state->ctx->coll,
                                    &state->result) != 0) {
        flat_json_binary_close(&doc);
        state->error = "dblm.getPathVal.decode";
        return -1;
    }
    flat_value_retain(state->ctx->coll, state->ctx->pool, &state->result);
    flat_json_binary_close(&doc);
    return 0;
}

int flat_native_dblm_set_val(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int count, code = 0;
    uint32_t id;
    FlatValue key_value, data_value;
    const void *key;
    size_t key_len;
    uint8_t *encoded = NULL;
    size_t encoded_len = 0;
    char *journal = NULL;
    size_t journal_cap = 0, journal_len = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        flat_native_parse_expr(ctx, args[2], &data_value) != 0)
        return dblm_fail(ctx, "dblm.setVal.args");
    if (dblm_require_json_format1(ctx, id, "dblm.setVal.jsonFormat") != 0)
        return -1;
    if (!dblm_flat_value_is_json(&data_value))
        return dblm_fail(ctx, "dblm.setVal.value");
    if (flat_dblm_bjson_encode(&data_value, ctx->pool, ctx->coll,
                               &encoded, &encoded_len) != 0)
        return dblm_fail(ctx, "dblm.setVal.encode");
    journal_cap = encoded_len * 8u + 128u;
    if (journal_cap < 128u) journal_cap = 128u;
    journal = (char *)malloc(journal_cap);
    if (!journal) { free(encoded); return dblm_fail(ctx, "dblm.setVal.memory"); }
    if (flat_json_stringify(&data_value, ctx->pool, ctx->coll, journal, journal_cap) != 0) {
        free(encoded); free(journal);
        return dblm_fail(ctx, "dblm.setVal.stringify");
    }
    journal_len = strlen(journal);
    ctx->panic_detail[0] = 0;
    if (flat_dblm_set_flj1(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                           journal, journal_len, encoded, encoded_len,
                           &data_value, ctx->pool, ctx->coll,
                           ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) {
        free(encoded); free(journal);
        return dblm_lmdb_fail(ctx, "dblm.setVal.failed", code);
    }
    free(encoded); free(journal);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_get_val(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    DblmGetValViewState state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.getVal.args");
    if (dblm_require_json_format1(ctx, id, "dblm.getVal.jsonFormat") != 0)
        return -1;
    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_get_view(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                           dblm_get_val_view_cb, &state, &found,
                           ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) {
        if (code != 0) return dblm_lmdb_fail(ctx, "dblm.getVal.failed", code);
        return dblm_fail(ctx, state.error ? state.error : "dblm.getVal.view_failed");
    }
    if (!found)
        return dblm_fail(ctx, "dblm.getVal.missing_key");
    flat_value_release(ctx->coll, ctx->pool, ctx->out);
    *ctx->out = state.result;
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dblm_get_path_val(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int count, found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    DblmGetPathValViewState state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        dblm_path_parse_arg(ctx, args[2], state.parts, &state.pn) != 0)
        return dblm_fail(ctx, "dblm.getPathVal.args");
    if (dblm_require_json_format1(ctx, id, "dblm.getPathVal.jsonFormat") != 0)
        return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_get_view(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                           dblm_get_path_val_view_cb, &state, &found,
                           ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) {
        if (code != 0) return dblm_lmdb_fail(ctx, "dblm.getPathVal.failed", code);
        return dblm_fail(ctx, state.error ? state.error : "dblm.getPathVal.view_failed");
    }
    if (!found)
        return dblm_fail(ctx, "dblm.getPathVal.missing_key");
    if (state.missing_path)
        return dblm_fail(ctx, "dblm.getPathVal.missing_path");
    flat_value_release(ctx->coll, ctx->pool, ctx->out);
    *ctx->out = state.result;
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dblm_set_path(FlatNativeCtx *ctx) {
    char buf[8192], *args[4]; int count, found = 0, pn = 0, code = 0;
    uint32_t id; FlatValue key_value, path_value, input_value, root, changed;
    const void *key, *input; size_t key_len, input_len, old_len = 0, cap;
    unsigned json_format = 0; DblmPathPart parts[128]; char *json = NULL;
    int profile = 0;
    uint64_t profile_start = 0, phase_start = 0, phase_end = 0;
    uint64_t load_us = 0, parse_us = 0, modify_us = 0, stringify_us = 0, store_us = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 4, &count) != 0 || count != 4 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        flat_native_parse_expr(ctx, args[2], &path_value) != 0 ||
        dblm_value_view(ctx, &path_value, &input, &input_len) != 0 ||
        (path_value.tag != VAL_STR_INLINE && path_value.tag != VAL_STR_REF) ||
        (input_len && memchr(input, 0, input_len)) ||
        dblm_path_parse((const char *)input, input_len, parts, 128, &pn) != 0 ||
        flat_native_parse_expr(ctx, args[3], &input_value) != 0 ||
        dblm_value_view(ctx, &input_value, &input, &input_len) != 0 ||
        (input_value.tag != VAL_STR_INLINE && input_value.tag != VAL_STR_REF) ||
        !dblm_json_text_has_value((const char *)input, input_len) || memchr(input, 0, input_len))
        return dblm_fail(ctx, "dblm.setPath.args");
    if (flat_dblm_json_format(ctx->dblm, id, &json_format) != 0)
        return dblm_fail(ctx, "dblm.setPath.handle");
    memset(&root, 0, sizeof root); memset(&changed, 0, sizeof changed);
    profile = dblm_json_path_profile_enabled();
    if (profile) profile_start = phase_start = dblm_json_path_now_us();
    if (dblm_path_load_root(ctx, id, key, key_len, json_format, &root, &found, &old_len) != 0 || !found)
        return dblm_fail(ctx, "dblm.setPath.document");
    if (profile) { phase_end = dblm_json_path_now_us(); load_us = phase_end - phase_start; phase_start = phase_end; }
    /* Keep the parsed document alive while parsing the replacement value;
     * parsing may allocate collections and reap unbound temporary roots. */
    flat_value_retain(ctx->coll, ctx->pool, &root);
    json = (char *)malloc(input_len + 1u); if (!json) { flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.setPath.memory"); }
    memcpy(json, input, input_len); json[input_len] = 0;
    if (flat_json_parse(json, &input_value, ctx->pool, ctx->coll) != 0) { free(json); flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.setPath.invalid_value"); }
    free(json);
    if (profile) { phase_end = dblm_json_path_now_us(); parse_us = phase_end - phase_start; phase_start = phase_end; }
    if (pn == 0) changed = input_value;
    else if (dblm_path_modify_rec(&root, parts, pn, 0, 1, &input_value, ctx->pool, ctx->coll, &changed) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &root);
        return dblm_fail(ctx, "dblm.setPath.path");
    }
    if (profile) { phase_end = dblm_json_path_now_us(); modify_us = phase_end - phase_start; phase_start = phase_end; }
    if (old_len > SIZE_MAX - input_len - 128u || old_len + input_len + 128u > (SIZE_MAX - 128u) / 8u) {
        flat_value_release(ctx->coll, ctx->pool, &root);
        return dblm_fail(ctx, "dblm.setPath.size");
    }
    cap = (old_len + input_len + 128u) * 8u;
    json = (char *)malloc(cap); if (!json) { flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.setPath.memory"); }
    if (flat_json_stringify(&changed, ctx->pool, ctx->coll, json, cap) != 0) { free(json); flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.setPath.stringify"); }
    if (profile) { phase_end = dblm_json_path_now_us(); stringify_us = phase_end - phase_start; phase_start = phase_end; }
    flat_value_release(ctx->coll, ctx->pool, &root);
    ctx->panic_detail[0] = 0;
    if (flat_dblm_set(ctx->dblm, id, dblm_task_id(ctx), key, key_len, json, strlen(json),
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) { free(json); return dblm_lmdb_fail(ctx, "dblm.setPath.failed", code); }
    if (profile) {
        phase_end = dblm_json_path_now_us(); store_us = phase_end - phase_start;
        dblm_json_path_profile.format = json_format;
        dblm_json_path_profile.calls++;
        dblm_json_path_profile.load_us += load_us;
        dblm_json_path_profile.parse_us += parse_us;
        dblm_json_path_profile.modify_us += modify_us;
        dblm_json_path_profile.stringify_us += stringify_us;
        dblm_json_path_profile.store_us += store_us;
        dblm_json_path_profile.total_us += phase_end - profile_start;
        dblm_json_path_profile.source_bytes += old_len;
        dblm_json_path_profile.replacement_bytes += input_len;
    }
    free(json); flat_value_release(ctx->coll, ctx->pool, ctx->out);
    *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_set_path_val(FlatNativeCtx *ctx) {
    char buf[8192], *args[4];
    int count, found = 0, pn = 0, code = 0;
    uint32_t id;
    FlatValue key_value, input_value, root, changed;
    const void *key;
    size_t key_len, old_len = 0;
    DblmPathPart parts[128];
    uint8_t *encoded = NULL;
    size_t encoded_len = 0;
    char *journal = NULL;
    size_t journal_cap, journal_len = 0;
    int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 4, &count) != 0 || count != 4 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        dblm_path_parse_arg(ctx, args[2], parts, &pn) != 0 ||
        flat_native_parse_expr(ctx, args[3], &input_value) != 0)
        return dblm_fail(ctx, "dblm.setPathVal.args");
    if (dblm_require_json_format1(ctx, id, "dblm.setPathVal.jsonFormat") != 0)
        return -1;
    if (!dblm_flat_value_is_json(&input_value))
        return dblm_fail(ctx, "dblm.setPathVal.value");

    /* The replacement expression is a temporary value. Loading the stored
     * document parses another object graph into the same collection pool and
     * may reclaim unretained temporary roots. Keep the replacement alive
     * before doing any work that can allocate or parse collections. */
    flat_value_retain(ctx->coll, ctx->pool, &input_value);
    memset(&root, 0, sizeof(root));
    memset(&changed, 0, sizeof(changed));
    if (dblm_path_load_root(ctx, id, key, key_len, 1u, &root, &found, &old_len) != 0 ||
        !found) {
        flat_value_release(ctx->coll, ctx->pool, &input_value);
        return dblm_fail(ctx, "dblm.setPathVal.document");
    }
    flat_value_retain(ctx->coll, ctx->pool, &root);
    if (pn == 0) changed = input_value;
    else if (dblm_path_modify_rec(&root, parts, pn, 0, 1, &input_value,
                                  ctx->pool, ctx->coll, &changed) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &root);
        flat_value_release(ctx->coll, ctx->pool, &input_value);
        return dblm_fail(ctx, "dblm.setPathVal.path");
    }
    /* Keep the completed graph alive independently of the source root and
     * replacement value while encoding and journaling it. */
    flat_value_retain(ctx->coll, ctx->pool, &changed);
    if (flat_dblm_bjson_encode(&changed, ctx->pool, ctx->coll,
                               &encoded, &encoded_len) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &changed);
        flat_value_release(ctx->coll, ctx->pool, &root);
        flat_value_release(ctx->coll, ctx->pool, &input_value);
        return dblm_fail(ctx, "dblm.setPathVal.encode");
    }
    journal_cap = encoded_len * 8u + 128u;
    if (journal_cap < 128u) journal_cap = 128u;
    journal = (char *)malloc(journal_cap);
    if (!journal) {
        flat_value_release(ctx->coll, ctx->pool, &changed);
        flat_value_release(ctx->coll, ctx->pool, &root);
        flat_value_release(ctx->coll, ctx->pool, &input_value);
        free(encoded);
        return dblm_fail(ctx, "dblm.setPathVal.memory");
    }
    if (flat_json_stringify(&changed, ctx->pool, ctx->coll, journal, journal_cap) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &changed);
        flat_value_release(ctx->coll, ctx->pool, &root);
        flat_value_release(ctx->coll, ctx->pool, &input_value);
        free(encoded); free(journal);
        return dblm_fail(ctx, "dblm.setPathVal.stringify");
    }
    journal_len = strlen(journal);
    flat_value_release(ctx->coll, ctx->pool, &root);
    flat_value_release(ctx->coll, ctx->pool, &input_value);
    ctx->panic_detail[0] = 0;
    rc = flat_dblm_set_flj1(ctx->dblm, id, dblm_task_id(ctx), key, key_len,
                            journal, journal_len, encoded, encoded_len,
                            &changed, ctx->pool, ctx->coll,
                            ctx->panic_detail, sizeof ctx->panic_detail, &code);
    flat_value_release(ctx->coll, ctx->pool, &changed);
    free(encoded); free(journal);
    if (rc != 0)
        return dblm_lmdb_fail(ctx, "dblm.setPathVal.failed", code);
    flat_value_release(ctx->coll, ctx->pool, ctx->out);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_del_path(FlatNativeCtx *ctx) {
    char buf[8192], *args[3]; int count, found = 0, pn = 0, code = 0;
    uint32_t id; FlatValue key_value, path_value, root, changed;
    const void *key, *path; size_t key_len, path_len, old_len = 0, cap;
    unsigned json_format = 0; DblmPathPart parts[128]; char *json = NULL;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 3, &count) != 0 || count != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0 ||
        flat_native_parse_expr(ctx, args[2], &path_value) != 0 ||
        dblm_value_view(ctx, &path_value, &path, &path_len) != 0 ||
        (path_value.tag != VAL_STR_INLINE && path_value.tag != VAL_STR_REF) ||
        (path_len && memchr(path, 0, path_len)) ||
        dblm_path_parse((const char *)path, path_len, parts, 128, &pn) != 0 || pn == 0)
        return dblm_fail(ctx, "dblm.delPath.args");
    if (flat_dblm_json_format(ctx->dblm, id, &json_format) != 0)
        return dblm_fail(ctx, "dblm.delPath.handle");
    memset(&root, 0, sizeof root); memset(&changed, 0, sizeof changed);
    if (dblm_path_load_root(ctx, id, key, key_len, json_format, &root, &found, &old_len) != 0 || !found)
        return dblm_fail(ctx, "dblm.delPath.document");
    flat_value_retain(ctx->coll, ctx->pool, &root);
    if (dblm_path_modify_rec(&root, parts, pn, 0, 2, NULL, ctx->pool, ctx->coll, &changed) != 0) {
        flat_value_release(ctx->coll, ctx->pool, &root);
        return dblm_fail(ctx, "dblm.delPath.path");
    }
    if (old_len > (SIZE_MAX - 128u) / 8u) { flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.delPath.size"); }
    cap = old_len * 8u + 128u; json = (char *)malloc(cap);
    if (!json) { flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.delPath.memory"); }
    if (flat_json_stringify(&changed, ctx->pool, ctx->coll, json, cap) != 0) { free(json); flat_value_release(ctx->coll, ctx->pool, &root); return dblm_fail(ctx, "dblm.delPath.stringify"); }
    flat_value_release(ctx->coll, ctx->pool, &root);
    ctx->panic_detail[0] = 0;
    if (flat_dblm_set(ctx->dblm, id, dblm_task_id(ctx), key, key_len, json, strlen(json),
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0) { free(json); return dblm_lmdb_fail(ctx, "dblm.delPath.failed", code); }
    free(json); *ctx->io_status = FLAT_IO_OK; return flat_value_set_bool(ctx->out, 1);
}


int flat_native_dblm_has(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int found = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.has.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_has(ctx->dblm, id, dblm_task_id(ctx), key, key_len, &found,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.has.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, found);
}

int flat_native_dblm_del(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    int deleted = 0, code = 0;
    uint32_t id;
    FlatValue key_value;
    const void *key;
    size_t key_len;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_db_key(ctx, buf, args, &id, &key_value, &key, &key_len) != 0)
        return dblm_fail(ctx, "dblm.del.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_del(ctx->dblm, id, dblm_task_id(ctx), key, key_len, &deleted,
                      ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.del.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, deleted);
}

static int dblm_parse_single_id(FlatNativeCtx *ctx, uint32_t *id, const char *operation) {
    char buf[128], *args[1];
    int count;
    if (!ctx || !ctx->inner || dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 ||
        count != 1 || dblm_parse_id(ctx, args[0], id) != 0) {
        char reason[64]; snprintf(reason, sizeof reason, "dblm.%s.args", operation);
        return dblm_fail(ctx, reason);
    }
    return 0;
}

int flat_native_dblm_commit(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "commit") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_commit(ctx->dblm, id, dblm_task_id(ctx), ctx->panic_detail,
                         sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.commit.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_abort(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "abort") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_abort(ctx->dblm, id, dblm_task_id(ctx), ctx->panic_detail,
                        sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.abort.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_sync(FlatNativeCtx *ctx) {
    uint32_t id; int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm) return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "sync") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_sync(ctx->dblm, id, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.sync.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_storage_stats(FlatNativeCtx *ctx) {
    static const char *const key_names[15] = {
        "mapSize", "dataFileBytes", "usedBytes", "freeMapBytes", "pageSize", "lastPage",
        "lastTxnId", "maxReaders", "numReaders", "mainBranchPages",
        "mainLeafPages", "mainOverflowPages", "mainEntries", "usedPercent", "freePercent"
    };
    char keys[15][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[15];
    FlatDblmStorageStats stats;
    uint32_t id, object_id;
    int code = 0;
    size_t i;
    uint64_t numbers[13];
    double used_percent, free_percent;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "storageStats") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_storage_stats(ctx->dblm, id, &stats, ctx->panic_detail,
                                sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.storageStats.failed", code);
    numbers[0] = stats.map_size; numbers[1] = stats.data_file_bytes;
    numbers[2] = stats.used_bytes; numbers[3] = stats.free_map_bytes;
    numbers[4] = stats.page_size; numbers[5] = stats.last_page;
    numbers[6] = stats.last_txn_id; numbers[7] = stats.max_readers;
    numbers[8] = stats.num_readers; numbers[9] = stats.main_branch_pages;
    numbers[10] = stats.main_leaf_pages; numbers[11] = stats.main_overflow_pages;
    numbers[12] = stats.main_entries;
    for (i = 0; i < 13; ++i) {
        snprintf(keys[i], sizeof keys[i], "%s", key_names[i]);
        if (flat_value_set_number(&values[i], (double)numbers[i]) != 0)
            return dblm_fail(ctx, "dblm.storageStats.value");
    }
    snprintf(keys[13], sizeof keys[13], "%s", key_names[13]);
    snprintf(keys[14], sizeof keys[14], "%s", key_names[14]);
    if (stats.map_size == 0) {
        flat_value_set_null(&values[13]);
        flat_value_set_null(&values[14]);
    } else {
        /* Match freeMapBytes' clamp so percentages stay in [0,100]. */
        free_percent = ((double)stats.free_map_bytes * 100.0) / (double)stats.map_size;
        used_percent = 100.0 - free_percent;
        if (flat_value_set_number(&values[13], used_percent) != 0 ||
            flat_value_set_number(&values[14], free_percent) != 0)
            return dblm_fail(ctx, "dblm.storageStats.value");
    }
    if (flat_obj_build(ctx->coll, ctx->pool,
                       (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, 15, &object_id) != 0)
        return dblm_fail(ctx, "dblm.storageStats.object");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}


static int dblm_publish_resize_event(FlatNativeCtx *ctx, const FlatDblmResizeState *state) {
    static const char keys[6][FLAT_OBJ_KEY_MAX + 1] = {
        "resizeId", "mode", "status", "oldMapSize", "newMapSize", "errMsg"
    };
    FlatValue values[6], payload;
    uint32_t object_id = 0;
    int rc;
    if (!ctx || !state || !ctx->task_bridge || !ctx->task_bridge->event_publish ||
        !ctx->coll || !ctx->pool || !ctx->task_bridge->task_id || !state->event_source_id)
        return 0;
    memset(values, 0, sizeof values);
    memset(&payload, 0, sizeof payload);
    flat_value_set_number(&values[0], (double)state->resize_id);
    flat_value_set_number(&values[1], (double)state->mode);
    if (flat_value_set_str_inline(&values[2], state->status, strlen(state->status)) != 0)
        return -1;
    flat_value_set_number(&values[3], (double)state->old_map_size);
    flat_value_set_number(&values[4], (double)state->new_map_size);
    if (state->err_msg[0]) {
        if (flat_value_set_str_inline(&values[5], state->err_msg, strlen(state->err_msg)) != 0)
            return -1;
    } else {
        flat_value_set_null(&values[5]);
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 6, &object_id) != 0 ||
        flat_value_set_object(&payload, object_id) != 0) return -1;
    {
        const char *event_name = NULL;
        if (strcmp(state->status, "started") == 0) event_name = "resize.started";
        else if (strcmp(state->status, "finished") == 0) event_name = "resize.finished";
        else if (strcmp(state->status, "error") == 0) event_name = "resize.error";
        if (!event_name) {
            flat_value_release(ctx->coll, ctx->pool, &payload);
            return -1;
        }
        rc = ctx->task_bridge->event_publish(ctx->task_bridge->user,
            ctx->task_bridge->task_id, state->event_source_id, "dblm", event_name,
            &payload, ctx->coll, ctx->pool, ctx->file_tbl);
    }
    flat_value_release(ctx->coll, ctx->pool, &payload);
    return rc < 0 ? -1 : 0;
}

static int dblm_build_resize_state(FlatNativeCtx *ctx, const FlatDblmResizeState *state) {
    static const char keys[6][FLAT_OBJ_KEY_MAX + 1] = {
        "resizeId", "mode", "status", "oldMapSize", "newMapSize", "errMsg"
    };
    FlatValue values[6];
    uint32_t object_id = 0;
    memset(values, 0, sizeof values);
    flat_value_set_number(&values[0], (double)state->resize_id);
    flat_value_set_number(&values[1], (double)state->mode);
    if (flat_value_set_str_inline(&values[2], state->status, strlen(state->status)) != 0)
        return dblm_fail(ctx, "dblm.resize.memory");
    flat_value_set_number(&values[3], (double)state->old_map_size);
    flat_value_set_number(&values[4], (double)state->new_map_size);
    if (state->err_msg[0]) {
        if (flat_value_set_str_inline(&values[5], state->err_msg, strlen(state->err_msg)) != 0)
            return dblm_fail(ctx, "dblm.resize.memory");
    } else {
        flat_value_set_null(&values[5]);
    }
    if (flat_obj_build(ctx->coll, ctx->pool, keys, values, 6, &object_id) != 0 ||
        flat_value_set_object(ctx->out, object_id) != 0)
        return dblm_fail(ctx, "dblm.resize.memory");
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

static void dblm_resize_to_task_snapshot(const FlatDblmResizeState *state,
                                         FlatTaskDblmResizeSnapshot *snapshot) {
    if (!state || !snapshot) return;
    memset(snapshot, 0, sizeof *snapshot);
    snapshot->resize_id = state->resize_id;
    snapshot->mode = state->mode;
    snapshot->old_map_size = state->old_map_size;
    snapshot->new_map_size = state->new_map_size;
    snprintf(snapshot->status, sizeof snapshot->status, "%s", state->status);
    snprintf(snapshot->err_msg, sizeof snapshot->err_msg, "%s", state->err_msg);
}

static void dblm_task_snapshot_to_resize(const FlatTaskDblmResizeSnapshot *snapshot,
                                         FlatDblmResizeState *state) {
    if (!snapshot || !state) return;
    memset(state, 0, sizeof *state);
    state->resize_id = snapshot->resize_id;
    state->mode = snapshot->mode;
    state->old_map_size = snapshot->old_map_size;
    state->new_map_size = snapshot->new_map_size;
    snprintf(state->status, sizeof state->status, "%s", snapshot->status);
    snprintf(state->err_msg, sizeof state->err_msg, "%s", snapshot->err_msg);
}

int flat_native_dblm_map_grow(FlatNativeCtx *ctx) {
    char buf[256], *args[4], err[128] = {0};
    int count, code = 0, begin_rc, grow_rc;
    uint32_t id, timeout_ms = 0;
    unsigned mode = 0;
    FlatValue size_value, option_value;
    FlatDblmResizeState state, terminal;
    FlatTaskDblmResizeSnapshot wait_snapshot;
    double number;
    uint64_t new_size;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 4, &count) != 0 ||
        (count < 2 || count > 4) || dblm_parse_id(ctx, args[0], &id) != 0 ||
        flat_native_parse_expr(ctx, args[1], &size_value) != 0 || size_value.tag != VAL_NUMBER)
        return dblm_fail(ctx, "dblm.mapGrow.args");
    number = flat_number_as_f64(&size_value);
    if (!(number > 0.0) || number != number || number > 9007199254740991.0 ||
        number != (double)(uint64_t)number || number > (double)SIZE_MAX)
        return dblm_fail(ctx, "dblm.mapGrow.args");
    new_size = (uint64_t)number;
    if (count >= 3) {
        if (flat_native_parse_expr(ctx, args[2], &option_value) != 0 ||
            option_value.tag != VAL_NUMBER) return dblm_fail(ctx, "dblm.mapGrow.args");
        number = flat_number_as_f64(&option_value);
        if (number < 0.0 || number > 2.0 || number != (double)(unsigned)number)
            return dblm_fail(ctx, "dblm.mapGrow.args");
        mode = (unsigned)number;
    }
    if (count >= 4) {
        if (flat_native_parse_expr(ctx, args[3], &option_value) != 0 ||
            option_value.tag != VAL_NUMBER) return dblm_fail(ctx, "dblm.mapGrow.args");
        number = flat_number_as_f64(&option_value);
        if (number < 0.0 || number > 86400000.0 ||
            number != (double)(uint32_t)number) return dblm_fail(ctx, "dblm.mapGrow.args");
        timeout_ms = (uint32_t)number;
    }
    if (mode != 2 && timeout_ms != 0) return dblm_fail(ctx, "dblm.mapGrow.args");

    begin_rc = flat_dblm_resize_begin(ctx->dblm, id, mode, new_size, &state,
                                      ctx->panic_detail, sizeof ctx->panic_detail);
    if (begin_rc < 0) return dblm_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dblm.mapGrow.failed");
    if (begin_rc == 1) {
        ctx->panic_detail[0] = 0;
        if (flat_dblm_map_grow(ctx->dblm, id, dblm_task_id(ctx), new_size, mode,
                               timeout_ms, ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
            return dblm_lmdb_fail(ctx, "dblm.mapGrow.failed", code);
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_bool(ctx->out, 1);
    }

    (void)dblm_publish_resize_event(ctx, &state);
    ctx->panic_detail[0] = 0;
    grow_rc = flat_dblm_map_grow(ctx->dblm, id, dblm_task_id(ctx), new_size, mode,
                                 timeout_ms, ctx->panic_detail,
                                 sizeof ctx->panic_detail, &code);
    snprintf(err, sizeof err, "%s", grow_rc == 0 ? "" :
             (ctx->panic_detail[0] ? ctx->panic_detail : "dblm.mapGrow.failed"));
    if (flat_dblm_resize_finish(ctx->dblm, id, state.resize_id, grow_rc == 0,
                                err, &terminal, ctx->panic_detail,
                                sizeof ctx->panic_detail) == 0) {
        /* Wake scheduler waiters independently of application event delivery:
         * a missing/overflowed spawnFor queue must not strand waitResize(). */
        if (ctx->task_bridge && ctx->task_bridge->dblm_wait_signal) {
            dblm_resize_to_task_snapshot(&terminal, &wait_snapshot);
            (void)ctx->task_bridge->dblm_wait_signal(ctx->task_bridge->user,
                terminal.event_source_id, &wait_snapshot);
        }
        (void)dblm_publish_resize_event(ctx, &terminal);
    }
    if (grow_rc != 0) return dblm_lmdb_fail(ctx, "dblm.mapGrow.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_resize_state(FlatNativeCtx *ctx) {
    uint32_t id;
    FlatDblmResizeState state;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_parse_id(ctx, ctx->inner, &id) != 0)
        return dblm_fail(ctx, "dblm.resize.args");
    if (flat_dblm_resize_state(ctx->dblm, id, &state,
                               ctx->panic_detail, sizeof ctx->panic_detail) != 0)
        return dblm_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail : "dblm.resize.failed");
    return dblm_build_resize_state(ctx, &state);
}

int flat_native_dblm_wait_resize(FlatNativeCtx *ctx) {
    char buf[256], *args[2];
    int count = 0, rc;
    uint32_t id;
    uint64_t timeout_ms = 0;
    FlatValue timeout_value;
    FlatDblmResizeState state;
    FlatTaskDblmResizeSnapshot completed, initial;
    double number;
    memset(&timeout_value, 0, sizeof timeout_value);
    memset(&completed, 0, sizeof completed);
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.waitResize.context");
    if (!ctx->task_bridge || !ctx->task_bridge->dblm_wait_register ||
        !ctx->task_bridge->dblm_wait_take || !ctx->task_bridge->dblm_wait_signal)
        return dblm_fail(ctx, "dblm.waitResize.runtime_required");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        (count != 1 && count != 2) || dblm_parse_id(ctx, args[0], &id) != 0)
        return dblm_fail(ctx, "dblm.waitResize.args");
    if (count == 2) {
        if (flat_native_parse_expr(ctx, args[1], &timeout_value) != 0 ||
            timeout_value.tag != VAL_NUMBER) {
            flat_value_release(ctx->coll, ctx->pool, &timeout_value);
            return dblm_fail(ctx, "dblm.waitResize.timeout");
        }
        number = flat_number_as_f64(&timeout_value);
        flat_value_release(ctx->coll, ctx->pool, &timeout_value);
        if (number < 0.0 || number > 604800000.0 ||
            number != (double)(uint64_t)number)
            return dblm_fail(ctx, "dblm.waitResize.timeout");
        timeout_ms = (uint64_t)number;
    }

    /* Consume the result associated with the previous scheduler park before
     * reading the environment's latest state. This preserves the exact resize
     * generation even if another resize has already started in the meantime. */
    rc = ctx->task_bridge->dblm_wait_take(ctx->task_bridge->user,
        ctx->task_bridge->task_id, &completed);
    if (rc < 0) return dblm_fail(ctx, "dblm.waitResize.invalid");
    if (rc == 1) {
        dblm_task_snapshot_to_resize(&completed, &state);
        return dblm_build_resize_state(ctx, &state);
    }

    if (flat_dblm_resize_state(ctx->dblm, id, &state,
                               ctx->panic_detail, sizeof ctx->panic_detail) != 0)
        return dblm_fail(ctx, ctx->panic_detail[0] ? ctx->panic_detail :
                         "dblm.waitResize.failed");
    if (!state.active) return dblm_build_resize_state(ctx, &state);

    dblm_resize_to_task_snapshot(&state, &initial);
    rc = ctx->task_bridge->dblm_wait_register(ctx->task_bridge->user,
        ctx->task_bridge->task_id, state.event_source_id, &initial,
        timeout_ms, &completed);
    if (rc < 0) return dblm_fail(ctx, "dblm.waitResize.invalid");
    if (rc == 2) {
        /* The completion was published before registration. The scheduler's
         * bounded completion history closes this state-read/register race. */
        dblm_task_snapshot_to_resize(&completed, &state);
        return dblm_build_resize_state(ctx, &state);
    }
    if (rc != 1) return dblm_fail(ctx, "dblm.waitResize.retry");

    ctx->task_bridge->yield_requested = 1;
    ctx->task_bridge->retry_requested = 1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

typedef struct DblmQuerySelector {
    FlatDblmSelectorKind kind;
    char start[2048];
    char end[2048];
    size_t start_len;
    size_t end_len;
} DblmQuerySelector;

struct DblmDeleteCollect;

typedef struct DblmQueryState {
    FlatNativeCtx *ctx;
    const void *plan;
    int count_only;
    unsigned json_format;
    uint64_t limit;
    uint64_t offset;
    uint64_t matched;
    const DblmQuerySelector *selector;
    const FlatDblmKeyQuery *key_query;
    int index_candidates;
    FlatValue *items;
    int item_count;
    int item_capacity;
    uint64_t records_fetched;
    uint64_t records_evaluated;
    struct DblmDeleteCollect *delete_collect;
} DblmQueryState;

typedef struct DblmLinearMetrics {
    int64_t actual_counts[256];
    uint64_t records_fetched;
    uint64_t records_evaluated;
    uint64_t records_matched;
    int fallback;
    int cursor_merge;
    int cursor_multiway;
    uint64_t cursor_reads[256];
    uint64_t cursor_merge_steps;
} DblmLinearMetrics;

static int dblm_selector_decode(const char *src, size_t len, char *out,
                                size_t cap, size_t *out_len) {
    size_t i, n = 0;
    for (i = 0; i < len; ++i) {
        char c = src[i];
        if (c == '\\') {
            if (++i >= len) return -1;
            c = src[i];
        }
        if (n + 1 >= cap) return -1;
        out[n++] = c;
    }
    if (!n) return -1;
    out[n] = '\0';
    *out_len = n;
    return 0;
}

static int dblm_parse_selector(const char *src, DblmQuerySelector *out) {
    size_t n, i, split = SIZE_MAX;
    if (!src || !out) return -1;
    memset(out, 0, sizeof(*out));
    n = strlen(src);
    if (n == 1 && src[0] == '*') {
        out->kind = FLAT_DBLM_SELECT_ALL;
        return 0;
    }
    if (n >= 2 && src[0] == '=') {
        out->kind = FLAT_DBLM_SELECT_EXACT;
        return dblm_selector_decode(src + 1, n - 1, out->start,
                                    sizeof(out->start), &out->start_len);
    }
    if (n >= 5 && src[0] == '[' && src[n - 1] == ']') {
        size_t slash_count = 0, pos = n - 1;
        while (pos > 0 && src[pos - 1] == '\\') { slash_count++; pos--; }
        if (slash_count & 1u) return -1;
        for (i = 1; i + 2 < n; ++i) {
            if (src[i] == '\\') { ++i; continue; }
            if (src[i] == '.' && src[i + 1] == '.') {
                if (split != SIZE_MAX) return -1;
                split = i;
                ++i;
            }
        }
        if (split == SIZE_MAX || split == 1 || split + 2 >= n - 1) return -1;
        out->kind = FLAT_DBLM_SELECT_RANGE;
        if (dblm_selector_decode(src + 1, split - 1, out->start,
                                 sizeof(out->start), &out->start_len) != 0 ||
            dblm_selector_decode(src + split + 2, n - split - 3, out->end,
                                 sizeof(out->end), &out->end_len) != 0)
            return -1;
        return 0;
    }
    if (n >= 2 && src[n - 1] == '*') {
        size_t slash_count = 0, pos = n - 1;
        while (pos > 0 && src[pos - 1] == '\\') { slash_count++; pos--; }
        if (slash_count & 1u) return -1;
        for (i = 0; i + 1 < n; ++i) {
            if (src[i] == '\\') { ++i; continue; }
            if (src[i] == '*') return -1;
        }
        out->kind = FLAT_DBLM_SELECT_PREFIX;
        return dblm_selector_decode(src, n - 1, out->start,
                                    sizeof(out->start), &out->start_len);
    }
    return -1;
}

typedef struct DblmKeyFilter {
    DblmQuerySelector selector;
    FlatDblmKeyQuery query;
    int has_query;
} DblmKeyFilter;

static int dblm_parse_key_filter(const char *src, DblmKeyFilter *out,
                                 char *err, size_t err_size) {
    size_t n;
    if (!src || !out) return -1;
    memset(out, 0, sizeof(*out));
    n = strlen(src);
    if ((n == 1 && src[0] == '*') || (n == 2 && src[0] == '=' && src[1] == '*')) {
        out->selector.kind = FLAT_DBLM_SELECT_ALL;
        return 0;
    }
    if (src[0] == '[') {
        if (dblm_parse_selector(src, &out->selector) != 0 ||
            out->selector.kind != FLAT_DBLM_SELECT_RANGE) return -1;
        return 0;
    }
    /* Preserve the former selector spellings as harmless aliases while new
     * callers migrate to the explicit = prefix documented for keyQuery. */
    if (src[n - 1] == '*' && n > 1 && src[0] != '=') {
        if (dblm_parse_selector(src, &out->selector) != 0 ||
            out->selector.kind != FLAT_DBLM_SELECT_PREFIX) return -1;
        return 0;
    }
    if (src[0] == '=') {
        if (n >= 2 && src[1] == '[') {
            if (dblm_parse_selector(src + 1, &out->selector) != 0 ||
                out->selector.kind != FLAT_DBLM_SELECT_RANGE) return -1;
            return 0;
        }
        if (n >= 4 && src[n - 1] == '*' && src[n - 2] == '/') {
            out->selector.kind = FLAT_DBLM_SELECT_PREFIX;
            if (dblm_selector_decode(src + 1, n - 2, out->selector.start,
                                     sizeof(out->selector.start),
                                     &out->selector.start_len) != 0) return -1;
            return 0;
        }
        out->selector.kind = FLAT_DBLM_SELECT_EXACT;
        if (dblm_selector_decode(src + 1, n - 1, out->selector.start,
                                 sizeof(out->selector.start),
                                 &out->selector.start_len) != 0) return -1;
        return 0;
    }
    if (flat_dblm_key_query_parse(src, &out->query, err, err_size) != 0)
        return -1;
    out->has_query = 1;
    out->selector.kind = FLAT_DBLM_SELECT_ALL;
    return 0;
}

static void dblm_key_filter_destroy(DblmKeyFilter *filter) {
    if (!filter) return;
    if (filter->has_query) flat_dblm_key_query_destroy(&filter->query);
    memset(filter, 0, sizeof(*filter));
}

static int dblm_parse_nonnegative(FlatNativeCtx *ctx, const char *expr,
                                  uint64_t max_value, uint64_t *out) {
    FlatValue v;
    double n;
    if (flat_native_parse_expr(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER)
        return -1;
    n = flat_number_as_f64(&v);
    if (n < 0 || n > (double)max_value || n != (double)(uint64_t)n)
        return -1;
    *out = (uint64_t)n;
    return 0;
}

static int dblm_bytes_compare(const void *a, size_t an, const void *b, size_t bn) {
    size_t n = an < bn ? an : bn;
    int c = n ? memcmp(a, b, n) : 0;
    if (c) return c;
    return an < bn ? -1 : an > bn ? 1 : 0;
}
static int dblm_selector_matches(const DblmQuerySelector *selector, const void *key, size_t key_len) {
    int cmp;
    if (!selector) return 1;
    switch (selector->kind) {
    case FLAT_DBLM_SELECT_ALL: return 1;
    case FLAT_DBLM_SELECT_EXACT: return key_len == selector->start_len && (!key_len || memcmp(key, selector->start, key_len) == 0);
    case FLAT_DBLM_SELECT_PREFIX: return key_len >= selector->start_len && memcmp(key, selector->start, selector->start_len) == 0;
    case FLAT_DBLM_SELECT_RANGE:
        cmp = dblm_bytes_compare(key, key_len, selector->start, selector->start_len);
        return cmp >= 0 && dblm_bytes_compare(key, key_len, selector->end, selector->end_len) <= 0;
    default: return 0;
    }
}


static int dblm_parse_text_arg(FlatNativeCtx *ctx, const char *expr, char *out, size_t cap);

typedef struct DblmDeleteKey {
    size_t offset;
    size_t len;
} DblmDeleteKey;

#define DBLM_QUERY_MAX_DELETE_COLLECT_BYTES (64u * 1024u * 1024u)

typedef struct DblmDeleteCollect {
    FlatNativeCtx *ctx;
    const void *query;
    const FlatDblmKeyQuery *key_query;
    unsigned json_format;
    DblmDeleteKey *keys;
    size_t count;
    size_t capacity;
    unsigned char *arena;
    size_t arena_len;
    size_t arena_capacity;
    int failed;
    int exceeded;
} DblmDeleteCollect;

static int dblm_delete_collect_key(DblmDeleteCollect *collect,
                                  const void *key, size_t key_len) {
    DblmDeleteKey *next;
    size_t descriptor_capacity = collect->capacity;
    size_t arena_capacity = collect->arena_capacity;
    size_t needed, cap, bytes;
    unsigned char *arena;
    if (!collect || collect->failed) return -1;
    if (key_len > SIZE_MAX - collect->arena_len) {
        collect->failed = collect->exceeded = 1; return -1;
    }
    needed = collect->arena_len + key_len;
    if (collect->count == descriptor_capacity) {
        descriptor_capacity = descriptor_capacity ? descriptor_capacity * 2 : 32;
        if (descriptor_capacity < collect->capacity ||
            descriptor_capacity > SIZE_MAX / sizeof(*next)) {
            collect->failed = collect->exceeded = 1; return -1;
        }
    }
    if (needed > arena_capacity) {
        cap = arena_capacity ? arena_capacity : 4096;
        while (cap < needed) {
            if (cap > SIZE_MAX / 2) { cap = needed; break; }
            cap *= 2;
        }
        arena_capacity = cap;
    }
    if (descriptor_capacity > SIZE_MAX / sizeof(*next)) {
        collect->failed = collect->exceeded = 1; return -1;
    }
    bytes = descriptor_capacity * sizeof(*next);
    if (arena_capacity > SIZE_MAX - bytes || bytes + arena_capacity > DBLM_QUERY_MAX_DELETE_COLLECT_BYTES) {
        collect->failed = collect->exceeded = 1; return -1;
    }
    if (descriptor_capacity != collect->capacity) {
        next = (DblmDeleteKey *)realloc(collect->keys, descriptor_capacity * sizeof(*next));
        if (!next) { collect->failed = collect->exceeded = 1; return -1; }
        collect->keys = next;
        collect->capacity = descriptor_capacity;
    }
    if (arena_capacity != collect->arena_capacity) {
        arena = (unsigned char *)realloc(collect->arena, arena_capacity ? arena_capacity : 1);
        if (!arena) { collect->failed = collect->exceeded = 1; return -1; }
        collect->arena = arena;
        collect->arena_capacity = arena_capacity;
    }
    collect->keys[collect->count].offset = collect->arena_len;
    collect->keys[collect->count].len = key_len;
    if (key_len) memcpy(collect->arena + collect->arena_len, key, key_len);
    collect->arena_len = needed;
    collect->count++;
    return 0;
}

static int dblm_delete_stream_item(const void *key, size_t key_len,
                                   const void *value, size_t value_len, void *user) {
    DblmDeleteCollect *collect = (DblmDeleteCollect *)user;
    int matched = 1, rc;
    if (!collect || !collect->ctx) return -1;
    if (collect->key_query) {
        FlatDblmKeySegments segments;
        char key_err[160] = {0};
        int key_match = 0;
        if (flat_dblm_key_segments_parse((const char *)key, key_len,
                &segments, key_err, sizeof(key_err)) != 0) {
            snprintf(collect->ctx->panic_detail, sizeof(collect->ctx->panic_detail),
                     "%.63s", key_err[0] ? key_err : "dblm.key_tag.invalid");
            return -1;
        }
        rc = flat_dblm_key_query_match(collect->key_query, &segments,
                &key_match, key_err, sizeof(key_err));
        flat_dblm_key_segments_destroy(&segments);
        if (rc != 0) {
            snprintf(collect->ctx->panic_detail, sizeof(collect->ctx->panic_detail),
                     "%.63s", key_err[0] ? key_err : "dblm.key_tag.match_failed");
            return -1;
        }
        if (!key_match) return 0;
    }
    if (!collect->query) return 1;
    rc = collect->json_format == 1u
        ? flat_json_query_match_binary(collect->ctx, collect->query, value, value_len, &matched)
        : flat_json_query_match(collect->ctx, collect->query, value, value_len, &matched);
    if (rc == -2) {
        snprintf(collect->ctx->panic_detail, sizeof(collect->ctx->panic_detail),
                 "dblm.delete.memory");
        return -1;
    }
    return rc == 0 && matched ? 1 : 0;
}

static void dblm_delete_collect_free(DblmDeleteCollect *collect) {
    if (!collect) return;
    free(collect->arena);
    free(collect->keys);
    memset(collect, 0, sizeof(*collect));
}

static int dblm_delete_try_linear_plan(FlatNativeCtx *ctx, uint32_t tx_id,
                                       const DblmQuerySelector *selector,
                                       const void *query, DblmDeleteCollect *collect);
static int dblm_delete_try_keytag_plan(FlatNativeCtx *ctx, uint32_t tx_id,
                                       const DblmQuerySelector *selector,
                                       const void *json_query,
                                       const FlatDblmKeyQuery *key_query,
                                       DblmDeleteCollect *collect);

static int dblm_delete_selected(FlatNativeCtx *ctx, uint32_t db_id,
                                const DblmQuerySelector *selector, const void *query,
                                const FlatDblmKeyQuery *key_query,
                                uint64_t *deleted) {
    uint32_t tx_id = 0;
    DblmDeleteCollect collect;
    char err[160] = {0};
    int code = 0, owned_tx = 0, rc = -1, streamed = 0;
    unsigned json_format = 0;
    size_t i;
    memset(&collect, 0, sizeof(collect));
    collect.ctx = ctx; collect.query = query; collect.key_query = key_query;
    if (flat_dblm_begin(ctx->dblm, db_id, 0, dblm_task_id(ctx), &tx_id,
            err, sizeof(err), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.delete.begin", code);
    owned_tx = 1;
    if (flat_dblm_json_format(ctx->dblm, tx_id, &json_format) != 0) {
        snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "dblm.delete.json_format");
        goto done;
    }
    collect.json_format = json_format;
    if (query) {
        int plan_rc = key_query
            ? dblm_delete_try_keytag_plan(ctx, tx_id, selector, query, key_query, &collect)
            : dblm_delete_try_linear_plan(ctx, tx_id, selector, query, &collect);
        if (collect.exceeded && key_query) {
            plan_rc = 0;
            ctx->panic_detail[0] = '\0';
        }
        if (plan_rc < 0 || (collect.failed && !collect.exceeded)) {
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                     collect.failed ? "dblm.delete.memory" : "dblm.delete.plan");
            goto done;
        }
        if (plan_rc == 0) {
            dblm_delete_collect_free(&collect);
            collect.ctx = ctx; collect.query = query; collect.key_query = key_query;
            collect.json_format = json_format;
            /* If the indexed candidate program is unavailable or exceeds its
             * bounded working set, evaluate and delete directly while walking
             * the primary cursor. No unbounded key list is built. */
            uint64_t streamed_deleted = 0;
            if (flat_dblm_scan_delete(ctx->dblm, tx_id, dblm_task_id(ctx),
                    selector->kind, selector->start, selector->start_len,
                    selector->end, selector->end_len, dblm_delete_stream_item,
                    &collect, &streamed_deleted, err, sizeof(err), &code) != 0) {
                if (!ctx->panic_detail[0])
                    snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", err);
                goto done;
            }
            *deleted += streamed_deleted;
            streamed = 1;
        }
    } else {
        /* clear() and prefix deletion are naturally streaming: the write
         * cursor removes each record and its secondary-index postings in the
         * same transaction. */
        uint64_t streamed_deleted = 0;
        if (flat_dblm_scan_delete(ctx->dblm, tx_id, dblm_task_id(ctx),
                selector->kind, selector->start, selector->start_len,
                selector->end, selector->end_len, dblm_delete_stream_item,
                &collect, &streamed_deleted, err, sizeof(err), &code) != 0) {
            if (!ctx->panic_detail[0])
                snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", err);
            goto done;
        }
        *deleted += streamed_deleted;
        streamed = 1;
    }
    if (!streamed) {
        for (i = 0; i < collect.count; ++i) {
            int did_delete = 0;
            if (flat_dblm_del(ctx->dblm, tx_id, dblm_task_id(ctx),
                    collect.arena + collect.keys[i].offset, collect.keys[i].len, &did_delete,
                    err, sizeof(err), &code) != 0) {
                snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", err);
                goto done;
            }
            if (did_delete) (*deleted)++;
        }
    }
    if (flat_dblm_commit(ctx->dblm, tx_id, dblm_task_id(ctx), err, sizeof(err), &code) != 0) {
        owned_tx = 0; /* LMDB commit consumes the transaction even on failure. */
        snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", err);
        goto done;
    }
    owned_tx = 0;
    rc = 0;
done:
    if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), err, sizeof(err), &code);
    dblm_delete_collect_free(&collect);
    if (rc != 0) return dblm_lmdb_fail(ctx, "dblm.delete.failed", code);
    return 0;
}

int flat_native_dblm_del_where(FlatNativeCtx *ctx) {
    char buf[4096], *args[3], selector_text[2048], query_text[2048];
    const void *selector_bytes;
    size_t selector_len;
    FlatValue selector_value;
    DblmKeyFilter key_filter;
    void *query = NULL;
    uint32_t id;
    uint64_t deleted = 0;
    int argc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 3, &argc) != 0 || argc != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        flat_native_parse_expr(ctx, args[1], &selector_value) != 0 ||
        dblm_value_view(ctx, &selector_value, &selector_bytes, &selector_len) != 0 ||
        !selector_len || selector_len >= sizeof(selector_text) || memchr(selector_bytes, 0, selector_len) ||
        dblm_parse_text_arg(ctx, args[2], query_text, sizeof(query_text)) != 0)
        return dblm_fail(ctx, "dblm.delWhere.args");
    memcpy(selector_text, selector_bytes, selector_len); selector_text[selector_len] = 0;
    memset(&key_filter, 0, sizeof(key_filter));
    {
        char key_err[160] = {0};
        if (dblm_parse_key_filter(selector_text, &key_filter, key_err, sizeof(key_err)) != 0)
            return dblm_fail(ctx, key_err[0] ? key_err : "dblm.selector.invalid");
    }
    query = flat_json_query_compile(query_text);
    if (!query) { dblm_key_filter_destroy(&key_filter); return dblm_fail(ctx, "dblm.query.invalid"); }
    ctx->panic_detail[0] = 0;
    if (dblm_delete_selected(ctx, id, &key_filter.selector, query,
            key_filter.has_query ? &key_filter.query : NULL, &deleted) != 0) {
        flat_json_query_free(query); dblm_key_filter_destroy(&key_filter); return -1;
    }
    flat_json_query_free(query);
    dblm_key_filter_destroy(&key_filter);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)deleted);
}

int flat_native_dblm_del_prefix_keys(FlatNativeCtx *ctx) {
    char buf[4096], *args[2];
    uint32_t id;
    FlatValue prefix_value;
    const void *prefix;
    size_t prefix_len;
    DblmQuerySelector selector;
    uint64_t deleted = 0;
    int argc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_key(ctx, args[1], &prefix_value, &prefix, &prefix_len) != 0 || !prefix_len)
        return dblm_fail(ctx, "dblm.delPrefixKeys.args");
    memset(&selector, 0, sizeof(selector));
    selector.kind = FLAT_DBLM_SELECT_PREFIX;
    if (prefix_len >= sizeof(selector.start)) return dblm_fail(ctx, "dblm.delPrefixKeys.prefix");
    memcpy(selector.start, prefix, prefix_len); selector.start[prefix_len] = 0; selector.start_len = prefix_len;
    ctx->panic_detail[0] = 0;
    if (dblm_delete_selected(ctx, id, &selector, NULL, NULL, &deleted) != 0) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)deleted);
}

int flat_native_dblm_clear(FlatNativeCtx *ctx) {
    uint32_t id;
    DblmQuerySelector selector;
    uint64_t deleted = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "clear") != 0) return -1;
    memset(&selector, 0, sizeof(selector)); selector.kind = FLAT_DBLM_SELECT_ALL;
    ctx->panic_detail[0] = 0;
    if (dblm_delete_selected(ctx, id, &selector, NULL, NULL, &deleted) != 0) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)deleted);
}

int flat_native_dblm_reset(FlatNativeCtx *ctx) {
    uint32_t id;
    int code = 0;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "reset") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_reset(ctx->dblm, id, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0) {
        if (code == 0 && strcmp(ctx->panic_detail, "dblm.reset.busy") == 0)
            return dblm_fail(ctx, "dblm.reset.busy");
        return dblm_lmdb_fail(ctx, "dblm.reset.failed", code);
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dblm_query_scan_item(const void *key, size_t key_len,
                                const void *value, size_t value_len, void *user) {
    DblmQueryState *state = (DblmQueryState *)user;
    FlatNativeCtx *ctx = state->ctx;
    int matched = 1;
    if (state->index_candidates && !dblm_selector_matches(state->selector, key, key_len)) return 0;
    if (!state->index_candidates) state->records_fetched++;
    if (!state->count_only && state->limit == 0) return 1;
    state->records_evaluated++;
    if (state->key_query) {
        FlatDblmKeySegments segments;
        char key_err[160] = {0};
        int key_match = 0;
        if (flat_dblm_key_segments_parse((const char *)key, key_len,
                                         &segments, key_err, sizeof(key_err)) != 0) {
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", key_err[0] ? key_err : "dblm.key_tag.invalid");
            return -1;
        }
        if (flat_dblm_key_query_match(state->key_query, &segments, &key_match,
                                      key_err, sizeof(key_err)) != 0) {
            flat_dblm_key_segments_destroy(&segments);
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s", key_err[0] ? key_err : "dblm.key_tag.match_failed");
            return -1;
        }
        flat_dblm_key_segments_destroy(&segments);
        if (!key_match) return 0;
    }
    if (state->plan) {
        int query_rc = state->json_format == 1u
            ? flat_json_query_match_binary(ctx, state->plan, value, value_len, &matched)
            : flat_json_query_match(ctx, state->plan, value, value_len, &matched);
        if (query_rc == -2) {
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%s",
                     state->delete_collect ? "dblm.delete.memory" : "dblm.find.memory");
            return -1;
        }
        if (query_rc != 0) return 0; /* Non-JSON/binary records are not candidates. */
    }
    if (!matched) return 0;
    if (state->delete_collect) {
        if (dblm_delete_collect_key(state->delete_collect, key, key_len) != 0) {
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "dblm.delete.memory");
            return -1;
        }
        state->matched++;
        return 0;
    }
    if (state->count_only) {
        state->matched++;
        return 0;
    }
    if (state->matched < state->offset) {
        state->matched++;
        return 0;
    }
    if (state->item_count >= (int)state->limit) return 1;
    {
        FlatValue json_value, key_value, object_value;
        uint32_t object_id;
        char object_keys[2][FLAT_OBJ_KEY_MAX + 1] = {{0}};
        FlatValue object_values[2];
        int parse_rc = state->json_format == 1u
            ? (flat_dblm_bjson_decode(value, value_len, ctx->pool, ctx->coll,
                                      &json_value) == 0 ? 0 : 1)
            : flat_json_query_parse_value(value, value_len, ctx->pool, ctx->coll,
                                          &json_value);
        if (parse_rc < 0) {
            snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "dblm.find.json_memory");
            return -1;
        }
        if (parse_rc > 0) return 0;
        if (key_len <= FLAT_INLINE_STR_MAX) {
            if (flat_value_set_str_inline(&key_value, (const char *)key, key_len) != 0)
                return -1;
        } else {
            uint32_t ref_id;
            if (flat_pool_alloc_copy(ctx->pool, key, key_len, &ref_id) != 0 ||
                flat_value_set_str_ref(&key_value, ref_id) != 0)
                return -1;
        }
        snprintf(object_keys[0], sizeof(object_keys[0]), "key");
        snprintf(object_keys[1], sizeof(object_keys[1]), "value");
        object_values[0] = key_value;
        object_values[1] = json_value;
        if (flat_obj_build(ctx->coll, ctx->pool,
                           (const char (*)[FLAT_OBJ_KEY_MAX + 1])object_keys,
                           object_values, 2, &object_id) != 0 ||
            flat_value_set_object(&object_value, object_id) != 0)
            return -1;
        if (state->item_count == state->item_capacity) {
            int next_capacity = state->item_capacity ? state->item_capacity * 2 : 16;
            FlatValue *next;
            if (next_capacity > (int)state->limit) next_capacity = (int)state->limit;
            next = (FlatValue *)realloc(state->items, (size_t)next_capacity * sizeof(*next));
            if (!next) return -1;
            state->items = next;
            state->item_capacity = next_capacity;
        }
        flat_value_retain(ctx->coll, ctx->pool, &object_value);
        state->items[state->item_count++] = object_value;
        state->matched++;
    }
    return state->item_count >= (int)state->limit ? 1 : 0;
}

/* Cursor intersection callbacks already arrive in primary-key order. Count
 * the fetched record here because index_candidates suppresses scan accounting
 * in dblm_query_scan_item(). */
static int dblm_query_cursor_intersection_callback(const void *key, size_t key_len,
                                                   const void *value, size_t value_len,
                                                   void *user) {
    DblmQueryState *state = (DblmQueryState *)user;
    if (!(state->plan == NULL && (state->count_only || state->delete_collect)))
        state->records_fetched++;
    return dblm_query_scan_item(key, key_len, value, value_len, state);
}

static int dblm_parse_text_arg(FlatNativeCtx *ctx, const char *expr,
                               char *out, size_t out_cap) {
    FlatValue value;
    const void *bytes;
    size_t len;
    if (!out || !out_cap || flat_native_parse_expr(ctx, expr, &value) != 0 ||
        dblm_value_view(ctx, &value, &bytes, &len) != 0 || len >= out_cap ||
        memchr(bytes, 0, len) != NULL)
        return -1;
    if (len) memcpy(out, bytes, len);
    out[len] = '\0';
    return 0;
}


typedef struct DblmQueryCandidate {
    size_t key_offset;
    size_t key_len;
} DblmQueryCandidate;

typedef struct DblmQueryCandidateSet {
    DblmQueryCandidate *items;
    unsigned char *key_arena;
    unsigned char *matched_bits;
    uint32_t *matched_indices;
    size_t matched_count;
    size_t matched_capacity;
    size_t count;
    size_t capacity;
    size_t arena_len;
    size_t arena_capacity;
    size_t max_bytes; /* per-query allocation ceiling */
    size_t max_candidates;
    size_t marked;
    size_t merge_pos;
    uint64_t small_matched_bits;
    int match_mode; /* 1=sparse position vector, 2=inline bitmap, 3=heap bitmap */
    int intersection_strategy; /* 1=sorted_merge, 2=sparse_binary_probe, 3=streaming_postings */
    uint64_t stream_postings_read;
    uint64_t stream_index_probes;
    size_t stream_candidates_before;
    size_t stream_candidates_after;
    size_t stream_temporary_bytes;
    int numeric_range_used;
    int numeric_range_state; /* FLAT_DBLM_NUMERIC_LOOKUP_*; -1=not applicable */
    int numeric_range_fallback;
    uint64_t keytag_postings_read;
    int collect;
    int failed;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    size_t telemetry_peak_bytes;
#endif
} DblmQueryCandidateSet;

#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
static int dblm_query_explain_enabled(void) {
    const char *value = getenv("FLAT_DBLM_EXPLAIN");
    return value && strcmp(value, "1") == 0;
}

static const char *dblm_query_hint_type_name(int type) {
    return type == 1 ? "string" : type == 2 ? "number" : type == 3 ? "bool" : "unknown";
}

static void dblm_query_candidates_account(DblmQueryCandidateSet *set) {
    size_t bytes = set->capacity * sizeof(*set->items) + set->arena_capacity +
                   set->matched_capacity * sizeof(*set->matched_indices);
    if (set->match_mode == 3 && set->count) bytes += (set->count + 7u) / 8u;
    if (bytes > set->telemetry_peak_bytes) set->telemetry_peak_bytes = bytes;
}
#endif

static size_t dblm_query_candidate_bytes(const DblmQueryCandidateSet *set) {
    size_t bytes = set->capacity * sizeof(*set->items);
    if (set->arena_capacity > SIZE_MAX - bytes) return SIZE_MAX;
    bytes += set->arena_capacity;
    if (set->matched_capacity > (SIZE_MAX - bytes) / sizeof(*set->matched_indices)) return SIZE_MAX;
    bytes += set->matched_capacity * sizeof(*set->matched_indices);
    if (set->match_mode == 3 && set->count) {
        size_t bitmap = (set->count + 7u) / 8u;
        if (bitmap > SIZE_MAX - bytes) return SIZE_MAX;
        bytes += bitmap;
    }
    return bytes;
}

static const unsigned char *dblm_query_candidate_key(const DblmQueryCandidateSet *set,
                                                       const DblmQueryCandidate *candidate) {
    return set->key_arena + candidate->key_offset;
}

static int dblm_query_candidate_callback(const void *key, size_t key_len,
                                         const void *value, size_t value_len,
                                         void *user) {
    DblmQueryCandidateSet *set = (DblmQueryCandidateSet *)user;
    (void)value; (void)value_len;
    if (!set || set->failed) return -1;
    if (!set->collect && set->match_mode == 4) {
        size_t lo = 0, hi = set->count;
        set->stream_postings_read++;
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            const DblmQueryCandidate *candidate = &set->items[mid];
            const unsigned char *candidate_key = dblm_query_candidate_key(set, candidate);
            size_t n = candidate->key_len < key_len ? candidate->key_len : key_len;
            int cmp = n ? memcmp(candidate_key, key, n) : 0;
            if (!cmp) cmp = candidate->key_len < key_len ? -1 : candidate->key_len > key_len ? 1 : 0;
            if (cmp < 0) lo = mid + 1;
            else hi = mid;
        }
        if (lo < set->count) {
            const DblmQueryCandidate *candidate = &set->items[lo];
            const unsigned char *candidate_key = dblm_query_candidate_key(set, candidate);
            if (candidate->key_len == key_len && (!key_len || memcmp(candidate_key, key, key_len) == 0)) {
                unsigned char mask = (unsigned char)(1u << (lo & 7));
                unsigned char *slot = &set->matched_bits[lo >> 3];
                if (!(*slot & mask)) { *slot |= mask; set->marked++; }
            }
        }
        return set->marked == set->count ? 1 : 0;
    }
    if (!set->collect) {
        /* LMDB DUPSORT emits primary keys in bytewise order, just like the
         * sorted candidate array. A merge cursor avoids one binary search per
         * posting and lets us stop once the posting key passes every candidate. */
        while (set->merge_pos < set->count) {
            DblmQueryCandidate *candidate = &set->items[set->merge_pos];
            const unsigned char *candidate_key = dblm_query_candidate_key(set, candidate);
            size_t n = candidate->key_len < key_len ? candidate->key_len : key_len;
            int cmp = n ? memcmp(candidate_key, key, n) : 0;
            if (!cmp) cmp = candidate->key_len < key_len ? -1 : candidate->key_len > key_len ? 1 : 0;
            if (cmp < 0) { set->merge_pos++; continue; }
            if (cmp == 0) {
                size_t at = set->merge_pos++;
                if (set->match_mode == 1) {
                    uint32_t *next;
                    size_t cap;
                    if (at > UINT32_MAX) { set->failed = 1; return -1; }
                    if (set->matched_count == set->matched_capacity) {
                        cap = set->matched_capacity ? set->matched_capacity * 2 : 8;
                        if (cap < set->matched_capacity || cap > set->count) cap = set->count;
                        if (cap > SIZE_MAX / sizeof(*next)) { set->failed = 1; return -1; }
                        if (set->max_bytes) {
                            size_t bytes = set->capacity * sizeof(*set->items);
                            if (set->arena_capacity > SIZE_MAX - bytes) { set->failed = 1; return -1; }
                            bytes += set->arena_capacity;
                            if (cap > (SIZE_MAX - bytes) / sizeof(*next)) { set->failed = 1; return -1; }
                            bytes += cap * sizeof(*next);
                            if (bytes > set->max_bytes) { set->failed = 1; return -1; }
                        }
                        next = (uint32_t *)realloc(set->matched_indices, cap * sizeof(*next));
                        if (!next) { set->failed = 1; return -1; }
                        set->matched_indices = next; set->matched_capacity = cap;
                    }
                    set->matched_indices[set->matched_count++] = (uint32_t)at;
                    set->marked++;
                } else if (set->match_mode == 2) {
                    set->small_matched_bits |= (uint64_t)1u << at;
                    set->marked++;
                } else {
                    unsigned char mask = (unsigned char)(1u << (at & 7));
                    unsigned char *slot = &set->matched_bits[at >> 3];
                    if (!(*slot & mask)) { *slot |= mask; set->marked++; }
                }
                /* Every current candidate is present in this posting list. */
                if (set->marked == set->count) return 1;
            }
            return 0;
        }
        /* Current posting key sorts after the final candidate: no later
         * duplicate can contribute to the intersection. */
        return 1;
    }
    if (set->count >= (set->max_candidates ? set->max_candidates : (size_t)DBLM_QUERY_DEFAULT_MAX_CANDIDATES)) {
        set->failed = 1; return -1;
    }
    if (set->count == set->capacity) {
        size_t cap = set->capacity ? set->capacity * 2 : 32;
        size_t candidate_limit = set->max_candidates ? set->max_candidates : (size_t)DBLM_QUERY_DEFAULT_MAX_CANDIDATES;
        if (cap > candidate_limit) cap = candidate_limit;
        DblmQueryCandidate *next;
        if (cap < set->capacity || cap > SIZE_MAX / sizeof(*next)) { set->failed = 1; return -1; }
        if (set->max_bytes) {
            size_t bytes = cap * sizeof(*next);
            if (set->arena_capacity > SIZE_MAX - bytes) { set->failed = 1; return -1; }
            bytes += set->arena_capacity;
            if (set->matched_capacity > (SIZE_MAX - bytes) / sizeof(*set->matched_indices)) { set->failed = 1; return -1; }
            bytes += set->matched_capacity * sizeof(*set->matched_indices);
            if (set->match_mode == 3 && set->count) {
                size_t bitmap = (set->count + 7u) / 8u;
                if (bitmap > SIZE_MAX - bytes) { set->failed = 1; return -1; }
                bytes += bitmap;
            }
            if (bytes > set->max_bytes) { set->failed = 1; return -1; }
        }
        next = (DblmQueryCandidate *)realloc(set->items, cap * sizeof(*next));
        if (!next) { set->failed = 1; return -1; }
        set->items = next; set->capacity = cap;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        dblm_query_candidates_account(set);
#endif
    }
    {
        DblmQueryCandidate *c = &set->items[set->count];
        size_t needed, cap;
        unsigned char *arena;
        if (key_len > SIZE_MAX - set->arena_len) { set->failed = 1; return -1; }
        needed = set->arena_len + key_len;
        if (needed > set->arena_capacity) {
            cap = set->arena_capacity ? set->arena_capacity : 4096;
            while (cap < needed) {
                if (cap > SIZE_MAX / 2) { cap = needed; break; }
                cap *= 2;
            }
            if (set->max_bytes) {
                size_t bytes = set->capacity * sizeof(*set->items);
                if (cap > SIZE_MAX - bytes) { set->failed = 1; return -1; }
                bytes += cap;
                if (set->matched_capacity > (SIZE_MAX - bytes) / sizeof(*set->matched_indices)) { set->failed = 1; return -1; }
                bytes += set->matched_capacity * sizeof(*set->matched_indices);
                if (set->match_mode == 3 && set->count) {
                    size_t bitmap = (set->count + 7u) / 8u;
                    if (bitmap > SIZE_MAX - bytes) { set->failed = 1; return -1; }
                    bytes += bitmap;
                }
                if (bytes > set->max_bytes) { set->failed = 1; return -1; }
            }
            arena = (unsigned char *)realloc(set->key_arena, cap ? cap : 1);
            if (!arena) { set->failed = 1; return -1; }
            set->key_arena = arena; set->arena_capacity = cap;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            dblm_query_candidates_account(set);
#endif
        }
        c->key_offset = set->arena_len;
        c->key_len = key_len;
        if (key_len) memcpy(set->key_arena + set->arena_len, key, key_len);
        set->arena_len = needed;
        set->count++;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        dblm_query_candidates_account(set);
#endif
    }
    return 0;
}

static void dblm_query_candidates_free(DblmQueryCandidateSet *set) {
    if (!set) return;
    free(set->matched_bits);
    free(set->matched_indices);
    free(set->key_arena);
    free(set->items);
    memset(set, 0, sizeof(*set));
}

static int dblm_query_encode_hint(const void *plan, size_t ordinal,
                                  char *path, int *value_type,
                                  unsigned char **encoded, size_t *encoded_len) {
    char string_value[FLAT_INLINE_STR_MAX + 1];
    size_t string_len = 0;
    double number_value = 0.0;
    int bool_value = 0;
    *encoded = NULL; *encoded_len = 0;
    if (!flat_json_query_index_hint_at(plan, ordinal, path, FLAT_DBLM_INDEX_PATH_MAX + 1,
                                       value_type, string_value, sizeof(string_value),
                                       &string_len, &number_value, &bool_value)) return 0;
    if (*value_type == 1) {
        *encoded_len = string_len + 1; *encoded = (unsigned char *)malloc(*encoded_len);
        if (*encoded) { (*encoded)[0] = 1; if (string_len) memcpy(*encoded + 1, string_value, string_len); }
    } else if (*value_type == 3) {
        *encoded_len = 2; *encoded = (unsigned char *)malloc(2);
        if (*encoded) { (*encoded)[0] = 3; (*encoded)[1] = bool_value ? 1 : 0; }
    } else if (*value_type == 2) {
        uint64_t bits; int j;
        if (number_value == 0.0) number_value = 0.0;
        memcpy(&bits, &number_value, sizeof(bits));
        *encoded_len = 9; *encoded = (unsigned char *)malloc(9);
        if (*encoded) { (*encoded)[0] = 2; for (j = 0; j < 8; ++j) (*encoded)[j + 1] = (unsigned char)(bits >> (56 - j * 8)); }
    }
    return *encoded ? 1 : 0;
}

static int dblm_query_candidate_less(const DblmQueryCandidateSet *set,
                                    const DblmQueryCandidate *a,
                                    const DblmQueryCandidate *b) {
    size_t n = a->key_len < b->key_len ? a->key_len : b->key_len;
    int cmp = n ? memcmp(set->key_arena + a->key_offset,
                         set->key_arena + b->key_offset, n) : 0;
    if (cmp) return cmp < 0;
    return a->key_len < b->key_len;
}

static void dblm_query_candidate_merge_sort(DblmQueryCandidateSet *set,
                                             DblmQueryCandidate *tmp,
                                             size_t lo, size_t hi) {
    size_t mid, i, j, k;
    if (hi - lo < 2) return;
    mid = lo + (hi - lo) / 2;
    dblm_query_candidate_merge_sort(set, tmp, lo, mid);
    dblm_query_candidate_merge_sort(set, tmp, mid, hi);
    i = lo; j = mid; k = lo;
    while (i < mid && j < hi)
        tmp[k++] = dblm_query_candidate_less(set, &set->items[i], &set->items[j])
                 ? set->items[i++] : set->items[j++];
    while (i < mid) tmp[k++] = set->items[i++];
    while (j < hi) tmp[k++] = set->items[j++];
    memcpy(set->items + lo, tmp + lo, (hi - lo) * sizeof(*tmp));
}


/* Stage905: a query is recursively lowered once into a linear sequence of
 * index scans and set operations. Execution itself is iterative over slots. */
typedef enum {
    DBLM_LINEAR_INDEX_SCAN = 1,
    DBLM_LINEAR_UNION = 2,
    DBLM_LINEAR_INTERSECTION = 3,
    DBLM_LINEAR_KEYTAG_SCAN = 4,
    DBLM_LINEAR_CROSS_INTERSECTION = 5
} DblmLinearOpKind;

typedef struct {
    DblmLinearOpKind kind;
    int left_slot;
    int right_slot;
    int ast_node;
    char index_name[49];
    char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
    unsigned char *index_key;
    size_t index_key_len;
    uint64_t estimated_count;
    int exact; /* candidate set is exactly the predicate represented by ast_node */
} DblmLinearOp;

typedef struct {
    DblmLinearOp ops[256];
    size_t count;
    int root_slot;
    uint64_t total_records;
} DblmLinearPlan;

/* Collect a pure AND/intersection subtree into its sorted-index leaves.
 * Any union, Key Tags scan, or other composite makes the streaming path
 * inapplicable and leaves the established bounded executor in control. */
static int dblm_linear_collect_intersection_leaves(const DblmLinearPlan *plan,
                                                    int slot, int *leaves,
                                                    size_t capacity, size_t *count) {
    const DblmLinearOp *op;
    if (!plan || slot < 0 || (size_t)slot >= plan->count || !leaves || !count) return 0;
    op = &plan->ops[slot];
    if (op->kind == DBLM_LINEAR_INDEX_SCAN) {
        if (*count >= capacity) return 0;
        leaves[(*count)++] = slot;
        return 1;
    }
    if (op->kind != DBLM_LINEAR_INTERSECTION) return 0;
    return dblm_linear_collect_intersection_leaves(plan, op->left_slot, leaves, capacity, count) &&
           dblm_linear_collect_intersection_leaves(plan, op->right_slot, leaves, capacity, count);
}

static void dblm_linear_plan_free(DblmLinearPlan *plan) {
    size_t i;
    if (!plan) return;
    for (i = 0; i < plan->count; ++i) free(plan->ops[i].index_key);
    memset(plan, 0, sizeof(*plan));
    plan->root_slot = -1;
}

static void dblm_linear_plan_truncate(DblmLinearPlan *plan, size_t count) {
    if (!plan) return;
    while (plan->count > count) {
        --plan->count;
        free(plan->ops[plan->count].index_key);
        memset(&plan->ops[plan->count], 0, sizeof(plan->ops[plan->count]));
    }
}

static uint64_t dblm_linear_estimate_binary(DblmLinearOpKind kind,
                                            uint64_t left, uint64_t right,
                                            uint64_t total) {
    long double estimate;
    uint64_t cap;
    if (!total) return 0;
    if (kind == DBLM_LINEAR_INTERSECTION) {
        estimate = ((long double)left * (long double)right) / (long double)total;
        cap = left < right ? left : right;
    } else {
        estimate = (long double)left + (long double)right -
                   (((long double)left * (long double)right) / (long double)total);
        cap = total;
    }
    if (estimate < 0.0L) estimate = 0.0L;
    if (estimate > (long double)cap) estimate = (long double)cap;
    return (uint64_t)(estimate + 0.5L);
}

static int dblm_linear_encode_node(const void *query, size_t node,
                                   char *path, unsigned char **encoded,
                                   size_t *encoded_len) {
    char string_value[FLAT_INLINE_STR_MAX + 1];
    size_t string_len = 0, i;
    double number_value = 0.0;
    int bool_value = 0, type = 0;
    uint64_t bits;
    *encoded = NULL; *encoded_len = 0;
    if (!flat_json_query_index_hint_at_node(query, node, path,
            FLAT_DBLM_INDEX_PATH_MAX + 1, &type, string_value,
            sizeof(string_value), &string_len, &number_value, &bool_value)) return 0;
    if (type == 1) {
        *encoded_len = string_len + 1;
        *encoded = (unsigned char *)malloc(*encoded_len);
        if (*encoded) { (*encoded)[0] = 1; if (string_len) memcpy(*encoded + 1, string_value, string_len); }
    } else if (type == 3) {
        *encoded_len = 2; *encoded = (unsigned char *)malloc(2);
        if (*encoded) { (*encoded)[0] = 3; (*encoded)[1] = bool_value ? 1 : 0; }
    } else if (type == 2) {
        if (number_value == 0.0) number_value = 0.0;
        memcpy(&bits, &number_value, sizeof(bits));
        *encoded_len = 9; *encoded = (unsigned char *)malloc(9);
        if (*encoded) for (i = 0; i < 9; ++i)
            (*encoded)[i] = i == 0 ? 2 : (unsigned char)(bits >> (56 - (i - 1) * 8));
    }
    return *encoded ? 1 : 0;
}

/* Returns 1 when a safe candidate plan exists for this subtree, otherwise 0.
 * AND may retain either indexed child as a superset; OR requires both sides. */
static int dblm_linear_plan_node(FlatNativeCtx *ctx, uint32_t tx_id,
                                 const void *query, const FlatDblmIndexDef *defs,
                                 size_t def_count, uint64_t total_records,
                                 DblmLinearPlan *plan, int node_id,
                                 unsigned depth, int *out_slot) {
    int kind = 0, left_node = -1, right_node = -1;
    size_t checkpoint, di;
    if (!plan || depth > 256 || plan->count >= 256 ||
        !flat_json_query_node_info(query, (size_t)node_id, &kind, &left_node, &right_node)) return 0;
    checkpoint = plan->count;
    if (kind == 1 || kind == 2) {
        int left_slot = -1, right_slot = -1;
        int left_ok, right_ok;
        left_ok = dblm_linear_plan_node(ctx, tx_id, query, defs, def_count,
                    total_records, plan, left_node, depth + 1, &left_slot);
        if (!left_ok) dblm_linear_plan_truncate(plan, checkpoint);
        {
            size_t right_checkpoint = plan->count;
            right_ok = dblm_linear_plan_node(ctx, tx_id, query, defs, def_count,
                        total_records, plan, right_node, depth + 1, &right_slot);
            if (!right_ok) dblm_linear_plan_truncate(plan, right_checkpoint);
        }
        if (kind == 1) {
            if (!left_ok && !right_ok) { dblm_linear_plan_truncate(plan, checkpoint); return 0; }
            if (left_ok && !right_ok) { *out_slot = left_slot; return 1; }
            if (!left_ok && right_ok) { *out_slot = right_slot; return 1; }
        } else if (!left_ok || !right_ok) {
            dblm_linear_plan_truncate(plan, checkpoint);
            return 0;
        }
        if (plan->count >= 256) { dblm_linear_plan_truncate(plan, checkpoint); return 0; }
        {
            DblmLinearOp *op = &plan->ops[plan->count];
            memset(op, 0, sizeof(*op));
            op->kind = kind == 1 ? DBLM_LINEAR_INTERSECTION : DBLM_LINEAR_UNION;
            op->left_slot = left_slot;
            op->right_slot = right_slot;
            op->ast_node = node_id;
            op->exact = plan->ops[left_slot].exact && plan->ops[right_slot].exact;
            op->estimated_count = dblm_linear_estimate_binary(op->kind,
                plan->ops[left_slot].estimated_count,
                plan->ops[right_slot].estimated_count, total_records);
            *out_slot = (int)plan->count++;
        }
        return 1;
    }
    if (kind != 5) return 0;
    {
        char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
        unsigned char *encoded = NULL;
        size_t encoded_len = 0;
        uint64_t estimate = 0;
        int found = 0, code = 0;
        char err[128] = {0};
        if (!dblm_linear_encode_node(query, (size_t)node_id, path, &encoded, &encoded_len)) return 0;
        for (di = 0; di < def_count; ++di) {
            if (defs[di].ready && strcmp(defs[di].path, path) == 0) { found = 1; break; }
        }
        if (!found) { free(encoded); return 0; }
        if (flat_dblm_index_estimate(ctx->dblm, tx_id, dblm_task_id(ctx),
                defs[di].name, strlen(defs[di].name), path, strlen(path),
                encoded, encoded_len, &estimate, err, sizeof(err), &code) != 0) {
            free(encoded); ctx->panic_detail[0] = '\0'; return 0;
        }
        {
            DblmLinearOp *op = &plan->ops[plan->count];
            memset(op, 0, sizeof(*op));
            op->kind = DBLM_LINEAR_INDEX_SCAN;
            op->left_slot = op->right_slot = -1;
            op->ast_node = node_id;
            snprintf(op->index_name, sizeof(op->index_name), "%s", defs[di].name);
            snprintf(op->path, sizeof(op->path), "%s", path);
            op->index_key = encoded;
            op->index_key_len = encoded_len;
            op->estimated_count = estimate;
            op->exact = 1;
            *out_slot = (int)plan->count++;
        }
        return 1;
    }
}

static int dblm_linear_set_append(DblmQueryCandidateSet *dst,
                                  const DblmQueryCandidateSet *src) {
    size_t i;
    dst->collect = 1;
    for (i = 0; i < src->count; ++i) {
        const DblmQueryCandidate *item = &src->items[i];
        if (dblm_query_candidate_callback(src->key_arena + item->key_offset,
                item->key_len, NULL, 0, dst) != 0) return -1;
    }
    return 0;
}

static void dblm_linear_set_sort_unique(DblmQueryCandidateSet *set) {
    DblmQueryCandidate *tmp;
    size_t i, out;
    if (set->count < 2) return;
    if (set->max_bytes && (set->count > SIZE_MAX / sizeof(*tmp) ||
        dblm_query_candidate_bytes(set) > set->max_bytes ||
        set->count * sizeof(*tmp) > set->max_bytes - dblm_query_candidate_bytes(set))) {
        set->failed = 1; return;
    }
    tmp = (DblmQueryCandidate *)malloc(set->count * sizeof(*tmp));
    if (!tmp) { set->failed = 1; return; }
    dblm_query_candidate_merge_sort(set, tmp, 0, set->count);
    free(tmp);
    for (i = 1, out = 1; i < set->count; ++i) {
        DblmQueryCandidate *prev = &set->items[out - 1];
        DblmQueryCandidate *cur = &set->items[i];
        if (prev->key_len == cur->key_len &&
            (!cur->key_len || memcmp(set->key_arena + prev->key_offset,
                                     set->key_arena + cur->key_offset, cur->key_len) == 0)) continue;
        if (out != i) set->items[out] = *cur;
        out++;
    }
    set->count = out;
}

static void dblm_query_candidate_numeric_stats(DblmQueryCandidateSet *out,
        const DblmQueryCandidateSet *a, const DblmQueryCandidateSet *b) {
    int a_attempted = a->numeric_range_used || a->numeric_range_fallback;
    int b_attempted = b->numeric_range_used || b->numeric_range_fallback;
    out->numeric_range_used = a->numeric_range_used || b->numeric_range_used;
    out->numeric_range_fallback = a->numeric_range_fallback || b->numeric_range_fallback;
    out->numeric_range_state = a_attempted ? a->numeric_range_state :
                               (b_attempted ? b->numeric_range_state : -1);
    if (a_attempted && b_attempted && a->numeric_range_state != b->numeric_range_state)
        out->numeric_range_state = -2;
    out->keytag_postings_read = a->keytag_postings_read > UINT64_MAX - b->keytag_postings_read
        ? UINT64_MAX : a->keytag_postings_read + b->keytag_postings_read;
}

static int dblm_linear_set_union(DblmQueryCandidateSet *out,
                                 const DblmQueryCandidateSet *a,
                                 const DblmQueryCandidateSet *b,
                                 size_t max_bytes) {
    memset(out, 0, sizeof(*out));
    out->max_bytes = max_bytes;
    out->max_candidates = a->max_candidates;
    if (dblm_linear_set_append(out, a) != 0 || dblm_linear_set_append(out, b) != 0 || out->failed) return -1;
    out->collect = 0;
    dblm_linear_set_sort_unique(out);
    dblm_query_candidate_numeric_stats(out, a, b);
    return out->failed ? -1 : 0;
}

static size_t dblm_linear_live_bytes(const DblmQueryCandidateSet *slots, size_t count) {
    size_t i, total = 0;
    for (i = 0; i < count; ++i) {
        size_t bytes = slots[i].capacity * sizeof(*slots[i].items) +
                       slots[i].arena_capacity +
                       slots[i].matched_capacity * sizeof(*slots[i].matched_indices);
        if (slots[i].match_mode == 3 && slots[i].count)
            bytes += (slots[i].count + 7u) / 8u;
        if (bytes > SIZE_MAX - total) return SIZE_MAX;
        total += bytes;
    }
    return total;
}

static int dblm_query_candidate_compare(const DblmQueryCandidateSet *set,
                                        const DblmQueryCandidate *candidate,
                                        const unsigned char *key, size_t key_len) {
    const unsigned char *candidate_key = dblm_query_candidate_key(set, candidate);
    size_t n = candidate->key_len < key_len ? candidate->key_len : key_len;
    int cmp = n ? memcmp(candidate_key, key, n) : 0;
    if (!cmp) cmp = candidate->key_len < key_len ? -1 : candidate->key_len > key_len ? 1 : 0;
    return cmp;
}

/* Both direct cursor branch results are already sorted and unique. Merge them
 * linearly into a bounded output arena instead of concatenating and sorting. */
static int dblm_linear_set_union_sorted(DblmQueryCandidateSet *out,
        const DblmQueryCandidateSet *a, const DblmQueryCandidateSet *b,
        size_t max_bytes) {
    size_t i = 0, j = 0;
    memset(out, 0, sizeof(*out));
    out->max_bytes = max_bytes;
    out->max_candidates = a->max_candidates;
    out->collect = 1;
    while (i < a->count || j < b->count) {
        const DblmQueryCandidateSet *src;
        const DblmQueryCandidate *item;
        if (i >= a->count) {
            src = b; item = &b->items[j++];
        } else if (j >= b->count) {
            src = a; item = &a->items[i++];
        } else {
            const DblmQueryCandidate *ai = &a->items[i];
            const DblmQueryCandidate *bj = &b->items[j];
            const unsigned char *ak = dblm_query_candidate_key(a, ai);
            size_t n = ai->key_len < bj->key_len ? ai->key_len : bj->key_len;
            int cmp = n ? memcmp(ak, dblm_query_candidate_key(b, bj), n) : 0;
            if (!cmp) cmp = ai->key_len < bj->key_len ? -1 : ai->key_len > bj->key_len ? 1 : 0;
            if (cmp < 0) { src = a; item = ai; i++; }
            else if (cmp > 0) { src = b; item = bj; j++; }
            else { src = a; item = ai; i++; j++; }
        }
        if (dblm_query_candidate_callback(dblm_query_candidate_key(src, item),
                item->key_len, NULL, 0, out) != 0) {
            out->collect = 0;
            return -1;
        }
    }
    out->collect = 0;
    dblm_query_candidate_numeric_stats(out, a, b);
    return out->failed ? -1 : 0;
}

/* Intersect sorted unique candidate sets. For strongly skewed cardinalities,
 * probe the larger set with binary search while compacting the smaller set in
 * place. This avoids allocating a third descriptor array and key arena. For
 * similarly sized sets, a linear merge remains cheaper. */
static int dblm_linear_set_intersection(DblmQueryCandidateSet *out,
                                        DblmQueryCandidateSet *a,
                                        DblmQueryCandidateSet *b,
                                        size_t max_bytes) {
    size_t i = 0, j = 0;
    memset(out, 0, sizeof(*out));
    out->max_bytes = max_bytes;
    out->max_candidates = a->max_candidates;
    if (a->count && b->count &&
        ((a->count <= SIZE_MAX / 8u && b->count >= a->count * 8u) ||
         (b->count <= SIZE_MAX / 8u && a->count >= b->count * 8u))) {
        DblmQueryCandidateSet *small = a->count <= b->count ? a : b;
        DblmQueryCandidateSet *large = small == a ? b : a;
        size_t write = 0;
        for (i = 0; i < small->count; ++i) {
            const DblmQueryCandidate *candidate = &small->items[i];
            const unsigned char *key = dblm_query_candidate_key(small, candidate);
            size_t lo = 0, hi = large->count;
            while (lo < hi) {
                size_t mid = lo + (hi - lo) / 2;
                int cmp = dblm_query_candidate_compare(large, &large->items[mid], key, candidate->key_len);
                if (cmp < 0) lo = mid + 1;
                else hi = mid;
            }
            if (lo < large->count &&
                dblm_query_candidate_compare(large, &large->items[lo], key, candidate->key_len) == 0) {
                if (write != i) small->items[write] = small->items[i];
                write++;
            }
        }
        small->count = write;
        small->collect = 0;
        small->intersection_strategy = 2;
        *out = *small;
        dblm_query_candidate_numeric_stats(out, a, b);
        memset(small, 0, sizeof(*small));
        return 0;
    }
    out->collect = 1;
    while (i < a->count && j < b->count) {
        const DblmQueryCandidate *ai = &a->items[i], *bj = &b->items[j];
        const unsigned char *ak = dblm_query_candidate_key(a, ai);
        int cmp = -dblm_query_candidate_compare(b, bj, ak, ai->key_len);
        if (cmp < 0) i++;
        else if (cmp > 0) j++;
        else {
            if (dblm_query_candidate_callback(ak, ai->key_len, NULL, 0, out) != 0) return -1;
            i++; j++;
        }
    }
    out->collect = 0;
    out->intersection_strategy = 1;
    dblm_query_candidate_numeric_stats(out, a, b);
    return out->failed ? -1 : 0;
}

/* Key Tags postings are authoritative only after the persistent backfill has
 * published READY. This planner deliberately builds a candidate superset:
 * AND may use either indexed child, while OR requires both children. NOT and
 * absence predicates remain on the correctness-first primary scan path. */
static int dblm_keytag_plan_node(FlatNativeCtx *ctx, uint32_t tx_id,
                                const FlatDblmKeyQuery *query, int node_id,
                                DblmQueryCandidateSet *out, unsigned depth,
                                size_t max_candidates, size_t max_bytes) {
    const FlatDblmKeyQueryNode *node;
    int rc;
    if (!query || !out || node_id < 0 || (size_t)node_id >= query->count || depth > 128)
        return 0;
    node = &query->nodes[node_id];
    memset(out, 0, sizeof(*out));
    out->numeric_range_state = -1;
    out->max_candidates = max_candidates;
    out->max_bytes = max_bytes;
    if (node->kind == FLAT_DBLM_KQ_AND || node->kind == FLAT_DBLM_KQ_OR) {
        DblmQueryCandidateSet left, right;
        int left_rc, right_rc;
        memset(&left, 0, sizeof(left)); memset(&right, 0, sizeof(right));
        left.numeric_range_state = right.numeric_range_state = -1;
        left_rc = dblm_keytag_plan_node(ctx, tx_id, query, node->left, &left,
                                       depth + 1, max_candidates, max_bytes);
        right_rc = dblm_keytag_plan_node(ctx, tx_id, query, node->right, &right,
                                        depth + 1, max_candidates, max_bytes);
        if (left_rc < 0 || right_rc < 0) {
            dblm_query_candidates_free(&left); dblm_query_candidates_free(&right);
            return -1;
        }
        if (node->kind == FLAT_DBLM_KQ_AND && (left_rc == 0 || right_rc == 0)) {
            if (left_rc == 1) { *out = left; memset(&left, 0, sizeof(left)); }
            else if (right_rc == 1) { *out = right; memset(&right, 0, sizeof(right)); }
            dblm_query_candidates_free(&left); dblm_query_candidates_free(&right);
            return (left_rc == 1 || right_rc == 1) ? 1 : 0;
        }
        if (left_rc != 1 || right_rc != 1) {
            dblm_query_candidates_free(&left); dblm_query_candidates_free(&right);
            return 0;
        }
        {
            size_t live_bytes = dblm_query_candidate_bytes(&left);
            size_t right_bytes = dblm_query_candidate_bytes(&right);
            size_t remaining;
            if (right_bytes > SIZE_MAX - live_bytes ||
                live_bytes + right_bytes >= max_bytes) {
                dblm_query_candidates_free(&left); dblm_query_candidates_free(&right);
                return 0;
            }
            remaining = max_bytes - live_bytes - right_bytes;
        rc = node->kind == FLAT_DBLM_KQ_AND
           ? dblm_linear_set_intersection(out, &left, &right, remaining)
           : dblm_linear_set_union(out, &left, &right, remaining);
        }
        dblm_query_candidates_free(&left); dblm_query_candidates_free(&right);
        if (rc != 0) { dblm_query_candidates_free(out); return 0; }
        return 1;
    }
    if (node->kind == FLAT_DBLM_KQ_NOT) return 0;
    {
        int atom_kind = -1, compare = 0;
        int64_t integer_value = 0, integer_upper = 0;
        const char *string_value = NULL;
        uint64_t ignored = 0;
        int numeric_index_state = -1;
        char err[128] = {0};
        int code = 0;
        if (node->kind == FLAT_DBLM_KQ_EXISTS) atom_kind = 0;
        else if (node->kind == FLAT_DBLM_KQ_BOOL &&
                 node->compare == FLAT_DBLM_KQ_EQ && node->boolean_value)
            atom_kind = 1;
        else if (node->kind == FLAT_DBLM_KQ_INT_CMP &&
                 node->compare != FLAT_DBLM_KQ_NE) {
            atom_kind = 2; compare = (int)node->compare;
            integer_value = node->integer_value;
        } else if (node->kind == FLAT_DBLM_KQ_INT_BETWEEN) {
            atom_kind = 2; compare = 6;
            integer_value = node->integer_value; integer_upper = node->integer_upper;
        } else if (node->kind == FLAT_DBLM_KQ_STRING_CMP &&
                   node->compare == FLAT_DBLM_KQ_EQ) {
            atom_kind = 3; string_value = node->string_value;
        }
        if (atom_kind < 0 || !node->field) return 0;
        out->collect = 1;
        if (atom_kind == 2 && ((compare >= FLAT_DBLM_KQ_GT && compare <= FLAT_DBLM_KQ_LE) || compare == 6)) {
            rc = flat_dblm_numeric_keytag_lookup_range(ctx->dblm, tx_id, dblm_task_id(ctx),
                    node->field, compare, integer_value, integer_upper,
                    dblm_query_candidate_callback, out, &ignored, &numeric_index_state,
                    err, sizeof(err), &code);
            out->numeric_range_state = numeric_index_state;
            if (rc == 0) {
                out->numeric_range_used = 1;
                out->keytag_postings_read = ignored;
            }
            /* An unavailable or not-yet-built numeric index keeps the existing
             * dictionary-based Key Tags path as a correctness-preserving fallback. */
            if (rc == 1) {
                out->numeric_range_fallback = 1;
                rc = flat_dblm_keytag_lookup_atom(ctx->dblm, tx_id, dblm_task_id(ctx),
                        node->field, atom_kind, compare, integer_value, integer_upper,
                        string_value, dblm_query_candidate_callback, out, &ignored,
                        err, sizeof(err), &code);
                out->keytag_postings_read = ignored;
            }
        } else {
            rc = flat_dblm_keytag_lookup_atom(ctx->dblm, tx_id, dblm_task_id(ctx),
                    node->field, atom_kind, compare, integer_value, integer_upper,
                    string_value, dblm_query_candidate_callback, out, &ignored,
                    err, sizeof(err), &code);
            out->keytag_postings_read = ignored;
        }
        out->collect = 0;
        if (rc == 1) { dblm_query_candidates_free(out); return 0; }
        if (out->failed) {
            dblm_query_candidates_free(out);
            ctx->panic_detail[0] = '\0';
            return 0; /* bounded candidate materialization: use primary scan */
        }
        if (rc != 0) {
            dblm_query_candidates_free(out);
            if (rc < 0) snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                                 err[0] ? err : "dblm.keyTag.lookup.failed");
            return rc < 0 ? -1 : 0;
        }
        dblm_linear_set_sort_unique(out);
        if (out->failed) {
            dblm_query_candidates_free(out);
            return 0; /* temporary sort storage also obeys the query budget */
        }
        return 1;
    }
}

/* Stage952 streaming intersection: accept only positive, indexable atoms
 * under AND. Posting callbacks probe the sorted JSON candidate set and mark
 * survivors in a bounded bitmap; no Key Tags candidate array is materialized. */
static int dblm_keytag_streamable_node(const FlatDblmKeyQuery *query,
                                       int node_id, unsigned depth) {
    const FlatDblmKeyQueryNode *node;
    if (!query || node_id < 0 || (size_t)node_id >= query->count || depth > 128) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_AND)
        return dblm_keytag_streamable_node(query, node->left, depth + 1) &&
               dblm_keytag_streamable_node(query, node->right, depth + 1);
    if (node->kind == FLAT_DBLM_KQ_EXISTS) return node->field && node->field[0];
    if (node->kind == FLAT_DBLM_KQ_BOOL)
        return node->field && node->field[0] && node->compare == FLAT_DBLM_KQ_EQ && node->boolean_value;
    if (node->kind == FLAT_DBLM_KQ_INT_CMP)
        return node->field && node->field[0] && node->compare != FLAT_DBLM_KQ_NE;
    if (node->kind == FLAT_DBLM_KQ_INT_BETWEEN) return node->field && node->field[0];
    if (node->kind == FLAT_DBLM_KQ_STRING_CMP)
        return node->field && node->field[0] && node->compare == FLAT_DBLM_KQ_EQ;
    return 0;
}

static int dblm_keytag_stream_apply_node(FlatNativeCtx *ctx, uint32_t tx_id,
        const FlatDblmKeyQuery *query, int node_id,
        DblmQueryCandidateSet *candidates, unsigned depth) {
    const FlatDblmKeyQueryNode *node;
    int atom_kind = -1, compare = 0, rc, code = 0;
    int64_t integer_value = 0, integer_upper = 0;
    const char *string_value = NULL;
    uint64_t postings_read = 0;
    size_t before, bitmap_len, candidate_bytes, read, write;
    char err[128] = {0};
    if (!query || !candidates || node_id < 0 || (size_t)node_id >= query->count || depth > 128) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_AND) {
        rc = dblm_keytag_stream_apply_node(ctx, tx_id, query, node->left, candidates, depth + 1);
        if (rc != 1 || !candidates->count) return rc;
        return dblm_keytag_stream_apply_node(ctx, tx_id, query, node->right, candidates, depth + 1);
    }
    if (!candidates->count) return 1;
    if (node->kind == FLAT_DBLM_KQ_EXISTS) atom_kind = 0;
    else if (node->kind == FLAT_DBLM_KQ_BOOL) atom_kind = 1;
    else if (node->kind == FLAT_DBLM_KQ_INT_CMP) {
        atom_kind = 2; compare = (int)node->compare; integer_value = node->integer_value;
    } else if (node->kind == FLAT_DBLM_KQ_INT_BETWEEN) {
        atom_kind = 2; compare = 6; integer_value = node->integer_value; integer_upper = node->integer_upper;
    } else if (node->kind == FLAT_DBLM_KQ_STRING_CMP) {
        atom_kind = 3; string_value = node->string_value;
    }
    if (atom_kind < 0 || !node->field) return 0;
    before = candidates->count;
    bitmap_len = (before + 7u) / 8u;
    candidate_bytes = dblm_query_candidate_bytes(candidates);
    if (candidate_bytes == SIZE_MAX || bitmap_len > SIZE_MAX - candidate_bytes ||
        (candidates->max_bytes && candidate_bytes + bitmap_len > candidates->max_bytes)) return 0;
    candidates->matched_bits = (unsigned char *)calloc(bitmap_len ? bitmap_len : 1, 1);
    if (!candidates->matched_bits) return 0;
    candidates->match_mode = 4;
    candidates->marked = 0;
    candidates->stream_temporary_bytes = bitmap_len;
    if (atom_kind == 2 && ((compare >= FLAT_DBLM_KQ_GT && compare <= FLAT_DBLM_KQ_LE) || compare == 6)) {
        int numeric_index_state = -1;
        rc = flat_dblm_numeric_keytag_lookup_range(ctx->dblm, tx_id, dblm_task_id(ctx),
                node->field, compare, integer_value, integer_upper,
                dblm_query_candidate_callback, candidates, &postings_read, &numeric_index_state,
                err, sizeof(err), &code);
        candidates->numeric_range_state = numeric_index_state;
        if (rc == 0) {
            candidates->numeric_range_used = 1;
            candidates->keytag_postings_read += postings_read;
        }
        if (rc == 1) {
            candidates->numeric_range_fallback = 1;
            rc = flat_dblm_keytag_lookup_atom(ctx->dblm, tx_id, dblm_task_id(ctx),
                    node->field, atom_kind, compare, integer_value, integer_upper,
                    string_value, dblm_query_candidate_callback, candidates, &postings_read,
                    err, sizeof(err), &code);
            candidates->keytag_postings_read += postings_read;
        }
    } else {
        rc = flat_dblm_keytag_lookup_atom(ctx->dblm, tx_id, dblm_task_id(ctx),
                node->field, atom_kind, compare, integer_value, integer_upper,
                string_value, dblm_query_candidate_callback, candidates, &postings_read,
                err, sizeof(err), &code);
        candidates->keytag_postings_read += postings_read;
    }
    candidates->match_mode = 0;
    if (rc == 1) { free(candidates->matched_bits); candidates->matched_bits = NULL; return 0; }
    if (rc != 0) {
        free(candidates->matched_bits); candidates->matched_bits = NULL;
        snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                 err[0] ? err : "dblm.keyTag.stream.failed");
        return -1;
    }
    for (read = 0, write = 0; read < before; ++read) {
        if (candidates->matched_bits[read >> 3] & (unsigned char)(1u << (read & 7))) {
            if (write != read) candidates->items[write] = candidates->items[read];
            write++;
        }
    }
    candidates->count = write;
    (void)postings_read; /* callback counts every posting key actually examined */
    candidates->stream_candidates_before += before;
    candidates->stream_candidates_after = write;
    candidates->intersection_strategy = 3;
    free(candidates->matched_bits); candidates->matched_bits = NULL;
    return 1;
}

/* Materialize the JSON secondary-index candidate program without executing it.
 * The caller owns the read/write transaction, allowing this set to be safely
 * intersected with Key Tags postings in the exact same LMDB snapshot. */
static int dblm_query_materialize_linear_candidates(FlatNativeCtx *ctx,
        uint32_t tx_id, const void *query, DblmQueryCandidateSet *result,
        size_t max_candidates, size_t max_bytes) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    DblmLinearPlan plan;
    DblmQueryCandidateSet slots[256];
    size_t def_count = 0, i;
    int code = 0, root_slot = -1, rc = 0, has_composite = 0;
    uint64_t total_records = 0, ignored = 0;
    memset(&plan, 0, sizeof(plan)); plan.root_slot = -1;
    memset(slots, 0, sizeof(slots));
    memset(result, 0, sizeof(*result));
    result->numeric_range_state = -1;
    result->max_candidates = max_candidates;
    result->max_bytes = max_bytes;
    if (!query) return 0;
    if (flat_dblm_index_list(ctx->dblm, tx_id, dblm_task_id(ctx), defs,
            FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0) { rc = -1; goto done; }
    if (!dblm_linear_plan_node(ctx, tx_id, query, defs, def_count, 0,
            &plan, flat_json_query_root_node(query), 0, &root_slot)) goto done;
    for (i = 0; i < plan.count; ++i)
        if (plan.ops[i].kind == DBLM_LINEAR_UNION ||
            plan.ops[i].kind == DBLM_LINEAR_INTERSECTION) has_composite = 1;
    if (has_composite && flat_dblm_count(ctx->dblm, tx_id, dblm_task_id(ctx),
            &total_records, ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
        ctx->panic_detail[0] = '\0'; goto done;
    }
    for (i = 0; i < plan.count; ++i) {
        DblmLinearOp *op = &plan.ops[i];
        if (op->kind == DBLM_LINEAR_UNION || op->kind == DBLM_LINEAR_INTERSECTION) {
            op->estimated_count = dblm_linear_estimate_binary(op->kind,
                plan.ops[op->left_slot].estimated_count,
                plan.ops[op->right_slot].estimated_count, total_records);
            if (op->kind == DBLM_LINEAR_INTERSECTION &&
                plan.ops[op->left_slot].estimated_count > plan.ops[op->right_slot].estimated_count) {
                int swap = op->left_slot; op->left_slot = op->right_slot; op->right_slot = swap;
            }
        }
    }
    if (root_slot < 0 || plan.ops[root_slot].estimated_count > max_candidates) goto done;
    for (i = 0; i < plan.count; ++i) {
        DblmLinearOp *op = &plan.ops[i];
        DblmQueryCandidateSet *out = &slots[i];
        if (op->kind == DBLM_LINEAR_INDEX_SCAN) {
            size_t live = dblm_linear_live_bytes(slots, plan.count);
            if (live >= max_bytes) goto done;
            out->max_bytes = max_bytes - live;
            out->max_candidates = max_candidates;
            out->collect = 1;
            if (flat_dblm_index_lookup(ctx->dblm, tx_id, dblm_task_id(ctx),
                    op->index_name, strlen(op->index_name), op->path, strlen(op->path),
                    op->index_key, op->index_key_len, UINT64_MAX, 0,
                    dblm_query_candidate_callback, out, &ignored,
                    ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0 || out->failed) {
                ctx->panic_detail[0] = '\0'; goto done;
            }
            out->collect = 0;
        } else {
            DblmQueryCandidateSet *left = &slots[op->left_slot];
            DblmQueryCandidateSet *right = &slots[op->right_slot];
            size_t live = dblm_linear_live_bytes(slots, plan.count);
            size_t remaining = live >= max_bytes ? 0 : max_bytes - live;
            if (!remaining) goto done;
            if ((op->kind == DBLM_LINEAR_UNION && dblm_linear_set_union(out,left,right,remaining) != 0) ||
                (op->kind == DBLM_LINEAR_INTERSECTION && dblm_linear_set_intersection(out,left,right,remaining) != 0)) goto done;
            dblm_query_candidates_free(left); dblm_query_candidates_free(right);
        }
        if (dblm_linear_live_bytes(slots, plan.count) > max_bytes) goto done;
    }
    *result = slots[root_slot];
    memset(&slots[root_slot], 0, sizeof(slots[root_slot]));
    rc = 1;
done:
    for (i = 0; i < 256; ++i) dblm_query_candidates_free(&slots[i]);
    dblm_linear_plan_free(&plan);
    if (rc != 1) dblm_query_candidates_free(result);
    return rc;
}

static int dblm_query_keytag_collect_atoms(const FlatDblmKeyQuery *query, int node_id,
        unsigned depth, FlatDblmKeyTagAtom *atoms, size_t capacity, size_t *count) {
    const FlatDblmKeyQueryNode *node;
    FlatDblmKeyTagAtom *out;
    if (!query || node_id < 0 || (size_t)node_id >= query->count || depth > 64) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_AND)
        return dblm_query_keytag_collect_atoms(query,node->left,depth+1,atoms,capacity,count) &&
               dblm_query_keytag_collect_atoms(query,node->right,depth+1,atoms,capacity,count);
    /* OR and NOT subtrees cannot independently provide a safe positive
     * candidate set. In an enclosing AND they may be omitted: any positive
     * sibling remains a superset, and the complete AST is rechecked later. */
    if (node->kind == FLAT_DBLM_KQ_OR || node->kind == FLAT_DBLM_KQ_NOT) return 1;
    if (!(node->kind == FLAT_DBLM_KQ_EXISTS ||
          (node->kind == FLAT_DBLM_KQ_BOOL && node->compare == FLAT_DBLM_KQ_EQ && node->boolean_value) ||
          (node->kind == FLAT_DBLM_KQ_INT_CMP && node->compare != FLAT_DBLM_KQ_NE) ||
          node->kind == FLAT_DBLM_KQ_INT_BETWEEN ||
          (node->kind == FLAT_DBLM_KQ_STRING_CMP && node->compare == FLAT_DBLM_KQ_EQ))) return 1;
    if (!node->field || !node->field[0]) return 1;
    if (*count >= capacity) return 0;
    out = &atoms[(*count)++]; memset(out,0,sizeof(*out)); out->field=node->field;
    if (node->kind == FLAT_DBLM_KQ_EXISTS) out->kind=0;
    else if (node->kind == FLAT_DBLM_KQ_BOOL && node->compare==FLAT_DBLM_KQ_EQ && node->boolean_value) out->kind=1;
    else if (node->kind == FLAT_DBLM_KQ_INT_CMP && node->compare!=FLAT_DBLM_KQ_NE) {out->kind=2;out->compare=(int)node->compare;out->integer_value=node->integer_value;}
    else if (node->kind == FLAT_DBLM_KQ_INT_BETWEEN) {out->kind=2;out->compare=6;out->integer_value=node->integer_value;out->integer_upper=node->integer_upper;}
    else if (node->kind == FLAT_DBLM_KQ_STRING_CMP && node->compare==FLAT_DBLM_KQ_EQ) {out->kind=3;out->string_value=node->string_value;}
    else {--(*count);return 0;}
    return out->field && out->field[0];
}

typedef struct DblmKeyTagCursorFilter {
    DblmQueryCandidateSet *result;
    const FlatDblmKeyQuery *query;
    FlatNativeCtx *ctx;
} DblmKeyTagCursorFilter;

static int dblm_query_keytag_pick_positive(const FlatDblmKeyQuery *query, int node_id,
        unsigned depth, const FlatDblmKeyQueryNode **picked) {
    const FlatDblmKeyQueryNode *node;
    if (!query || node_id < 0 || (size_t)node_id >= query->count || depth > 64) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_AND) {
        if (dblm_query_keytag_pick_positive(query, node->left, depth + 1, picked)) return 1;
        return dblm_query_keytag_pick_positive(query, node->right, depth + 1, picked);
    }
    if (node->kind == FLAT_DBLM_KQ_EXISTS ||
        (node->kind == FLAT_DBLM_KQ_BOOL && node->compare == FLAT_DBLM_KQ_EQ && node->boolean_value) ||
        (node->kind == FLAT_DBLM_KQ_INT_CMP && node->compare != FLAT_DBLM_KQ_NE) ||
        node->kind == FLAT_DBLM_KQ_INT_BETWEEN ||
        (node->kind == FLAT_DBLM_KQ_STRING_CMP && node->compare == FLAT_DBLM_KQ_EQ)) {
        *picked = node; return 1;
    }
    return 0;
}

/* A positive atom from an AND tree supplies a safe cursor candidate superset.
 * Re-evaluate the complete AST before accepting a candidate, so additional
 * atoms (including non-indexable ones) retain exact AND semantics. */
static int dblm_query_keytag_cursor_filter_callback(const void *key, size_t key_len,
        const void *value, size_t value_len, void *user) {
    DblmKeyTagCursorFilter *filter = (DblmKeyTagCursorFilter *)user;
    FlatDblmKeySegments segments;
    char err[160] = {0};
    int matched = 0, rc;
    if (!filter || !filter->result || !filter->query) return -1;
    if (flat_dblm_key_segments_parse((const char *)key, key_len, &segments, err, sizeof(err)) != 0) {
        snprintf(filter->ctx->panic_detail, sizeof(filter->ctx->panic_detail), "%.63s",
                 err[0] ? err : "dblm.key_tag.invalid");
        return -1;
    }
    rc = flat_dblm_key_query_match(filter->query, &segments, &matched, err, sizeof(err));
    flat_dblm_key_segments_destroy(&segments);
    if (rc != 0) {
        snprintf(filter->ctx->panic_detail, sizeof(filter->ctx->panic_detail), "%.63s",
                 err[0] ? err : "dblm.key_tag.match_failed");
        return -1;
    }
    return matched ? dblm_query_candidate_callback(key, key_len, value, value_len, filter->result) : 0;
}

/* Stage956/958 direct path: merge canonical-tag posting streams for one atom
 * or intersect per-atom posting unions for a complete positive AND tree, then
 * probe every READY JSON equality cursor. Unsupported Boolean/NOT/OR forms
 * retain the existing correctness-first planner and scan fallbacks. */
static int dblm_query_try_keytag_cursor_cross_root(FlatNativeCtx *ctx, uint32_t tx_id,
        const void *json_query, const FlatDblmKeyQuery *key_query, int key_root,
        size_t max_candidates, size_t max_bytes, DblmQueryCandidateSet *result,
        uint64_t *tag_reads, uint64_t *index_probes) {
    FlatDblmKeyQuery branch_query;
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    DblmLinearPlan plan;
    int leaf_slots[FLAT_DBLM_MAX_INDEXES];
    FlatDblmIndexScan scans[FLAT_DBLM_MAX_INDEXES];
    size_t def_count = 0, leaf_count = 0, i;
    size_t cursor_max_candidates = max_candidates, cursor_max_bytes = max_bytes;
    int root_slot = -1, rc = 0, code = 0;
    uint64_t emitted = 0, direct_tag_reads = 0, direct_unique = 0, direct_index_probes = 0;
    DblmKeyTagCursorFilter filter;
    FlatDblmKeyTagAtom atom_specs[FLAT_DBLM_MAX_INDEXES];
    size_t atom_count = 0;
    int atom_kind = -1, compare = 0, numeric_index_state = -1;
    int64_t integer_value = 0, integer_upper = 0;
    const char *string_value = NULL;
    char err[128] = {0};
    const FlatDblmKeyQueryNode *atom;
    memset(&plan, 0, sizeof(plan)); plan.root_slot = -1;
    memset(result, 0, sizeof(*result));
    result->numeric_range_state = -1;
    if (!key_query || key_root < 0 || (size_t)key_root >= key_query->count || !json_query) return 0;
    branch_query = *key_query;
    branch_query.root = key_root;
    key_query = &branch_query;
    atom = NULL;
    if (key_query->nodes[key_query->root].kind == FLAT_DBLM_KQ_AND) {
        if (!dblm_query_keytag_collect_atoms(key_query,key_query->root,0,atom_specs,
                FLAT_DBLM_MAX_INDEXES,&atom_count) || atom_count == 0) return 0;
        if (atom_count >= 2) {
            atom = &key_query->nodes[key_query->root];
            atom_kind = -2; /* dispatch to the multi-atom cursor executor below */
        } else if (!dblm_query_keytag_pick_positive(key_query,key_query->root,0,&atom) ||
                   !atom || !atom->field || !atom->field[0]) return 0;
    } else {
        if (!dblm_query_keytag_pick_positive(key_query,key_query->root,0,&atom) ||
            !atom || !atom->field || !atom->field[0]) return 0;
    }
    if (atom_kind != -2 && atom->kind == FLAT_DBLM_KQ_EXISTS) atom_kind = 0;
    else if (atom_kind != -2 && atom->kind == FLAT_DBLM_KQ_BOOL && atom->compare == FLAT_DBLM_KQ_EQ && atom->boolean_value) atom_kind = 1;
    else if (atom_kind != -2 && atom->kind == FLAT_DBLM_KQ_INT_CMP && atom->compare != FLAT_DBLM_KQ_NE) {
        atom_kind = 2; compare = (int)atom->compare; integer_value = atom->integer_value;
    } else if (atom_kind != -2 && atom->kind == FLAT_DBLM_KQ_INT_BETWEEN) {
        atom_kind = 2; compare = 6; integer_value = atom->integer_value; integer_upper = atom->integer_upper;
    } else if (atom_kind != -2 && atom->kind == FLAT_DBLM_KQ_STRING_CMP && atom->compare == FLAT_DBLM_KQ_EQ) {
        atom_kind = 3; string_value = atom->string_value;
    }
    if (atom_kind < 0 && atom_kind != -2) return 0;
    /* The numeric cursor's value-ordered posting buffer and the candidate
     * result set coexist only when the numeric index is READY. Split the
     * caller's budget between them in that case; dictionary fallback keeps
     * the full budget. The state probe reuses the caller's transaction. */
    if ((atom_kind == 2 && ((compare >= FLAT_DBLM_KQ_GT && compare <= FLAT_DBLM_KQ_LE) || compare == 6)) ||
        atom_kind == -2) {
        int has_numeric_range = atom_kind == 2;
        char state_err[128] = {0};
        int state_code = 0;
        if (atom_kind == -2) {
            size_t numeric_ranges = 0, ai;
            for (ai = 0; ai < atom_count; ++ai) {
                if (atom_specs[ai].kind == 2 &&
                    ((atom_specs[ai].compare >= FLAT_DBLM_KQ_GT && atom_specs[ai].compare <= FLAT_DBLM_KQ_LE) ||
                     atom_specs[ai].compare == 6)) numeric_ranges++;
            }
            has_numeric_range = numeric_ranges > 0;
        }
        if (has_numeric_range) {
            if (flat_dblm_numeric_keytag_index_state(ctx->dblm, tx_id, dblm_task_id(ctx),
                    &numeric_index_state, state_err, sizeof(state_err), &state_code) != 0) {
                snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                         state_err[0] ? state_err : "dblm.numericKeyTag.state.failed");
                return -1;
            }
            result->numeric_range_state = numeric_index_state;
            if (numeric_index_state == FLAT_DBLM_NUMERIC_LOOKUP_READY) {
                if (max_candidates < 2u || max_bytes < 2u) return 0;
                cursor_max_candidates = max_candidates / 2u;
                cursor_max_bytes = max_bytes / 2u;
            }
        }
    }
    if (flat_dblm_index_list(ctx->dblm, tx_id, dblm_task_id(ctx), defs,
            FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0) return -1;
    if (!dblm_linear_plan_node(ctx, tx_id, json_query, defs, def_count, 0,
            &plan, flat_json_query_root_node(json_query), 0, &root_slot)) goto done;
    if (root_slot < 0 || !dblm_linear_collect_intersection_leaves(&plan, root_slot,
            leaf_slots, FLAT_DBLM_MAX_INDEXES, &leaf_count) || leaf_count == 0 ||
        plan.count != leaf_count * 2 - 1) goto done;
    memset(scans, 0, sizeof(scans));
    for (i = 0; i < leaf_count; ++i) {
        DblmLinearOp *op = &plan.ops[leaf_slots[i]];
        scans[i].name = op->index_name; scans[i].name_len = strlen(op->index_name);
        scans[i].path = op->path; scans[i].path_len = strlen(op->path);
        scans[i].index_key = op->index_key; scans[i].index_key_len = op->index_key_len;
    }
    result->max_candidates = cursor_max_candidates;
    result->max_bytes = cursor_max_bytes;
    result->collect = 1;
    filter.result = result; filter.query = key_query; filter.ctx = ctx;
    if (atom_kind == -2)
        rc = flat_dblm_keytag_intersect_indexes_atoms(ctx->dblm,tx_id,dblm_task_id(ctx),
                atom_specs,atom_count,scans,leaf_count,dblm_query_keytag_cursor_filter_callback,
                &filter,&emitted,&direct_tag_reads,&direct_unique,&direct_index_probes,
                cursor_max_candidates,cursor_max_bytes,&result->numeric_range_state,
                &result->numeric_range_used,&result->stream_temporary_bytes,
                err,sizeof(err),&code);
    else
        rc = flat_dblm_keytag_intersect_indexes_atom(ctx->dblm, tx_id, dblm_task_id(ctx),
                atom->field, atom_kind, compare, integer_value, integer_upper, string_value,
                scans, leaf_count, dblm_query_keytag_cursor_filter_callback, &filter, &emitted,
                &direct_tag_reads, &direct_unique, &direct_index_probes,
                cursor_max_candidates, cursor_max_bytes, &result->numeric_range_state,
                &result->numeric_range_used, &result->stream_temporary_bytes,
                err, sizeof(err), &code);
    result->collect = 0;
    if (atom_kind == -2 && result->numeric_range_state == FLAT_DBLM_NUMERIC_LOOKUP_READY &&
        !result->numeric_range_used) result->numeric_range_fallback = 1;
    if (result->failed) {
        dblm_query_candidates_free(result);
        ctx->panic_detail[0] = '\0';
        rc = 0; goto done;
    }
    if (rc == 1) { dblm_query_candidates_free(result); rc = 0; goto done; }
    if (rc != 0) {
        dblm_query_candidates_free(result);
        snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                 err[0] ? err : "dblm.keyTag.cursorIntersection.failed");
        rc = -1; goto done;
    }
    result->intersection_strategy = 4;
    result->stream_postings_read = direct_tag_reads;
    result->stream_index_probes = direct_index_probes;
    result->stream_candidates_before = (size_t)direct_unique;
    result->stream_candidates_after = result->count;
    if (result->numeric_range_used) {
        size_t candidate_bytes = dblm_query_candidate_bytes(result);
        if (candidate_bytes == SIZE_MAX || candidate_bytes > max_bytes ||
            result->stream_temporary_bytes > max_bytes - candidate_bytes) {
            dblm_query_candidates_free(result);
            rc = 0; goto done;
        }
        result->stream_temporary_bytes += candidate_bytes;
    } else result->stream_temporary_bytes = 0;
    if (tag_reads) *tag_reads = direct_tag_reads;
    if (index_probes) *index_probes = direct_index_probes;
    rc = 1;
done:
    dblm_linear_plan_free(&plan);
    if (rc != 1) dblm_query_candidates_free(result);
    return rc;
}

/* Collect the leaves of an OR tree. Each leaf is planned independently;
 * every branch must have a complete direct cursor plan before the union is
 * accepted, otherwise the caller retains the correctness-first fallback. */
static int dblm_query_keytag_collect_or_branches(const FlatDblmKeyQuery *query,
        int node_id, unsigned depth, int *roots, size_t capacity, size_t *count) {
    const FlatDblmKeyQueryNode *node;
    if (!query || !roots || !count || node_id < 0 ||
        (size_t)node_id >= query->count || depth > 128) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_OR)
        return dblm_query_keytag_collect_or_branches(query, node->left, depth + 1,
                    roots, capacity, count) &&
               dblm_query_keytag_collect_or_branches(query, node->right, depth + 1,
                    roots, capacity, count);
    if (*count >= capacity) return 0;
    roots[(*count)++] = node_id;
    return 1;
}

/* Stage959: independently execute each OR branch using its own N-way Key Tags
 * posting intersection plus READY JSON equality cursors. The branch streams
 * are individually primary-key ordered; a bounded sorted union deduplicates
 * overlapping keys. If any branch is unsupported or the union exceeds the
 * query budget, discard the partial work and use the established scan path. */
static int dblm_query_try_keytag_or_cursor_union(FlatNativeCtx *ctx, uint32_t tx_id,
        const void *json_query, const FlatDblmKeyQuery *key_query,
        size_t max_candidates, size_t max_bytes, DblmQueryCandidateSet *result,
        uint64_t *tag_reads, size_t *candidates_before,
        size_t *candidates_after, size_t *temporary_bytes) {
    int roots[FLAT_DBLM_MAX_INDEXES];
    size_t branch_count = 0, i, peak_bytes = 0, before = 0;
    uint64_t reads = 0, probes = 0;
    DblmQueryCandidateSet accumulated;
    int rc = 0;
    memset(&accumulated, 0, sizeof(accumulated));
    memset(result, 0, sizeof(*result));
    result->numeric_range_state = -1;
    if (tag_reads) *tag_reads = 0;
    if (candidates_before) *candidates_before = 0;
    if (candidates_after) *candidates_after = 0;
    if (temporary_bytes) *temporary_bytes = 0;
    if (!key_query || key_query->root < 0 ||
        (size_t)key_query->root >= key_query->count ||
        key_query->nodes[key_query->root].kind != FLAT_DBLM_KQ_OR) return 0;
    if (!dblm_query_keytag_collect_or_branches(key_query, key_query->root, 0,
            roots, FLAT_DBLM_MAX_INDEXES, &branch_count) || branch_count < 2) return 0;
    for (i = 0; i < branch_count; ++i) {
        DblmQueryCandidateSet branch, merged;
        size_t accumulated_bytes = dblm_query_candidate_bytes(&accumulated);
        size_t branch_budget;
        uint64_t branch_reads = 0, branch_probes = 0;
        if (accumulated_bytes == SIZE_MAX || accumulated_bytes >= max_bytes) {
            rc = 0; goto done;
        }
        branch_budget = max_bytes - accumulated_bytes;
        memset(&branch, 0, sizeof(branch));
        memset(&merged, 0, sizeof(merged));
        rc = dblm_query_try_keytag_cursor_cross_root(ctx, tx_id, json_query,
                key_query, roots[i], max_candidates, branch_budget, &branch,
                &branch_reads, &branch_probes);
        if (rc != 1) {
            dblm_query_candidates_free(&branch);
            goto done;
        }
        if (branch_reads > UINT64_MAX - reads || branch_probes > UINT64_MAX - probes ||
            branch.stream_candidates_before > SIZE_MAX - before) {
            dblm_query_candidates_free(&branch);
            rc = 0; goto done;
        }
        reads += branch_reads;
        probes += branch_probes;
        before += branch.stream_candidates_before;
        if (dblm_query_candidate_bytes(&branch) > peak_bytes)
            peak_bytes = dblm_query_candidate_bytes(&branch);
        if (i == 0) {
            accumulated = branch;
            memset(&branch, 0, sizeof(branch));
            continue;
        }
        {
            size_t left_bytes = dblm_query_candidate_bytes(&accumulated);
            size_t right_bytes = dblm_query_candidate_bytes(&branch);
            size_t live_bytes, union_budget;
            if (left_bytes == SIZE_MAX || right_bytes == SIZE_MAX ||
                right_bytes > SIZE_MAX - left_bytes ||
                (live_bytes = left_bytes + right_bytes) >= max_bytes) {
                dblm_query_candidates_free(&branch);
                rc = 0; goto done;
            }
            union_budget = max_bytes - live_bytes;
            if (dblm_linear_set_union_sorted(&merged, &accumulated, &branch, union_budget) != 0) {
                dblm_query_candidates_free(&branch);
                dblm_query_candidates_free(&merged);
                rc = 0; goto done;
            }
            {
                size_t merged_bytes = dblm_query_candidate_bytes(&merged);
                if (merged_bytes == SIZE_MAX || merged_bytes > SIZE_MAX - live_bytes) {
                    dblm_query_candidates_free(&branch);
                    dblm_query_candidates_free(&merged);
                    rc = 0; goto done;
                }
                if (live_bytes + merged_bytes > peak_bytes)
                    peak_bytes = live_bytes + merged_bytes;
            }
        }
        dblm_query_candidates_free(&accumulated);
        dblm_query_candidates_free(&branch);
        accumulated = merged;
    }
    accumulated.intersection_strategy = 5;
    accumulated.stream_postings_read = reads;
    accumulated.stream_index_probes = probes;
    accumulated.stream_candidates_before = before;
    accumulated.stream_candidates_after = accumulated.count;
    accumulated.stream_temporary_bytes = peak_bytes;
    *result = accumulated;
    memset(&accumulated, 0, sizeof(accumulated));
    if (tag_reads) *tag_reads = reads;
    if (candidates_before) *candidates_before = before;
    if (candidates_after) *candidates_after = result->count;
    if (temporary_bytes) *temporary_bytes = peak_bytes;
    rc = 1;
done:
    dblm_query_candidates_free(&accumulated);
    if (rc != 1) dblm_query_candidates_free(result);
    return rc;
}

/* Try a bounded streaming cross-index plan. JSON index candidates are
 * materialized once; Key Tags posting cursors then filter that array in place.
 * Return 1 when handled, 0 when a safe caller fallback is required, -1 on DB error. */
static int dblm_query_try_stream_cross_candidates(FlatNativeCtx *ctx, uint32_t tx_id,
        const void *json_query, const FlatDblmKeyQuery *key_query,
        size_t max_candidates, size_t max_bytes, DblmQueryCandidateSet *result,
        uint64_t *postings_read, size_t *candidates_before,
        size_t *candidates_after, size_t *temporary_bytes) {
    int rc, ready = 0, code = 0;
    char err[128] = {0};
    DblmQueryCandidateSet json;
    memset(&json, 0, sizeof(json));
    if (postings_read) *postings_read = 0;
    if (candidates_before) *candidates_before = 0;
    if (candidates_after) *candidates_after = 0;
    if (temporary_bytes) *temporary_bytes = 0;
    if (!key_query) return 0;
    if (key_query->root >= 0 && (size_t)key_query->root < key_query->count &&
        key_query->nodes[key_query->root].kind == FLAT_DBLM_KQ_OR) {
        rc = dblm_query_try_keytag_or_cursor_union(ctx, tx_id, json_query, key_query,
                max_candidates, max_bytes, result, postings_read,
                candidates_before, candidates_after, temporary_bytes);
        if (rc == 1) return 1;
        if (rc < 0) return rc;
    }
    rc = dblm_query_try_keytag_cursor_cross_root(ctx, tx_id, json_query, key_query,
            key_query->root, max_candidates, max_bytes, result, postings_read, NULL);
    if (rc == 1) {
        if (candidates_before) *candidates_before = result->stream_candidates_before;
        if (candidates_after) *candidates_after = result->stream_candidates_after;
        if (temporary_bytes) *temporary_bytes = result->stream_temporary_bytes;
        return 1;
    }
    if (rc < 0) return rc;
    if (!dblm_keytag_streamable_node(key_query, key_query ? key_query->root : -1, 0)) return 0;
    if (flat_dblm_keytag_is_ready(ctx->dblm, tx_id, dblm_task_id(ctx), &ready,
            err, sizeof(err), &code) != 0) {
        snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "%.63s",
                 err[0] ? err : "dblm.keyTag.ready.failed");
        return -1;
    }
    if (!ready) return 0;
    rc = dblm_query_materialize_linear_candidates(ctx, tx_id, json_query, &json,
                                                   max_candidates, max_bytes);
    if (rc != 1) { dblm_query_candidates_free(&json); return rc < 0 ? -1 : 0; }
    json.max_candidates = max_candidates;
    json.max_bytes = max_bytes;
    if (candidates_before) *candidates_before = json.count;
    rc = dblm_keytag_stream_apply_node(ctx, tx_id, key_query, key_query->root, &json, 0);
    if (rc != 1) { dblm_query_candidates_free(&json); return rc < 0 ? -1 : 0; }
    if (postings_read) *postings_read = json.stream_postings_read;
    if (candidates_after) *candidates_after = json.count;
    if (temporary_bytes) *temporary_bytes = json.stream_temporary_bytes;
    *result = json;
    return 1;
}

/* Cross-index candidate planning. Key Tags and JSON indexes are materialized
 * under one snapshot, then intersected before primary values are fetched.
 * Either source alone remains a safe superset and can still be used when the
 * other source is unavailable. */
static int dblm_query_try_mixed_plan(FlatNativeCtx *ctx, uint32_t id,
        DblmQueryState *state, const DblmQuerySelector *selector) {
    DblmQueryCandidateSet tags, json, chosen, intersection;
    size_t max_candidates = 0, max_bytes = 0, i;
    uint32_t tx_id = 0, effective_id = id;
    int code = 0, owned_tx = 0, tag_rc = 0, json_rc = 0, rc = 0, streamed = 0;
    char tx_err[128] = {0};
    memset(&tags,0,sizeof(tags)); memset(&json,0,sizeof(json));
    memset(&chosen,0,sizeof(chosen)); memset(&intersection,0,sizeof(intersection));
    if (flat_dblm_query_limits(ctx->dblm,id,&max_candidates,&max_bytes) != 0) return 0;
    if (flat_dblm_begin(ctx->dblm,id,1,dblm_task_id(ctx),&tx_id,
            tx_err,sizeof(tx_err),&code) == 0) { effective_id=tx_id; owned_tx=1; }
    tag_rc = dblm_query_try_stream_cross_candidates(ctx, effective_id,
            state->plan, state->key_query, max_candidates, max_bytes, &chosen,
            NULL, NULL, NULL, NULL);
    if (tag_rc < 0) { rc=-1; goto done; }
    if (tag_rc == 1) streamed = 1;
    if (!streamed) {
        tag_rc = dblm_keytag_plan_node(ctx,effective_id,state->key_query,
                state->key_query->root,&tags,0,max_candidates,max_bytes);
        if (tag_rc < 0) { rc=-1; goto done; }
        {
            DblmQueryCandidateSet live[1];
            size_t used = 0, json_budget = max_bytes;
            if (tag_rc == 1) {
                live[0] = tags;
                used = dblm_linear_live_bytes(live, 1);
                json_budget = used >= max_bytes ? 0 : max_bytes - used;
            }
            json_rc = json_budget ? dblm_query_materialize_linear_candidates(ctx,effective_id,
                    state->plan,&json,max_candidates,json_budget) : 0;
        }
        if (json_rc < 0) { rc=-1; goto done; }
        if (tag_rc == 1 && json_rc == 1) {
            DblmQueryCandidateSet live[2];
            size_t used;
            live[0]=tags; live[1]=json; used=dblm_linear_live_bytes(live,2);
            if (used < max_bytes && dblm_linear_set_intersection(&intersection,
                    &tags,&json,max_bytes-used) == 0) {
                chosen=intersection; memset(&intersection,0,sizeof(intersection));
            } else if (tags.count <= json.count) { chosen=tags; memset(&tags,0,sizeof(tags)); }
            else { chosen=json; memset(&json,0,sizeof(json)); }
        } else if (tag_rc == 1) { chosen=tags; memset(&tags,0,sizeof(tags)); }
        else if (json_rc == 1) { chosen=json; memset(&json,0,sizeof(json)); }
        else goto done;
    }
    state->selector=selector; state->index_candidates=1;
    if (!state->count_only && state->limit == 0) { rc=1; goto done; }
    for (i=0;i<chosen.count;++i) {
        FlatValue value; const void *bytes=NULL; size_t len=0; int found=0, cb;
        const DblmQueryCandidate *candidate=&chosen.items[i];
        const unsigned char *key=dblm_query_candidate_key(&chosen,candidate);
        if (!dblm_selector_matches(selector,key,candidate->key_len)) continue;
        if (flat_dblm_get(ctx->dblm,effective_id,dblm_task_id(ctx),key,
                candidate->key_len,&value,ctx->pool,&found,ctx->panic_detail,
                sizeof(ctx->panic_detail),&code) != 0) { rc=-1; goto done; }
        if (!found || dblm_value_view(ctx,&value,&bytes,&len) != 0) continue;
        state->records_fetched++;
        cb=dblm_query_scan_item(key,candidate->key_len,bytes,len,state);
        if (cb < 0) { rc=-1; goto done; }
        if (cb > 0) break;
    }
    rc=1;
done:
    if (owned_tx) (void)flat_dblm_abort(ctx->dblm,tx_id,dblm_task_id(ctx),
                                         tx_err,sizeof(tx_err),&code);
    dblm_query_candidates_free(&tags); dblm_query_candidates_free(&json);
    dblm_query_candidates_free(&chosen); dblm_query_candidates_free(&intersection);
    if (rc < 0 && !ctx->panic_detail[0])
        snprintf(ctx->panic_detail,sizeof(ctx->panic_detail),"dblm.mixed.plan.failed");
    return rc;
}


static int dblm_delete_try_keytag_plan(FlatNativeCtx *ctx, uint32_t tx_id,
                                       const DblmQuerySelector *selector,
                                       const void *json_query,
                                       const FlatDblmKeyQuery *key_query,
                                       DblmDeleteCollect *collect) {
    DblmQueryCandidateSet tags, json, chosen, intersection;
    DblmQueryState state;
    size_t max_candidates = 0, max_bytes = 0, i;
    int tag_rc, json_rc, code = 0, rc = 0;
    memset(&tags,0,sizeof(tags)); memset(&json,0,sizeof(json));
    memset(&chosen,0,sizeof(chosen)); memset(&intersection,0,sizeof(intersection));
    if (flat_dblm_query_limits(ctx->dblm,tx_id,&max_candidates,&max_bytes) != 0) return 0;
    tag_rc=dblm_query_try_stream_cross_candidates(ctx,tx_id,json_query,key_query,
            max_candidates,max_bytes,&chosen,NULL,NULL,NULL,NULL);
    if (tag_rc < 0) { rc=-1; goto delete_mixed_done; }
    if (tag_rc != 1) {
        tag_rc=dblm_keytag_plan_node(ctx,tx_id,key_query,key_query->root,&tags,0,max_candidates,max_bytes);
        if (tag_rc < 0) { rc=-1; goto delete_mixed_done; }
        {
            DblmQueryCandidateSet live[1]; size_t used=0, json_budget=max_bytes;
            if (tag_rc == 1) { live[0]=tags; used=dblm_linear_live_bytes(live,1);
                json_budget=used>=max_bytes?0:max_bytes-used; }
            json_rc=json_budget?dblm_query_materialize_linear_candidates(ctx,tx_id,json_query,
                    &json,max_candidates,json_budget):0;
        }
        if (json_rc < 0) { rc=-1; goto delete_mixed_done; }
        if (tag_rc == 1 && json_rc == 1) {
            DblmQueryCandidateSet live[2]; size_t used;
            live[0]=tags; live[1]=json; used=dblm_linear_live_bytes(live,2);
            if (used < max_bytes && dblm_linear_set_intersection(&intersection,&tags,&json,max_bytes-used) == 0) {
                chosen=intersection; memset(&intersection,0,sizeof(intersection));
            } else if (tags.count <= json.count) { chosen=tags; memset(&tags,0,sizeof(tags)); }
            else { chosen=json; memset(&json,0,sizeof(json)); }
        } else if (tag_rc == 1) { chosen=tags; memset(&tags,0,sizeof(tags)); }
        else if (json_rc == 1) { chosen=json; memset(&json,0,sizeof(json)); }
        else goto delete_mixed_done;
    }
    memset(&state,0,sizeof(state));
    state.ctx=ctx; state.plan=json_query; state.count_only=1; state.limit=UINT64_MAX;
    state.json_format=collect->json_format;
    state.selector=selector; state.key_query=key_query; state.index_candidates=1;
    state.delete_collect=collect;
    for (i=0;i<chosen.count;++i) {
        FlatValue value; const void *bytes=NULL; size_t len=0; int found=0, cb;
        const DblmQueryCandidate *candidate=&chosen.items[i];
        const unsigned char *key=dblm_query_candidate_key(&chosen,candidate);
        if (!dblm_selector_matches(selector,key,candidate->key_len)) continue;
        if (flat_dblm_get(ctx->dblm,tx_id,dblm_task_id(ctx),key,candidate->key_len,
                &value,ctx->pool,&found,ctx->panic_detail,sizeof(ctx->panic_detail),&code) != 0) {
            rc=-1; goto delete_mixed_done;
        }
        if (!found || dblm_value_view(ctx,&value,&bytes,&len) != 0) continue;
        cb=dblm_query_scan_item(key,candidate->key_len,bytes,len,&state);
        if (cb < 0) { rc=-1; goto delete_mixed_done; }
    }
    rc=1;
delete_mixed_done:
    dblm_query_candidates_free(&tags); dblm_query_candidates_free(&json);
    dblm_query_candidates_free(&chosen); dblm_query_candidates_free(&intersection);
    return rc;
}

/* 1=handled, 0=use safe primary scan, -1=database/runtime failure. */
static int dblm_query_try_linear_plan(FlatNativeCtx *ctx, uint32_t id,
                                      const void *query, DblmQueryState *state,
                                      const DblmQuerySelector *selector,
                                      DblmLinearMetrics *metrics) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    DblmLinearPlan plan;
    DblmQueryCandidateSet slots[256];
    size_t def_count = 0, i;
    uint32_t tx_id = 0;
    int code = 0, owned_tx = 0, rc = 0, fallback = 0, root_slot = -1;
    int has_composite = 0, exact_json_plan = 0;
    const void *original_query = state->plan;
    char tx_err[128] = {0};
    uint64_t total_records = 0, ignored = 0;
    size_t query_max_candidates = 0, query_max_bytes = 0;
    if (flat_dblm_query_limits(ctx->dblm, id, &query_max_candidates, &query_max_bytes) != 0) return 0;
    memset(&plan, 0, sizeof(plan)); plan.root_slot = -1;
    memset(slots, 0, sizeof(slots));
    if (metrics) {
        memset(metrics, 0, sizeof(*metrics));
        for (i = 0; i < 256; ++i) metrics->actual_counts[i] = -1;
    }
    ctx->panic_detail[0] = '\0';
    if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id,
                        tx_err, sizeof(tx_err), &code) == 0) owned_tx = 1;
    else tx_id = id;
    if (flat_dblm_index_list(ctx->dblm, tx_id, dblm_task_id(ctx), defs,
            FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0) {
        rc = -1; goto linear_done;
    }
    /* Lower first using exact posting cardinalities. Only ask for the total
     * record count if a usable plan was found; ordinary scans should not pay
     * for planner statistics. */
    if (!dblm_linear_plan_node(ctx, tx_id, query, defs, def_count,
            0, &plan, flat_json_query_root_node(query), 0, &root_slot)) {
        fallback = 1; goto linear_done;
    }
    for (i = 0; i < plan.count; ++i)
        if (plan.ops[i].kind == DBLM_LINEAR_UNION ||
            plan.ops[i].kind == DBLM_LINEAR_INTERSECTION) has_composite = 1;
    if (has_composite && flat_dblm_count(ctx->dblm, tx_id, dblm_task_id(ctx), &total_records,
            ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
        fallback = 1; ctx->panic_detail[0] = '\0'; goto linear_done;
    }
    plan.total_records = total_records;
    for (i = 0; i < plan.count; ++i) {
        if (plan.ops[i].kind == DBLM_LINEAR_UNION ||
            plan.ops[i].kind == DBLM_LINEAR_INTERSECTION) {
            plan.ops[i].estimated_count = dblm_linear_estimate_binary(
                plan.ops[i].kind,
                plan.ops[plan.ops[i].left_slot].estimated_count,
                plan.ops[plan.ops[i].right_slot].estimated_count,
                total_records);
            if (plan.ops[i].kind == DBLM_LINEAR_INTERSECTION &&
                plan.ops[plan.ops[i].left_slot].estimated_count >
                plan.ops[plan.ops[i].right_slot].estimated_count) {
                int swap = plan.ops[i].left_slot;
                plan.ops[i].left_slot = plan.ops[i].right_slot;
                plan.ops[i].right_slot = swap;
            }
        }
    }
    plan.root_slot = root_slot;
    if (root_slot < 0 ||
        (plan.ops[root_slot].kind == DBLM_LINEAR_INDEX_SCAN &&
         plan.ops[root_slot].estimated_count == 0)) {
        if (metrics && root_slot >= 0) metrics->actual_counts[root_slot] = 0;
        state->selector = selector; state->index_candidates = 1;
        rc = 1; goto linear_done;
    }
    /* A complete plan made only from exact equality postings is already an
     * exact answer to JSON_QUERY. For FLJ1, do not reopen and re-evaluate the
     * same document after the posting cursor has proved the predicate. */
    exact_json_plan = state->json_format == 1u &&
        plan.ops[root_slot].ast_node == flat_json_query_root_node(query) &&
        plan.ops[root_slot].exact;
    if (exact_json_plan) state->plan = NULL;
    /* Stage953/954: merge pure AND index leaves directly from LMDB posting
     * cursors. The N-way executor keeps one cursor state per index and no
     * candidate arrays, independent of queryMaxCandidates. */
    {
        int leaf_slots[FLAT_DBLM_MAX_INDEXES];
        size_t leaf_count = 0;
        if (dblm_linear_collect_intersection_leaves(&plan, root_slot,
                leaf_slots, FLAT_DBLM_MAX_INDEXES, &leaf_count) && leaf_count >= 2 &&
            plan.count == leaf_count * 2 - 1) {
            FlatDblmIndexScan scans[FLAT_DBLM_MAX_INDEXES];
            uint64_t streamed_count = 0, merge_steps = 0;
            uint64_t cursor_reads[FLAT_DBLM_MAX_INDEXES] = {0};
            size_t leaf;
            int intersect_rc;
            memset(scans, 0, sizeof(scans));
            for (leaf = 0; leaf < leaf_count; ++leaf) {
                DblmLinearOp *op = &plan.ops[leaf_slots[leaf]];
                scans[leaf].name = op->index_name;
                scans[leaf].name_len = strlen(op->index_name);
                scans[leaf].path = op->path;
                scans[leaf].path_len = strlen(op->path);
                scans[leaf].index_key = op->index_key;
                scans[leaf].index_key_len = op->index_key_len;
            }
            state->selector = selector; state->index_candidates = 1;
            intersect_rc = flat_dblm_index_intersect_many_ex(ctx->dblm, tx_id,
                    dblm_task_id(ctx), scans, leaf_count,
                    !(exact_json_plan && (state->count_only || state->delete_collect)),
                    dblm_query_cursor_intersection_callback, state,
                    &streamed_count, cursor_reads, &merge_steps,
                    ctx->panic_detail, sizeof(ctx->panic_detail), &code);
            if (intersect_rc == 0) {
                if (metrics) {
                    metrics->actual_counts[root_slot] = (int64_t)streamed_count;
                    metrics->cursor_merge = 1;
                    metrics->cursor_multiway = leaf_count > 2;
                    metrics->cursor_merge_steps = merge_steps;
                    for (leaf = 0; leaf < leaf_count; ++leaf)
                        metrics->cursor_reads[leaf_slots[leaf]] = cursor_reads[leaf];
                }
                rc = 1; goto linear_done;
            }
            if (intersect_rc < 0) { rc = -1; goto linear_done; }
            ctx->panic_detail[0] = '\0';
            fallback = 1; goto linear_done;
        }
    }
    /* If the estimated candidate set is already larger than the bounded
     * materialization budget, a primary scan is safer and often cheaper. */
    if (plan.ops[root_slot].estimated_count > query_max_candidates) {
        fallback = 1; goto linear_done;
    }
    for (i = 0; i < plan.count; ++i) {
        DblmLinearOp *op = &plan.ops[i];
        DblmQueryCandidateSet *out = &slots[i];
        if (op->kind == DBLM_LINEAR_INDEX_SCAN) {
            size_t live_bytes = dblm_linear_live_bytes(slots, plan.count);
            if (live_bytes >= query_max_bytes) { fallback = 1; goto linear_done; }
            out->max_bytes = query_max_bytes - live_bytes;
            out->max_candidates = query_max_candidates;
            out->collect = 1;
            if (flat_dblm_index_lookup(ctx->dblm, tx_id, dblm_task_id(ctx),
                    op->index_name, strlen(op->index_name), op->path, strlen(op->path),
                    op->index_key, op->index_key_len, UINT64_MAX, 0,
                    dblm_query_candidate_callback, out, &ignored,
                    ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0 || out->failed) {
                fallback = 1; ctx->panic_detail[0] = '\0'; goto linear_done;
            }
            out->collect = 0;
        } else if (op->kind == DBLM_LINEAR_UNION ||
                   op->kind == DBLM_LINEAR_INTERSECTION) {
            DblmQueryCandidateSet *left_set = &slots[op->left_slot];
            DblmQueryCandidateSet *right_set = &slots[op->right_slot];
            size_t live_bytes = dblm_linear_live_bytes(slots, plan.count);
            size_t remaining = live_bytes >= query_max_bytes
                             ? 0 : query_max_bytes - live_bytes;
            if (!remaining) { fallback = 1; goto linear_done; }
            if ((op->kind == DBLM_LINEAR_UNION && dblm_linear_set_union(out, left_set, right_set, remaining) != 0) ||
                (op->kind == DBLM_LINEAR_INTERSECTION && dblm_linear_set_intersection(out, left_set, right_set, remaining) != 0)) {
                fallback = 1; goto linear_done;
            }
            /* Expression trees do not share subplans: once a parent slot is
             * materialized, its two input slots are dead and can be released. */
            dblm_query_candidates_free(left_set);
            dblm_query_candidates_free(right_set);
        }
        if (metrics) metrics->actual_counts[i] = (uint64_t)out->count;
        if (dblm_linear_live_bytes(slots, plan.count) > query_max_bytes) {
            fallback = 1; goto linear_done;
        }
    }
    state->selector = selector; state->index_candidates = 1;
    for (i = 0; i < slots[root_slot].count; ++i) {
        FlatValue value;
        const void *bytes = NULL;
        size_t len = 0;
        int found = 0, cb;
        const DblmQueryCandidate *candidate = &slots[root_slot].items[i];
        if (exact_json_plan && (state->count_only || state->delete_collect ||
                state->limit == 0 || state->matched < state->offset)) {
            /* Count/delete and find candidates skipped by limit/offset need
             * only the primary key once exact postings prove the predicate. */
            cb = dblm_query_scan_item(dblm_query_candidate_key(&slots[root_slot], candidate),
                                      candidate->key_len, NULL, 0, state);
        } else {
            if (flat_dblm_get(ctx->dblm, tx_id, dblm_task_id(ctx),
                    dblm_query_candidate_key(&slots[root_slot], candidate), candidate->key_len,
                    &value, ctx->pool, &found, ctx->panic_detail,
                    sizeof(ctx->panic_detail), &code) != 0) { rc = -1; goto linear_done; }
            if (!found || dblm_value_view(ctx, &value, &bytes, &len) != 0) continue;
            state->records_fetched++;
            cb = dblm_query_scan_item(dblm_query_candidate_key(&slots[root_slot], candidate),
                                      candidate->key_len, bytes, len, state);
        }
        if (cb < 0) { rc = -1; goto linear_done; }
        if (cb > 0) break;
    }
    rc = 1;
linear_done:
    if (fallback) state->plan = original_query;
    if (metrics) {
        metrics->records_fetched = state->records_fetched;
        metrics->records_evaluated = state->records_evaluated;
        metrics->records_matched = state->matched;
        metrics->fallback = fallback;
    }
    if (owned_tx) {
        if (rc < 0 || fallback) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        else if (flat_dblm_commit(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code) != 0) rc = -1;
    }
    for (i = 0; i < 256; ++i) dblm_query_candidates_free(&slots[i]);
    dblm_linear_plan_free(&plan);
    if (fallback) return 0;
    return rc;
}

static int dblm_delete_try_linear_plan(FlatNativeCtx *ctx, uint32_t tx_id,
                                       const DblmQuerySelector *selector,
                                       const void *query, DblmDeleteCollect *collect) {
    DblmQueryState state;
    int rc;
    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    state.plan = query;
    state.count_only = 1;
    state.json_format = collect->json_format;
    state.limit = UINT64_MAX;
    state.selector = selector;
    state.delete_collect = collect;
    /* tx_id is the caller-owned write transaction. The planner recognizes
     * transaction handles and therefore reads estimates, postings and primary
     * values from exactly the snapshot that will perform the deletes. */
    rc = dblm_query_try_linear_plan(ctx, tx_id, query, &state, selector, NULL);
    if (collect->exceeded) {
        ctx->panic_detail[0] = '\0';
        return 0;
    }
    return rc;
}

static int dblm_query_encode_union_hint(const void *plan, size_t branch, size_t ordinal,
                                        char *path, unsigned char **encoded,
                                        size_t *encoded_len) {
    char string_value[FLAT_INLINE_STR_MAX + 1];
    size_t string_len = 0;
    double number_value = 0.0;
    int bool_value = 0, type = 0, j;
    uint64_t bits;
    *encoded = NULL; *encoded_len = 0;
    if (!flat_json_query_index_union_hint_at(plan, branch, ordinal, path,
            FLAT_DBLM_INDEX_PATH_MAX + 1, &type, string_value,
            sizeof(string_value), &string_len, &number_value, &bool_value)) return 0;
    if (type == 1) {
        *encoded_len = string_len + 1; *encoded = (unsigned char *)malloc(*encoded_len);
        if (*encoded) { (*encoded)[0] = 1; if (string_len) memcpy(*encoded + 1, string_value, string_len); }
    } else if (type == 3) {
        *encoded_len = 2; *encoded = (unsigned char *)malloc(2);
        if (*encoded) { (*encoded)[0] = 3; (*encoded)[1] = bool_value ? 1 : 0; }
    } else if (type == 2) {
        if (number_value == 0.0) number_value = 0.0;
        memcpy(&bits, &number_value, sizeof(bits));
        *encoded_len = 9; *encoded = (unsigned char *)malloc(9);
        if (*encoded) { (*encoded)[0] = 2; for (j = 0; j < 8; ++j) (*encoded)[j + 1] = (unsigned char)(bits >> (56 - j * 8)); }
    }
    return *encoded ? 1 : 0;
}

/* Returns 1 when the OR was handled, 0 for a safe primary-scan fallback,
 * and -1 for a database/runtime error. */
static int dblm_query_try_union(FlatNativeCtx *ctx, uint32_t id, const void *plan,
                                DblmQueryState *state, const DblmQuerySelector *selector) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    char names[2][49], paths[2][FLAT_DBLM_INDEX_PATH_MAX + 1];
    unsigned char *keys[2] = {NULL, NULL};
    size_t key_lens[2] = {0, 0}, def_count = 0, branch, i;
    uint32_t tx_id = 0;
    int code = 0, owned_tx = 0, rc = 0, fallback = 0;
    char tx_err[128] = {0};
    uint64_t ignored = 0;
    size_t query_max_candidates = 0, query_max_bytes = 0;
    DblmQueryCandidateSet candidates;
    DblmQueryCandidate *tmp = NULL;
    size_t branches = flat_json_query_index_union_branch_count(plan);
    memset(&candidates, 0, sizeof(candidates));
    if (!branches) return 0;
    if (flat_dblm_query_limits(ctx->dblm, id, &query_max_candidates, &query_max_bytes) != 0) return 0;
    candidates.max_candidates = query_max_candidates;
    candidates.max_bytes = query_max_bytes;
    ctx->panic_detail[0] = '\0';
    if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id,
                        tx_err, sizeof(tx_err), &code) == 0) owned_tx = 1;
    else tx_id = id;
    if (flat_dblm_index_list(ctx->dblm, tx_id, dblm_task_id(ctx), defs,
            FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0) { rc = -1; goto union_done; }
    for (branch = 0; branch < branches; ++branch) {
        size_t di, ordinal, hint_count = flat_json_query_index_union_hint_count(plan, branch);
        int found = 0;
        for (ordinal = 0; ordinal < hint_count; ++ordinal) {
            unsigned char *encoded = NULL; size_t encoded_len = 0;
            char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
            if (!dblm_query_encode_union_hint(plan, branch, ordinal, path, &encoded, &encoded_len)) continue;
            for (di = 0; di < def_count; ++di)
                if (defs[di].ready && strcmp(defs[di].path, path) == 0) break;
            if (di == def_count) { free(encoded); continue; }
            snprintf(paths[branch], sizeof(paths[branch]), "%s", path);
            snprintf(names[branch], sizeof(names[branch]), "%s", defs[di].name);
            keys[branch] = encoded; key_lens[branch] = encoded_len; found = 1; break;
        }
        if (!found) { fallback = 1; goto union_done; }
    }
    candidates.collect = 1;
    for (branch = 0; branch < branches; ++branch) {
        if (flat_dblm_index_lookup(ctx->dblm, tx_id, dblm_task_id(ctx),
                names[branch], strlen(names[branch]), paths[branch], strlen(paths[branch]),
                keys[branch], key_lens[branch], UINT64_MAX, 0,
                dblm_query_candidate_callback, &candidates, &ignored,
                ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            fallback = 1; ctx->panic_detail[0] = '\0'; goto union_done;
        }
    }
    if (candidates.failed) { fallback = 1; goto union_done; }
    if (candidates.count > 1) {
        if (candidates.count > SIZE_MAX / sizeof(*tmp) ||
            dblm_query_candidate_bytes(&candidates) > query_max_bytes ||
            candidates.count * sizeof(*tmp) > query_max_bytes - dblm_query_candidate_bytes(&candidates)) {
            fallback = 1; goto union_done;
        }
        tmp = (DblmQueryCandidate *)malloc(candidates.count * sizeof(*tmp));
        if (!tmp) { fallback = 1; goto union_done; }
        dblm_query_candidate_merge_sort(&candidates, tmp, 0, candidates.count);
        free(tmp); tmp = NULL;
        /* Compact duplicate primary keys from overlapping OR branches. */
        for (i = 1, branch = 1; i < candidates.count; ++i) {
            DblmQueryCandidate *prev = &candidates.items[branch - 1];
            DblmQueryCandidate *cur = &candidates.items[i];
            if (prev->key_len == cur->key_len &&
                (!cur->key_len || memcmp(candidates.key_arena + prev->key_offset,
                                         candidates.key_arena + cur->key_offset,
                                         cur->key_len) == 0)) continue;
            if (branch != i) candidates.items[branch] = *cur;
            branch++;
        }
        candidates.count = branch;
    }
    candidates.collect = 0;
    state->selector = selector; state->index_candidates = 1;
    for (i = 0; i < candidates.count; ++i) {
        FlatValue value;
        const void *bytes = NULL;
        size_t len = 0;
        int found = 0, cb;
        if (flat_dblm_get(ctx->dblm, tx_id, dblm_task_id(ctx),
                dblm_query_candidate_key(&candidates, &candidates.items[i]),
                candidates.items[i].key_len, &value, ctx->pool, &found,
                ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) { rc = -1; goto union_done; }
        if (!found || dblm_value_view(ctx, &value, &bytes, &len) != 0) continue;
        state->records_fetched++;
        cb = dblm_query_scan_item(dblm_query_candidate_key(&candidates, &candidates.items[i]),
                                  candidates.items[i].key_len, bytes, len, state);
        if (cb < 0) { rc = -1; goto union_done; }
        if (cb > 0) break;
    }
    rc = 1;
union_done:
    if (owned_tx) {
        if (rc < 0 || fallback) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        else if (flat_dblm_commit(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code) != 0) rc = -1;
    }
    free(tmp); free(keys[0]); free(keys[1]); dblm_query_candidates_free(&candidates);
    if (fallback) { ctx->panic_detail[0] = '\0'; return 0; }
    if (rc < 0 && !ctx->panic_detail[0]) snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "dblm.index.union.failed");
    return rc;
}

static int dblm_query_try_index(FlatNativeCtx *ctx, uint32_t id, const void *plan,
                                DblmQueryState *state, const DblmQuerySelector *selector) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    char paths[8][FLAT_DBLM_INDEX_PATH_MAX + 1];
    char names[8][49];
    unsigned char *keys[8] = {0};
    size_t key_lens[8] = {0}, selected = 0, def_count = 0, hint_count, h, i;
    size_t previous_before = 0, previous_survivors = 0;
    uint64_t estimates[8] = {0};
    int code = 0, owned_tx = 0, effective_id = id, rc = 0, fallback = 0;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    size_t telemetry_initial = 0, telemetry_passes = 0;
    size_t telemetry_inline = 0, telemetry_sparse = 0, telemetry_bitmap = 0;
    size_t telemetry_final = 0;
#endif
    uint32_t tx_id = 0;
    char tx_err[128] = {0};
    uint64_t ignored = 0;
    size_t query_max_candidates = 0, query_max_bytes = 0;
    DblmQueryCandidateSet candidates;
    memset(&candidates, 0, sizeof(candidates));
    if (flat_dblm_query_limits(ctx->dblm, id, &query_max_candidates, &query_max_bytes) != 0) return 0;
    candidates.max_candidates = query_max_candidates;
    candidates.max_bytes = query_max_bytes;
    {
        int linear_rc = dblm_query_try_linear_plan(ctx, id, plan, state, selector, NULL);
        if (linear_rc != 0) return linear_rc;
    }
    hint_count = flat_json_query_index_hint_count(plan);
    if (flat_json_query_index_union_branch_count(plan)) {
        int union_rc = dblm_query_try_union(ctx, id, plan, state, selector);
        if (union_rc != 0) return union_rc;
    }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    if (!hint_count && dblm_query_explain_enabled())
        fprintf(stderr, "DBLM-EXPLAIN plan=primary_scan reason=no_safe_equality_hints\n");
#endif
    if (!hint_count) return 0;
    ctx->panic_detail[0] = '\0';
    /* Establish one read snapshot before reading the catalog. For an explicit
     * transaction handle, begin() fails and the caller's snapshot is reused. */
    if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id,
                        tx_err, sizeof(tx_err), &code) == 0) {
        effective_id = tx_id; owned_tx = 1;
    }
    if (flat_dblm_index_list(ctx->dblm, effective_id, dblm_task_id(ctx), defs,
                             FLAT_DBLM_MAX_INDEXES, &def_count,
                             ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
        if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        ctx->panic_detail[0] = '\0'; return 0;
    }
    for (h = 0; h < hint_count && selected < 8; ++h) {
        char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
        unsigned char *encoded = NULL; size_t encoded_len = 0; int type = 0;
        size_t def_index;
        if (!dblm_query_encode_hint(plan, h, path, &type, &encoded, &encoded_len)) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            if (dblm_query_explain_enabled())
                fprintf(stderr, "DBLM-EXPLAIN hint=%lu status=unsupported_value\n", (unsigned long)h);
#endif
            continue;
        }
        for (def_index = 0; def_index < def_count; ++def_index)
            if (strcmp(defs[def_index].path, path) == 0) break;
        if (def_index == def_count) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            if (dblm_query_explain_enabled())
                fprintf(stderr, "DBLM-EXPLAIN hint=%lu path=%s type=%s status=no_matching_index\n",
                        (unsigned long)h, path, dblm_query_hint_type_name(type));
#endif
            free(encoded); continue;
        }
        if (!defs[def_index].ready) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            if (dblm_query_explain_enabled())
                fprintf(stderr, "DBLM-EXPLAIN hint=%lu path=%s index=%s status=index_not_ready\n",
                        (unsigned long)h, path, defs[def_index].name);
#endif
            free(encoded); continue;
        }
        /* Avoid intersecting the same physical index twice. */
        for (i = 0; i < selected; ++i) if (strcmp(paths[i], path) == 0) break;
        if (i != selected) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            if (dblm_query_explain_enabled())
                fprintf(stderr, "DBLM-EXPLAIN hint=%lu path=%s status=duplicate_path\n", (unsigned long)h, path);
#endif
            free(encoded); continue;
        }
        snprintf(paths[selected], sizeof(paths[selected]), "%s", path);
        snprintf(names[selected], sizeof(names[selected]), "%s", defs[def_index].name);
        keys[selected] = encoded; key_lens[selected] = encoded_len;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        if (dblm_query_explain_enabled())
            fprintf(stderr, "DBLM-EXPLAIN hint=%lu path=%s index=%s type=%s status=selected\n",
                    (unsigned long)h, path, defs[def_index].name, dblm_query_hint_type_name(type));
#endif
        selected++;
    }
    if (!selected) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        if (dblm_query_explain_enabled())
            fprintf(stderr, "DBLM-EXPLAIN plan=primary_scan reason=no_ready_matching_index\n");
#endif
        if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        return 0;
    }

    if (selected > 1) {
        /* Count duplicates for each equality key using LMDB's cursor count.
         * This is metadata-only: it does not fetch primary records or allocate
         * candidate arrays. All estimates share the planner's read snapshot. */
        for (h = 0; h < selected; ++h) {
            if (flat_dblm_index_estimate(ctx->dblm, effective_id, dblm_task_id(ctx),
                                         names[h], strlen(names[h]), paths[h], strlen(paths[h]),
                                         keys[h], key_lens[h], &estimates[h],
                                         ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
                if (dblm_query_explain_enabled())
                    fprintf(stderr, "DBLM-EXPLAIN plan=primary_scan reason=estimate_unavailable index=%s\n", names[h]);
#endif
                if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
                for (i = 0; i < selected; ++i) free(keys[i]);
                ctx->panic_detail[0] = '\0';
                return 0; /* Stale or unavailable estimate: use the primary scan. */
            }
        }
        /* Small fixed-size insertion sort: start the intersection with the
         * narrowest posting list and progressively shrink that candidate set. */
        for (h = 1; h < selected; ++h) {
            size_t j = h;
            while (j > 0 && estimates[j] < estimates[j - 1]) {
                uint64_t estimate_tmp = estimates[j]; estimates[j] = estimates[j - 1]; estimates[j - 1] = estimate_tmp;
                size_t len_tmp = key_lens[j]; key_lens[j] = key_lens[j - 1]; key_lens[j - 1] = len_tmp;
                unsigned char *key_tmp = keys[j]; keys[j] = keys[j - 1]; keys[j - 1] = key_tmp;
                char name_tmp[49], path_tmp[FLAT_DBLM_INDEX_PATH_MAX + 1];
                memcpy(name_tmp, names[j], strlen(names[j]) + 1);
                memcpy(names[j], names[j - 1], strlen(names[j - 1]) + 1);
                memcpy(names[j - 1], name_tmp, strlen(name_tmp) + 1);
                memcpy(path_tmp, paths[j], strlen(paths[j]) + 1);
                memcpy(paths[j], paths[j - 1], strlen(paths[j - 1]) + 1);
                memcpy(paths[j - 1], path_tmp, strlen(path_tmp) + 1);
                --j;
            }
        }
    }

#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    if (dblm_query_explain_enabled()) {
        fprintf(stderr, "DBLM-EXPLAIN plan=%s selected_indexes=%lu\n",
                selected == 1 ? "single_index" : "multi_index_intersection", (unsigned long)selected);
        for (h = 0; h < selected; ++h) {
            if (selected == 1)
                fprintf(stderr, "DBLM-EXPLAIN order=%lu index=%s path=%s estimate=not_run\n",
                        (unsigned long)h, names[h], paths[h]);
            else
                fprintf(stderr, "DBLM-EXPLAIN order=%lu index=%s path=%s estimate=%llu\n",
                        (unsigned long)h, names[h], paths[h], (unsigned long long)estimates[h]);
        }
    }
#endif
    state->selector = selector; state->index_candidates = 1;
    /* An equality posting with cardinality zero makes the complete AND
     * predicate impossible. Avoid even opening its cursor or allocating the
     * first candidate set. */
    if (selected > 1 && estimates[0] == 0) {
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        if (dblm_query_explain_enabled()) fprintf(stderr, "DBLM-EXPLAIN decision=empty_result reason=zero_cardinality\n");
#endif
        rc = 1; goto done;
    }
    if (selected == 1) {
        /* Keep the single-index fast path streaming: it can stop as soon as
         * find has filled its page without materializing every candidate. */
        if (flat_dblm_index_lookup(ctx->dblm, effective_id, dblm_task_id(ctx),
                                   names[0], strlen(names[0]), paths[0], strlen(paths[0]),
                                   keys[0], key_lens[0], UINT64_MAX, 0,
                                   dblm_query_scan_item, state, &ignored,
                                   ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            rc = -1; goto done;
        }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        if (dblm_query_explain_enabled()) fprintf(stderr, "DBLM-EXPLAIN decision=single_index_streaming\n");
#endif
        rc = 1; goto done;
    }
    if (!state->count_only && state->limit == 0) {
        /* Validate the first READY index, but avoid building an intersection
         * when the requested result page is empty. */
        if (flat_dblm_index_lookup(ctx->dblm, effective_id, dblm_task_id(ctx),
                                   names[0], strlen(names[0]), paths[0], strlen(paths[0]),
                                   keys[0], key_lens[0], 0, 0,
                                   dblm_query_candidate_callback, &candidates, &ignored,
                                   ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            rc = -1; goto done;
        }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        if (dblm_query_explain_enabled()) fprintf(stderr, "DBLM-EXPLAIN decision=empty_page reason=limit_zero\n");
#endif
        rc = 1; goto done;
    }
    candidates.collect = 1;
    if (flat_dblm_index_lookup(ctx->dblm, effective_id, dblm_task_id(ctx),
                               names[0], strlen(names[0]), paths[0], strlen(paths[0]),
                               keys[0], key_lens[0], UINT64_MAX, 0,
                               dblm_query_candidate_callback, &candidates, &ignored,
                               ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
        if (candidates.failed) { fallback = 1; rc = 0; }
        else rc = -1;
        goto done;
    }
    /* MDB_DUPSORT already yields primary keys in bytewise order. Keep that
     * order directly: the packed arena avoids one heap allocation per key,
     * and no separate qsort/copy pass is needed. */
    candidates.collect = 0;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    telemetry_initial = candidates.count;
    dblm_query_candidates_account(&candidates);
#endif
    for (h = 1; h < selected && candidates.count; ++h) {
        size_t pass_before = candidates.count;
        size_t bitmap_len = (candidates.count + 7u) / 8u;
        size_t expected = estimates[h] < candidates.count ? (size_t)estimates[h] : candidates.count;
        size_t sparse_capacity_bound, sparse_cost, bitmap_cost;
        free(candidates.matched_bits); candidates.matched_bits = NULL;
        free(candidates.matched_indices); candidates.matched_indices = NULL;
        candidates.matched_count = candidates.matched_capacity = 0;
        candidates.small_matched_bits = 0;
        candidates.marked = 0;
        candidates.merge_pos = 0;
        /* Once one pass has measured the actual survivor ratio, use that
         * observed selectivity to predict the next overlap. The index posting
         * cardinality remains an upper bound; this avoids assuming independent
         * distributions or allocating a sparse result for an unobserved first
         * intersection. */
        if (previous_before && previous_survivors < previous_before) {
            long double predicted = ((long double)candidates.count *
                                     (long double)previous_survivors) /
                                    (long double)previous_before;
            size_t overlap = predicted >= (long double)candidates.count
                           ? candidates.count : (size_t)predicted;
            if (predicted > 0.0L && overlap == 0) overlap = 1;
            if (overlap < expected) expected = overlap;
        }
        /* Membership storage is independent of primary-key length: both
         * strategies reference the same packed key arena. Compare only the
         * temporary membership allocations. The sparse vector grows from an
         * initial capacity of eight and doubles, so use a conservative upper
         * bound (next growth can reserve almost twice the expected survivors).
         * This avoids selecting sparse mode for tiny candidate sets where its
         * minimum allocation is larger than the bitmap. */
        sparse_capacity_bound = expected <= 8u ? 8u : expected;
        if (expected > 8u) {
            if (expected > SIZE_MAX / 2u) { fallback = 1; rc = 0; goto done; }
            sparse_capacity_bound = expected * 2u;
        }
        if (sparse_capacity_bound > candidates.count) sparse_capacity_bound = candidates.count;
        if (sparse_capacity_bound > SIZE_MAX / sizeof(uint32_t) ||
            expected > (SIZE_MAX - sparse_capacity_bound * sizeof(uint32_t)) / sizeof(DblmQueryCandidate) ||
            candidates.count > (SIZE_MAX - bitmap_len) / sizeof(DblmQueryCandidate)) {
            fallback = 1; rc = 0; goto done;
        }
        /* Sparse mode avoids visiting/copying every candidate descriptor during
         * compaction, but pays for its position vector and survivor copies.
         * Dense mode pays for the bitmap and a full descriptor pass. The key
         * arena is shared by both modes, so key length is deliberately absent
         * from this per-pass comparison. Keep the first pass dense because no
         * overlap observation exists yet. */
        sparse_cost = sparse_capacity_bound * sizeof(uint32_t) +
                      expected * sizeof(DblmQueryCandidate);
        bitmap_cost = bitmap_len + candidates.count * sizeof(DblmQueryCandidate);
        if (candidates.count <= 64) {
            /* Tiny sets use an inline word: no heap allocation for a bitmap. */
            candidates.match_mode = 2;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            telemetry_inline++;
#endif
        } else if (previous_before && sparse_cost < bitmap_cost) {
            candidates.match_mode = 1;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            telemetry_sparse++;
#endif
        } else {
            candidates.match_mode = 3;
            if (dblm_query_candidate_bytes(&candidates) > query_max_bytes ||
                bitmap_len > query_max_bytes - dblm_query_candidate_bytes(&candidates)) {
                fallback = 1; rc = 0; goto done;
            }
            candidates.matched_bits = (unsigned char *)calloc(bitmap_len ? bitmap_len : 1, 1);
            if (!candidates.matched_bits) { fallback = 1; rc = 0; goto done; }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
            telemetry_bitmap++;
            dblm_query_candidates_account(&candidates);
#endif
        }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        telemetry_passes++;
        if (dblm_query_explain_enabled())
            fprintf(stderr, "DBLM-EXPLAIN pass=%lu index=%s candidates=%lu posting_estimate=%llu expected=%lu strategy=%s\n",
                    (unsigned long)h, names[h], (unsigned long)pass_before,
                    (unsigned long long)estimates[h], (unsigned long)expected,
                    candidates.match_mode == 1 ? "sparse" : candidates.match_mode == 2 ? "inline_bitmap" : "heap_bitmap");
#endif
        ignored = 0;
        if (flat_dblm_index_lookup(ctx->dblm, effective_id, dblm_task_id(ctx),
                                   names[h], strlen(names[h]), paths[h], strlen(paths[h]),
                                   keys[h], key_lens[h], UINT64_MAX, 0,
                                   dblm_query_candidate_callback, &candidates, &ignored,
                                   ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            rc = -1; goto done;
        }
        if (candidates.match_mode == 1) {
            for (i = 0; i < candidates.matched_count; ++i) {
                size_t source = candidates.matched_indices[i];
                if (i != source) candidates.items[i] = candidates.items[source];
            }
            candidates.count = candidates.matched_count;
            free(candidates.matched_indices); candidates.matched_indices = NULL;
            candidates.matched_count = candidates.matched_capacity = 0;
        } else {
            size_t w = 0;
            for (i = 0; i < candidates.count; ++i) {
                int matched;
                if (candidates.match_mode == 2)
                    matched = (candidates.small_matched_bits & ((uint64_t)1u << i)) != 0;
                else
                    matched = (candidates.matched_bits[i >> 3] & (unsigned char)(1u << (i & 7))) != 0;
                if (matched) {
                    if (w != i) candidates.items[w] = candidates.items[i];
                    w++;
                }
            }
            candidates.count = w;
        }
        free(candidates.matched_bits); candidates.matched_bits = NULL;
        candidates.match_mode = 0;
        previous_before = pass_before;
        previous_survivors = candidates.count;
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
        telemetry_final = candidates.count;
        dblm_query_candidates_account(&candidates);
#endif
    }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    if (!telemetry_passes) telemetry_final = candidates.count;
#endif
    for (i = 0; i < candidates.count; ++i) {
        FlatValue candidate_value;
        const void *value_bytes = NULL;
        size_t value_len = 0;
        int found = 0;
        int cb;
        /* Keep only primary keys during intersection. Fetch the JSON payload
         * after the candidate set has been reduced, within the same snapshot. */
        if (flat_dblm_get(ctx->dblm, effective_id, dblm_task_id(ctx),
                          dblm_query_candidate_key(&candidates, &candidates.items[i]), candidates.items[i].key_len,
                          &candidate_value, ctx->pool, &found,
                          ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            rc = -1; goto done;
        }
        if (!found || dblm_value_view(ctx, &candidate_value, &value_bytes, &value_len) != 0)
            continue;
        cb = dblm_query_scan_item(dblm_query_candidate_key(&candidates, &candidates.items[i]),
                                  candidates.items[i].key_len, value_bytes, value_len, state);
        if (cb < 0) { rc = -1; goto done; }
        if (cb > 0) break;
    }
    rc = 1;
done:
    if (owned_tx) {
        if (rc < 0 || fallback) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        else if (flat_dblm_commit(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code) != 0) rc = -1;
    }
#ifdef FLAT_DBLM_INTERSECTION_TELEMETRY
    if (fallback && dblm_query_explain_enabled())
        fprintf(stderr, "DBLM-EXPLAIN decision=primary_scan_fallback reason=intersection_resource_limit_or_allocation\n");
    {
        const char *trace = getenv("FLAT_DBLM_TRACE");
        if (selected > 1 && trace && strcmp(trace, "1") == 0) {
            fprintf(stderr, "DBLM-INTERSECTION indexes=%lu initial=%lu final=%lu passes=%lu inline=%lu sparse=%lu bitmap=%lu peak_temp_bytes=%lu fallback=%d\n",
                    (unsigned long)selected, (unsigned long)telemetry_initial,
                    (unsigned long)(telemetry_final ? telemetry_final : candidates.count),
                    (unsigned long)telemetry_passes, (unsigned long)telemetry_inline,
                    (unsigned long)telemetry_sparse, (unsigned long)telemetry_bitmap,
                    (unsigned long)candidates.telemetry_peak_bytes, fallback);
        }
    }
#endif
    for (h = 0; h < selected; ++h) free(keys[h]);
    dblm_query_candidates_free(&candidates);
    if (fallback) { ctx->panic_detail[0] = '\0'; return 0; }
    if (rc < 0 && ctx->panic_detail[0] == '\0') snprintf(ctx->panic_detail, sizeof(ctx->panic_detail), "dblm.index.intersection.failed");
    return rc;
}

static int dblm_query_run(FlatNativeCtx *ctx, int count_only) {
    char buf[8192], *args[5], selector_text[4096], query_text[4096];
    int argc, code = 0, rc;
    uint32_t id, list_id;
    uint64_t limit = 0, offset = 0;
    FlatValue selector_value;
    const void *selector_bytes;
    size_t selector_len;
    DblmKeyFilter key_filter;
    DblmQueryState state;
    void *plan = NULL;
    char key_err[160] = {0};
    memset(&key_filter, 0, sizeof(key_filter));
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 5, &argc) != 0 ||
        argc != (count_only ? 3 : 5) || dblm_parse_id(ctx, args[0], &id) != 0 ||
        flat_native_parse_expr(ctx, args[1], &selector_value) != 0 ||
        dblm_value_view(ctx, &selector_value, &selector_bytes, &selector_len) != 0 ||
        !selector_len || selector_len >= sizeof(selector_text) ||
        memchr(selector_bytes, 0, selector_len) != NULL)
        return dblm_fail(ctx, count_only ? "dblm.count.args" : "dblm.find.args");
    memcpy(selector_text, selector_bytes, selector_len);
    selector_text[selector_len] = '\0';
    if (dblm_parse_key_filter(selector_text, &key_filter, key_err, sizeof(key_err)) != 0)
        return dblm_fail(ctx, key_err[0] ? key_err : "dblm.selector.invalid");
    if (dblm_parse_text_arg(ctx, args[2], query_text, sizeof(query_text)) != 0) {
        dblm_key_filter_destroy(&key_filter);
        return dblm_fail(ctx, "dblm.query.invalid");
    }
    /* JSON_QUERY '*' is the identity filter. In this case values are never
     * parsed, so key-only queries also work with binary/non-JSON payloads. */
    if (strcmp(query_text, "*") != 0) {
        plan = flat_json_query_compile(query_text);
        if (!plan) {
            dblm_key_filter_destroy(&key_filter);
            return dblm_fail(ctx, "dblm.query.invalid");
        }
    }
    if (!count_only &&
        (dblm_parse_nonnegative(ctx, args[3], FLAT_LIST_MAX_ELEMS, &limit) != 0 ||
         dblm_parse_nonnegative(ctx, args[4], UINT32_MAX, &offset) != 0)) {
        flat_json_query_free(plan);
        dblm_key_filter_destroy(&key_filter);
        return dblm_fail(ctx, "dblm.find.pagination");
    }
    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    state.plan = plan;
    state.count_only = count_only;
    if (flat_dblm_json_format(ctx->dblm, id, &state.json_format) != 0) {
        flat_json_query_free(plan);
        dblm_key_filter_destroy(&key_filter);
        return dblm_fail(ctx, "dblm.find.json_format");
    }
    state.limit = limit;
    state.offset = offset;
    state.selector = &key_filter.selector;
    state.key_query = key_filter.has_query ? &key_filter.query : NULL;
    ctx->panic_detail[0] = '\0';
    /* Key Tags postings become eligible only after READY. The planner emits a
     * candidate superset and the normal evaluator rechecks the full predicate
     * (and JSON query) against the primary record in the same read snapshot. */
    if (state.key_query) {
        int optimized = dblm_query_try_mixed_plan(ctx, id, &state,
                                                  &key_filter.selector);
        if (optimized < 0) rc = -1;
        else if (optimized > 0) rc = 0;
        else rc = flat_dblm_scan(ctx->dblm, id, dblm_task_id(ctx),
                                 key_filter.selector.kind, key_filter.selector.start,
                                 key_filter.selector.start_len, key_filter.selector.end,
                                 key_filter.selector.end_len, dblm_query_scan_item,
                                 &state, ctx->panic_detail, sizeof(ctx->panic_detail), &code);
    } else if (!plan) {
        rc = flat_dblm_scan(ctx->dblm, id, dblm_task_id(ctx),
                            key_filter.selector.kind, key_filter.selector.start,
                            key_filter.selector.start_len, key_filter.selector.end,
                            key_filter.selector.end_len, dblm_query_scan_item,
                            &state, ctx->panic_detail, sizeof(ctx->panic_detail), &code);
    } else {
        int optimized = dblm_query_try_index(ctx, id, plan, &state, &key_filter.selector);
        if (optimized < 0) rc = -1;
        else if (optimized > 0) rc = 0;
        else rc = flat_dblm_scan(ctx->dblm, id, dblm_task_id(ctx),
                                 key_filter.selector.kind, key_filter.selector.start,
                                 key_filter.selector.start_len, key_filter.selector.end,
                                 key_filter.selector.end_len, dblm_query_scan_item,
                                 &state, ctx->panic_detail, sizeof(ctx->panic_detail), &code);
    }
    if (rc != 0) {
        int i;
        flat_json_query_free(plan);
        dblm_key_filter_destroy(&key_filter);
        for (i = 0; i < state.item_count; ++i)
            flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
        free(state.items);
        return dblm_lmdb_fail(ctx, count_only ? "dblm.count.failed" : "dblm.find.failed", code);
    }
    flat_json_query_free(plan);
    dblm_key_filter_destroy(&key_filter);
    if (count_only) {
        uint64_t total = state.matched;
        free(state.items);
        *ctx->io_status = FLAT_IO_OK;
        return flat_value_set_number(ctx->out, (double)total);
    }
    if (flat_list_build(ctx->coll, ctx->pool, state.items,
                        state.item_count, &list_id) != 0) {
        int i;
        for (i = 0; i < state.item_count; ++i)
            flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
        free(state.items);
        return dblm_fail(ctx, "dblm.find.memory");
    }
    {
        int i;
        for (i = 0; i < state.item_count; ++i)
            flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
    }
    free(state.items);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, list_id);
}

int flat_native_dblm_count(FlatNativeCtx *ctx) {
    char buf[8192], *args[3];
    int argc;
    uint32_t id;
    uint64_t count = 0;
    int code = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 3, &argc) != 0)
        return dblm_fail(ctx, "dblm.count.args");
    if (argc == 3) return dblm_query_run(ctx, 1);
    if (argc != 1 || dblm_parse_id(ctx, args[0], &id) != 0)
        return dblm_fail(ctx, "dblm.count.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_count(ctx->dblm, id, dblm_task_id(ctx), &count,
                        ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.count.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)count);
}

int flat_native_dblm_find(FlatNativeCtx *ctx) {
    return dblm_query_run(ctx, 0);
}


static int dblm_explain_set_text(FlatNativeCtx *ctx, FlatValue *value, const char *text) {
    size_t n = strlen(text);
    uint32_t ref;
    if (n <= FLAT_INLINE_STR_MAX) return flat_value_set_str_inline(value, text, n);
    if (flat_pool_alloc_copy(ctx->pool, text, n, &ref) != 0) return -1;
    return flat_value_set_str_ref(value, ref);
}

int flat_native_dblm_explain(FlatNativeCtx *ctx) {
    char buf[8192], *args[3], selector_text[512], query_text[4096];
    const void *selector_bytes;
    size_t selector_len, hint_count, h, i, selected = 0, def_count = 0;
    FlatValue selector_value, object_value, indexes_value, operations_value;
    FlatValue index_items[8], operation_items[256];
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    char paths[8][FLAT_DBLM_INDEX_PATH_MAX + 1], names[8][49];
    unsigned char *keys[8] = {0};
    size_t key_lens[8] = {0};
    uint64_t estimates[8] = {0};
    DblmQuerySelector selector;
    void *plan = NULL;
    uint32_t id, tx_id = 0, indexes_list = 0, operations_list = 0, object_id = 0;
    int argc, code = 0, owned_tx = 0, failed = 0;
    DblmLinearPlan linear_plan;
    int linear_root = -1, linear_ready = 0;
    double linear_estimate = -1.0;
    uint32_t effective_id;
    char tx_err[128] = {0}, reason[64] = "no_safe_equality_hints";
    const char *plan_name = "primary_scan";
    char object_keys[5][FLAT_OBJ_KEY_MAX + 1] = {
        {"plan"}, {"reason"}, {"indexes"}, {"operations"}, {"estimatedCount"}
    };
    memset(&linear_plan, 0, sizeof(linear_plan));
    memset(&indexes_value, 0, sizeof(indexes_value));
    memset(&operations_value, 0, sizeof(operations_value));
    linear_plan.root_slot = -1;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 3, &argc) != 0 || argc != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        flat_native_parse_expr(ctx, args[1], &selector_value) != 0 ||
        dblm_value_view(ctx, &selector_value, &selector_bytes, &selector_len) != 0 ||
        !selector_len || selector_len >= sizeof(selector_text) || memchr(selector_bytes, 0, selector_len) != NULL ||
        dblm_parse_text_arg(ctx, args[2], query_text, sizeof(query_text)) != 0)
        return dblm_fail(ctx, "dblm.explain.args");
    memcpy(selector_text, selector_bytes, selector_len); selector_text[selector_len] = '\0';
    if (dblm_parse_selector(selector_text, &selector) != 0) return dblm_fail(ctx, "dblm.selector.invalid");
    plan = flat_json_query_compile(query_text);
    if (!plan) return dblm_fail(ctx, "dblm.query.invalid");
    hint_count = flat_json_query_index_hint_count(plan);
    if (hint_count) {
        ctx->panic_detail[0] = '\0';
        if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id, tx_err, sizeof(tx_err), &code) == 0) {
            effective_id = tx_id; owned_tx = 1;
        } else effective_id = id;
        if (flat_dblm_index_list(ctx->dblm, effective_id, dblm_task_id(ctx), defs,
                                 FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
            flat_json_query_free(plan);
            return dblm_lmdb_fail(ctx, "dblm.explain.failed", code);
        }
        snprintf(reason, sizeof(reason), "no_ready_matching_index");
        for (h = 0; h < hint_count && selected < 8; ++h) {
            char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
            unsigned char *encoded = NULL; size_t encoded_len = 0; int type = 0;
            size_t di;
            if (!dblm_query_encode_hint(plan, h, path, &type, &encoded, &encoded_len)) continue;
            for (di = 0; di < def_count; ++di) if (strcmp(defs[di].path, path) == 0) break;
            if (di == def_count || !defs[di].ready) { free(encoded); continue; }
            for (i = 0; i < selected; ++i) if (strcmp(paths[i], path) == 0) break;
            if (i != selected) { free(encoded); continue; }
            snprintf(paths[selected], sizeof(paths[selected]), "%s", path);
            snprintf(names[selected], sizeof(names[selected]), "%s", defs[di].name);
            keys[selected] = encoded; key_lens[selected] = encoded_len; selected++;
        }
        if (selected) {
            snprintf(reason, sizeof(reason), "ready_equality_indexes");
            if (selected > 1) {
                for (h = 0; h < selected; ++h) {
                    if (flat_dblm_index_estimate(ctx->dblm, effective_id, dblm_task_id(ctx),
                            names[h], strlen(names[h]), paths[h], strlen(paths[h]), keys[h], key_lens[h],
                            &estimates[h], ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
                        snprintf(reason, sizeof(reason), "estimate_unavailable");
                        ctx->panic_detail[0] = '\0';
                        selected = 0; break;
                    }
                }
                for (h = 1; h < selected; ++h) {
                    size_t j = h;
                    while (j && estimates[j] < estimates[j-1]) {
                        uint64_t et = estimates[j]; estimates[j] = estimates[j-1]; estimates[j-1] = et;
                        unsigned char *kt = keys[j]; keys[j] = keys[j-1]; keys[j-1] = kt;
                        size_t lt = key_lens[j]; key_lens[j] = key_lens[j-1]; key_lens[j-1] = lt;
                        char nt[49], pt[FLAT_DBLM_INDEX_PATH_MAX+1];
                        strcpy(nt,names[j]); strcpy(names[j],names[j-1]); strcpy(names[j-1],nt);
                        strcpy(pt,paths[j]); strcpy(paths[j],paths[j-1]); strcpy(paths[j-1],pt); j--;
                    }
                }
            }
            if (selected == 1) { plan_name = "single_index"; snprintf(reason,sizeof(reason),"one_ready_equality_index"); }
            else if (selected > 1) plan_name = "multi_index_intersection";
        }
        if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
    }
    if (hint_count == 0) {
        size_t union_branches = flat_json_query_index_union_branch_count(plan);
        plan_name = "primary_scan"; snprintf(reason,sizeof(reason),"no_safe_equality_hints");
        if (union_branches == 2) {
            ctx->panic_detail[0] = '\0';
            if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id,
                                tx_err, sizeof(tx_err), &code) == 0) { effective_id = tx_id; owned_tx = 1; }
            else effective_id = id;
            if (flat_dblm_index_list(ctx->dblm, effective_id, dblm_task_id(ctx), defs,
                    FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
                    sizeof(ctx->panic_detail), &code) != 0) {
                if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
                flat_json_query_free(plan);
                return dblm_lmdb_fail(ctx, "dblm.explain.failed", code);
            }
            for (h = 0; h < union_branches; ++h) {
                size_t di, ordinal, hint_count = flat_json_query_index_union_hint_count(plan, h);
                int found = 0;
                for (ordinal = 0; ordinal < hint_count; ++ordinal) {
                    unsigned char *encoded = NULL; size_t encoded_len = 0;
                    char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
                    if (!dblm_query_encode_union_hint(plan, h, ordinal, path, &encoded, &encoded_len)) continue;
                    for (di = 0; di < def_count; ++di)
                        if (defs[di].ready && strcmp(defs[di].path, path) == 0) break;
                    if (di == def_count) { free(encoded); continue; }
                    snprintf(paths[h], sizeof(paths[h]), "%s", path);
                    snprintf(names[h], sizeof(names[h]), "%s", defs[di].name);
                    keys[h] = encoded; key_lens[h] = encoded_len; found = 1; break;
                }
                if (!found) break;
                selected++;
            }
            if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
            if (selected == union_branches) {
                plan_name = "multi_index_union";
                snprintf(reason, sizeof(reason), "ready_equality_indexes_for_all_or_branches");
            } else {
                for (h = 0; h < selected; ++h) { free(keys[h]); keys[h] = NULL; }
                selected = 0;
            }
        }
    }
    if (selected) {
        char item_keys[4][FLAT_OBJ_KEY_MAX+1] = {{"name"},{"path"},{"estimate"},{"order"}};
        for (i = 0; i < selected; ++i) {
            FlatValue vals[4], item;
            if (dblm_explain_set_text(ctx,&vals[0],names[i]) != 0 || dblm_explain_set_text(ctx,&vals[1],paths[i]) != 0 ||
                flat_value_set_number(&vals[2], (selected == 1 || strcmp(plan_name, "multi_index_union") == 0) ? -1.0 : (double)estimates[i]) != 0 ||
                flat_value_set_number(&vals[3], (double)i) != 0 ||
                flat_obj_build(ctx->coll,ctx->pool,(const char (*)[FLAT_OBJ_KEY_MAX+1])item_keys,vals,4,&object_id) != 0 ||
                flat_value_set_object(&item,object_id) != 0) { failed=1; break; }
            flat_value_retain(ctx->coll,ctx->pool,&item); index_items[i]=item;
        }
        if (!failed && flat_list_build(ctx->coll,ctx->pool,index_items,(int)selected,&indexes_list) != 0) failed=1;
        for (i = 0; i < selected && !failed; ++i) flat_value_release(ctx->coll,ctx->pool,&index_items[i]);
    } else if (flat_list_build(ctx->coll,ctx->pool,index_items,0,&indexes_list) != 0) failed=1;
    if (!failed) {
        if (flat_value_set_list(&indexes_value, indexes_list) != 0) failed = 1;
        else flat_value_retain(ctx->coll, ctx->pool, &indexes_value);
    }
    /* Build the same linear plan used by find/count. Explain exposes the
     * actual instruction stream and its cardinality estimates. */
    {
        FlatDblmIndexDef linear_defs[FLAT_DBLM_MAX_INDEXES];
        size_t linear_def_count = 0;
        uint64_t total_records = 0;
        uint32_t linear_tx = 0;
        int linear_owned = 0, linear_has_composite = 0, linear_stats_ok = 1;
        char linear_err[128] = {0};
        ctx->panic_detail[0] = '\0';
        if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &linear_tx,
                linear_err, sizeof(linear_err), &code) == 0) linear_owned = 1;
        else linear_tx = id;
        if (flat_dblm_index_list(ctx->dblm, linear_tx, dblm_task_id(ctx),
                linear_defs, FLAT_DBLM_MAX_INDEXES, &linear_def_count,
                ctx->panic_detail, sizeof(ctx->panic_detail), &code) == 0 &&
            dblm_linear_plan_node(ctx, linear_tx, plan, linear_defs, linear_def_count,
                0, &linear_plan, flat_json_query_root_node(plan), 0,
                &linear_root)) {
            size_t op_index;
            for (op_index = 0; op_index < linear_plan.count; ++op_index)
                if (linear_plan.ops[op_index].kind == DBLM_LINEAR_UNION ||
                    linear_plan.ops[op_index].kind == DBLM_LINEAR_INTERSECTION)
                    linear_has_composite = 1;
            if (linear_has_composite && flat_dblm_count(ctx->dblm, linear_tx,
                    dblm_task_id(ctx), &total_records, ctx->panic_detail,
                    sizeof(ctx->panic_detail), &code) != 0) {
                linear_stats_ok = 0;
            }
            for (op_index = 0; linear_stats_ok && op_index < linear_plan.count; ++op_index) {
                if (linear_plan.ops[op_index].kind == DBLM_LINEAR_UNION ||
                    linear_plan.ops[op_index].kind == DBLM_LINEAR_INTERSECTION) {
                    linear_plan.ops[op_index].estimated_count = dblm_linear_estimate_binary(
                        linear_plan.ops[op_index].kind,
                        linear_plan.ops[linear_plan.ops[op_index].left_slot].estimated_count,
                        linear_plan.ops[linear_plan.ops[op_index].right_slot].estimated_count,
                        total_records);
                    if (linear_plan.ops[op_index].kind == DBLM_LINEAR_INTERSECTION &&
                        linear_plan.ops[linear_plan.ops[op_index].left_slot].estimated_count >
                        linear_plan.ops[linear_plan.ops[op_index].right_slot].estimated_count) {
                        int swap = linear_plan.ops[op_index].left_slot;
                        linear_plan.ops[op_index].left_slot = linear_plan.ops[op_index].right_slot;
                        linear_plan.ops[op_index].right_slot = swap;
                    }
                }
            }
            linear_ready = linear_stats_ok && linear_plan.count != 0;
            linear_plan.root_slot = linear_root;
            if (linear_ready) linear_estimate = (double)linear_plan.ops[linear_root].estimated_count;
            if (linear_ready && (strcmp(plan_name, "primary_scan") == 0 ||
                (strcmp(plan_name, "single_index") == 0 && linear_plan.count > 1))) {
                plan_name = "linear_index_plan";
                snprintf(reason, sizeof(reason), "cost_based_linear_plan");
            }
        }
        if (linear_owned) (void)flat_dblm_abort(ctx->dblm, linear_tx,
                dblm_task_id(ctx), linear_err, sizeof(linear_err), &code);
        ctx->panic_detail[0] = '\0';
    }
    if (linear_ready && linear_plan.count) {
        char op_keys[7][FLAT_OBJ_KEY_MAX + 1] = {
            {"op"}, {"slot"}, {"left"}, {"right"}, {"index"}, {"path"}, {"estimate"}
        };
        for (i = 0; i < linear_plan.count; ++i) {
            DblmLinearOp *op = &linear_plan.ops[i];
            FlatValue vals[7], item;
            const char *op_name = op->kind == DBLM_LINEAR_INDEX_SCAN ? "index_scan" :
                                  op->kind == DBLM_LINEAR_UNION ? "union" : "intersection";
            if (dblm_explain_set_text(ctx, &vals[0], op_name) != 0 ||
                flat_value_set_number(&vals[1], (double)i) != 0 ||
                flat_value_set_number(&vals[2], (double)op->left_slot) != 0 ||
                flat_value_set_number(&vals[3], (double)op->right_slot) != 0 ||
                dblm_explain_set_text(ctx, &vals[4], op->index_name) != 0 ||
                dblm_explain_set_text(ctx, &vals[5], op->path) != 0 ||
                flat_value_set_number(&vals[6], (double)op->estimated_count) != 0 ||
                flat_obj_build(ctx->coll, ctx->pool,
                    (const char (*)[FLAT_OBJ_KEY_MAX + 1])op_keys, vals, 7, &object_id) != 0 ||
                flat_value_set_object(&item, object_id) != 0) { failed = 1; break; }
            flat_value_retain(ctx->coll, ctx->pool, &item);
            operation_items[i] = item;
        }
        if (!failed && flat_list_build(ctx->coll, ctx->pool, operation_items,
                (int)linear_plan.count, &operations_list) != 0) failed = 1;
        for (i = 0; i < linear_plan.count && !failed; ++i)
            flat_value_release(ctx->coll, ctx->pool, &operation_items[i]);
    } else if (flat_list_build(ctx->coll, ctx->pool, operation_items, 0, &operations_list) != 0) failed = 1;
    if (!failed) {
        if (flat_value_set_list(&operations_value, operations_list) != 0) failed = 1;
        else flat_value_retain(ctx->coll, ctx->pool, &operations_value);
    }
    if (!failed) {
        FlatValue vals[5];
        if (dblm_explain_set_text(ctx,&vals[0],plan_name) != 0 || dblm_explain_set_text(ctx,&vals[1],reason) != 0 ||
            (vals[2] = indexes_value, 0) ||
            (vals[3] = operations_value, 0) ||
            flat_value_set_number(&vals[4], linear_ready ? linear_estimate : -1.0) != 0 ||
            flat_obj_build(ctx->coll,ctx->pool,(const char (*)[FLAT_OBJ_KEY_MAX+1])object_keys,vals,5,&object_id) != 0 ||
            flat_value_set_object(&object_value,object_id) != 0) failed=1;
    }
    if (indexes_value.tag == VAL_LIST) flat_value_release(ctx->coll, ctx->pool, &indexes_value);
    if (operations_value.tag == VAL_LIST) flat_value_release(ctx->coll, ctx->pool, &operations_value);
    for (i = 0; i < 8; ++i) free(keys[i]);
    dblm_linear_plan_free(&linear_plan);
    flat_json_query_free(plan);
    if (failed) return dblm_fail(ctx,"dblm.explain.memory");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out,object_id);
}


static int dblm_key_query_has_numeric_range(const FlatDblmKeyQuery *query,
        int node_id, unsigned depth) {
    const FlatDblmKeyQueryNode *node;
    if (!query || node_id < 0 || (size_t)node_id >= query->count || depth > 128) return 0;
    node = &query->nodes[node_id];
    if (node->kind == FLAT_DBLM_KQ_AND || node->kind == FLAT_DBLM_KQ_OR)
        return dblm_key_query_has_numeric_range(query, node->left, depth + 1) ||
               dblm_key_query_has_numeric_range(query, node->right, depth + 1);
    if (node->kind == FLAT_DBLM_KQ_NOT)
        return dblm_key_query_has_numeric_range(query, node->left, depth + 1);
    if (node->kind == FLAT_DBLM_KQ_INT_BETWEEN) return 1;
    return node->kind == FLAT_DBLM_KQ_INT_CMP && node->compare >= FLAT_DBLM_KQ_GT &&
           node->compare <= FLAT_DBLM_KQ_LE;
}

static uint64_t dblm_explain_now_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

int flat_native_dblm_explain_analyze(FlatNativeCtx *ctx) {
    char buf[8192], *args[4], selector_text[512], query_text[4096], key_query_text[4096];
    const void *selector_bytes;
    size_t selector_len, i, def_count = 0;
    FlatValue selector_value, object_value, indexes_value, operations_value, execution_value, keytags_value;
    FlatValue index_items[256], operation_items[256];
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    DblmQuerySelector selector;
    DblmKeyFilter key_filter;
    DblmQueryCandidateSet keytag_candidates, json_candidates;
    DblmLinearPlan plan;
    DblmQueryState state;
    DblmLinearMetrics metrics;
    void *query = NULL;
    uint32_t id, tx_id = 0, query_id = 0, indexes_list = 0, operations_list = 0, object_id = 0, keytags_object_id = 0;
    int argc, code = 0, owned_tx = 0, failed = 0, root_slot = -1, optimized = 0;
    int keytag_plan_rc = 0, keytag_selected = 0, json_candidate_rc = 0;
    uint64_t mixed_tag_estimate = 0, mixed_json_estimate = 0;
    int mixed_intersection_strategy = 0;
    int mixed_tag_estimate_known = 1;
    uint64_t mixed_postings_read = 0, mixed_index_probes = 0;
    size_t mixed_candidates_before = 0, mixed_candidates_after = 0, mixed_temporary_bytes = 0;
    uint64_t total_records = 0, started, elapsed;
    double estimated = -1.0;
    char tx_err[128] = {0}, reason[64] = "no_safe_index_plan";
    const char *plan_name = "primary_scan";
    char object_keys[9][FLAT_OBJ_KEY_MAX + 1] = {
        {"plan"}, {"reason"}, {"indexes"}, {"operations"},
        {"estimatedCount"}, {"rootSlot"}, {"actualCount"}, {"execution"}, {"keyTags"}
    };
    memset(&plan, 0, sizeof(plan)); plan.root_slot = -1;
    memset(&key_filter, 0, sizeof(key_filter));
    memset(&keytag_candidates, 0, sizeof(keytag_candidates));
    keytag_candidates.numeric_range_state = -1;
    memset(&json_candidates, 0, sizeof(json_candidates));
    json_candidates.numeric_range_state = -1;
    memset(&state, 0, sizeof(state));
    memset(&metrics, 0, sizeof(metrics));
    memset(&indexes_value, 0, sizeof(indexes_value));
    memset(&operations_value, 0, sizeof(operations_value));
    memset(&execution_value, 0, sizeof(execution_value));
    memset(&keytags_value, 0, sizeof(keytags_value));
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 4, &argc) != 0 || (argc != 3 && argc != 4) ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        flat_native_parse_expr(ctx, args[1], &selector_value) != 0 ||
        dblm_value_view(ctx, &selector_value, &selector_bytes, &selector_len) != 0 ||
        !selector_len || selector_len >= sizeof(selector_text) || memchr(selector_bytes, 0, selector_len) != NULL ||
        dblm_parse_text_arg(ctx, args[2], query_text, sizeof(query_text)) != 0)
        return dblm_fail(ctx, "dblm.explainAnalyze.args");
    memcpy(selector_text, selector_bytes, selector_len); selector_text[selector_len] = '\0';
    if (dblm_parse_selector(selector_text, &selector) != 0) return dblm_fail(ctx, "dblm.selector.invalid");
    if (argc == 4) {
        char key_err[160] = {0};
        if (dblm_parse_text_arg(ctx, args[3], key_query_text, sizeof(key_query_text)) != 0 ||
            dblm_parse_key_filter(key_query_text, &key_filter, key_err, sizeof(key_err)) != 0 ||
            !key_filter.has_query) {
            dblm_key_filter_destroy(&key_filter);
            return dblm_fail(ctx, key_err[0] ? key_err : "dblm.explainAnalyze.keyQuery");
        }
    }
    query = flat_json_query_compile(query_text);
    if (!query) { dblm_key_filter_destroy(&key_filter); return dblm_fail(ctx, "dblm.query.invalid"); }

    /* Build the same lowered linear instruction stream and estimates as explain(). */
    ctx->panic_detail[0] = '\0';
    if (flat_dblm_begin(ctx->dblm, id, 1, dblm_task_id(ctx), &tx_id,
            tx_err, sizeof(tx_err), &code) == 0) owned_tx = 1;
    else tx_id = id;
    query_id = tx_id;
    if (flat_dblm_index_list(ctx->dblm, tx_id, dblm_task_id(ctx), defs,
            FLAT_DBLM_MAX_INDEXES, &def_count, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) == 0 &&
        dblm_linear_plan_node(ctx, tx_id, query, defs, def_count, 0,
            &plan, flat_json_query_root_node(query), 0, &root_slot)) {
        int composite = 0;
        for (i = 0; i < plan.count; ++i)
            if (plan.ops[i].kind != DBLM_LINEAR_INDEX_SCAN) composite = 1;
        if (composite && flat_dblm_count(ctx->dblm, tx_id, dblm_task_id(ctx),
                &total_records, ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            plan.count = 0; root_slot = -1;
        } else {
            for (i = 0; i < plan.count; ++i) {
                DblmLinearOp *op = &plan.ops[i];
                if (op->kind != DBLM_LINEAR_INDEX_SCAN) {
                    op->estimated_count = dblm_linear_estimate_binary(op->kind,
                        plan.ops[op->left_slot].estimated_count,
                        plan.ops[op->right_slot].estimated_count, total_records);
                    if (op->kind == DBLM_LINEAR_INTERSECTION &&
                        plan.ops[op->left_slot].estimated_count > plan.ops[op->right_slot].estimated_count) {
                        int swap = op->left_slot; op->left_slot = op->right_slot; op->right_slot = swap;
                    }
                }
            }
            plan.root_slot = root_slot;
            if (plan.count && root_slot >= 0) {
                estimated = (double)plan.ops[root_slot].estimated_count;
                plan_name = "linear_index_plan";
                snprintf(reason, sizeof(reason), "cost_based_linear_plan");
            }
        }
    }
    state.ctx = ctx; state.plan = query; state.count_only = 1; state.selector = &selector;
    if (flat_dblm_json_format(ctx->dblm, query_id, &state.json_format) != 0) {
        if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx),
                tx_err, sizeof(tx_err), &code);
        dblm_linear_plan_free(&plan);
        flat_json_query_free(query);
        dblm_key_filter_destroy(&key_filter);
        return dblm_fail(ctx, "dblm.explainAnalyze.json_format");
    }
    state.key_query = key_filter.has_query ? &key_filter.query : NULL;
    if (state.key_query) {
        size_t max_candidates = 0, max_bytes = 0;
        uint64_t stream_postings = 0;
        size_t stream_before = 0, stream_after = 0, stream_temp = 0;
        int stream_rc = 0;
        if (flat_dblm_query_limits(ctx->dblm, query_id, &max_candidates, &max_bytes) == 0) {
            keytag_candidates.max_candidates = max_candidates;
            keytag_candidates.max_bytes = max_bytes;
            stream_rc = dblm_query_try_stream_cross_candidates(ctx, query_id, query,
                state.key_query, max_candidates, max_bytes, &keytag_candidates,
                &stream_postings, &stream_before, &stream_after, &stream_temp);
        }
        if (stream_rc < 0) {
            if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
            dblm_query_candidates_free(&keytag_candidates);
            dblm_query_candidates_free(&json_candidates);
            dblm_linear_plan_free(&plan); flat_json_query_free(query); dblm_key_filter_destroy(&key_filter);
            return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", code);
        }
        if (stream_rc == 1) {
            mixed_tag_estimate = 0; /* full Key Tags cardinality is deliberately not materialized */
            mixed_tag_estimate_known = 0;
            mixed_json_estimate = stream_before;
            mixed_intersection_strategy = keytag_candidates.intersection_strategy >= 4 ? keytag_candidates.intersection_strategy : 3;
            mixed_postings_read = stream_postings;
            keytag_candidates.keytag_postings_read = stream_postings;
            mixed_index_probes = keytag_candidates.stream_index_probes;
            mixed_candidates_before = stream_before;
            mixed_candidates_after = stream_after;
            mixed_temporary_bytes = stream_temp;
            dblm_linear_plan_free(&plan);
            memset(&plan, 0, sizeof(plan)); plan.root_slot = 0; plan.count = 1; root_slot = 0;
            plan.ops[0].kind = DBLM_LINEAR_CROSS_INTERSECTION;
            plan.ops[0].left_slot = plan.ops[0].right_slot = -1;
            snprintf(plan.ops[0].index_name, sizeof(plan.ops[0].index_name), "key_tags+json_indexes");
            snprintf(plan.ops[0].path, sizeof(plan.ops[0].path), "streaming keyQuery AND JSON_QUERY");
            plan.ops[0].estimated_count = (uint64_t)stream_after;
            estimated = (double)stream_after;
            plan_name = mixed_intersection_strategy >= 4
                      ? "mixed_index_cursor_intersection" : "mixed_index_streaming_intersection";
            snprintf(reason, sizeof(reason), "%s", mixed_intersection_strategy >= 4
                     ? "key_tag_json_cursor_membership_probes"
                     : "streaming_key_tag_posting_intersection");
            keytag_selected = 2;
        } else {
            keytag_plan_rc = dblm_keytag_plan_node(ctx, query_id, state.key_query,
                state.key_query->root, &keytag_candidates, 0, max_candidates, max_bytes);
            if (keytag_plan_rc < 0) {
                if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
                dblm_query_candidates_free(&keytag_candidates);
                dblm_query_candidates_free(&json_candidates);
                dblm_linear_plan_free(&plan); flat_json_query_free(query); dblm_key_filter_destroy(&key_filter);
                return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", code);
            }
            /* Compatibility fallback for OR/NOT and other non-streamable shapes. */
            if (keytag_plan_rc == 1) {
                size_t used = dblm_linear_live_bytes(&keytag_candidates, 1);
                size_t json_budget = used >= max_bytes ? 0 : max_bytes - used;
                if (json_budget) json_candidate_rc = dblm_query_materialize_linear_candidates(
                    ctx, query_id, query, &json_candidates, max_candidates, json_budget);
                if (json_candidate_rc < 0) {
                    if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
                    dblm_query_candidates_free(&keytag_candidates);
                    dblm_query_candidates_free(&json_candidates);
                    dblm_linear_plan_free(&plan); flat_json_query_free(query); dblm_key_filter_destroy(&key_filter);
                    return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", code);
                }
                if (json_candidate_rc == 1) {
                    DblmQueryCandidateSet mixed;
                    size_t live_bytes = used + dblm_linear_live_bytes(&json_candidates, 1);
                    memset(&mixed, 0, sizeof(mixed));
                    if (live_bytes < max_bytes && dblm_linear_set_intersection(&mixed,
                            &keytag_candidates, &json_candidates, max_bytes-live_bytes) == 0) {
                        mixed_tag_estimate = (uint64_t)keytag_candidates.count;
                        mixed_json_estimate = (uint64_t)json_candidates.count;
                        mixed_intersection_strategy = mixed.intersection_strategy;
                        dblm_query_candidates_free(&keytag_candidates);
                        dblm_query_candidates_free(&json_candidates);
                        keytag_candidates = mixed;
                        dblm_linear_plan_free(&plan);
                        memset(&plan, 0, sizeof(plan)); plan.root_slot = 0; plan.count = 1; root_slot = 0;
                        plan.ops[0].kind = DBLM_LINEAR_CROSS_INTERSECTION;
                        plan.ops[0].left_slot = plan.ops[0].right_slot = -1;
                        snprintf(plan.ops[0].index_name, sizeof(plan.ops[0].index_name), "key_tags+json_indexes");
                        snprintf(plan.ops[0].path, sizeof(plan.ops[0].path), "keyQuery AND JSON_QUERY");
                        plan.ops[0].estimated_count = (uint64_t)keytag_candidates.count;
                        estimated = (double)keytag_candidates.count;
                        plan_name = "mixed_index_intersection";
                        snprintf(reason, sizeof(reason), "key_tag_and_json_candidate_intersection");
                        keytag_selected = 2;
                    } else dblm_query_candidates_free(&mixed);
                }
            }
            if (keytag_plan_rc == 1 && keytag_selected == 0 &&
                (!plan.count || root_slot < 0 || keytag_candidates.count < plan.ops[root_slot].estimated_count)) {
                dblm_query_candidates_free(&json_candidates);
                dblm_linear_plan_free(&plan);
                memset(&plan, 0, sizeof(plan)); plan.root_slot = 0; plan.count = 1; root_slot = 0;
                plan.ops[0].kind = DBLM_LINEAR_KEYTAG_SCAN;
                plan.ops[0].left_slot = plan.ops[0].right_slot = -1;
                snprintf(plan.ops[0].index_name, sizeof(plan.ops[0].index_name), "key_tags");
                snprintf(plan.ops[0].path, sizeof(plan.ops[0].path), "keyQuery");
                plan.ops[0].estimated_count = (uint64_t)keytag_candidates.count;
                estimated = (double)keytag_candidates.count;
                plan_name = "key_tag_posting_plan";
                snprintf(reason, sizeof(reason), "lower_key_tag_candidate_estimate");
                keytag_selected = 1;
            } else if (keytag_plan_rc == 1 && keytag_selected == 0) {
                dblm_query_candidates_free(&keytag_candidates);
                dblm_query_candidates_free(&json_candidates);
                keytag_plan_rc = 0;
            }
        }
    }
    if (!failed && state.key_query && keytag_candidates.numeric_range_state < 0 &&
        dblm_key_query_has_numeric_range(state.key_query, state.key_query->root, 0)) {
        char state_err[128] = {0};
        int state_code = 0, numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
        if (flat_dblm_numeric_keytag_index_state(ctx->dblm, tx_id, dblm_task_id(ctx),
                &numeric_state, state_err, sizeof(state_err), &state_code) != 0) {
            if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
            dblm_query_candidates_free(&keytag_candidates);
            dblm_query_candidates_free(&json_candidates);
            dblm_key_filter_destroy(&key_filter);
            dblm_linear_plan_free(&plan); flat_json_query_free(query);
            return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", state_code);
        }
        keytag_candidates.numeric_range_state = numeric_state;
    }
    started = dblm_explain_now_us();
    /* Keep the planning snapshot open through execution. The shared executor
     * receives the explicit transaction handle and therefore reuses it. */
    if (keytag_selected) {
        size_t ci;
        state.index_candidates = 1;
        optimized = 1;
        for (ci = 0; ci < keytag_candidates.count; ++ci) {
            FlatValue value;
            const void *value_bytes = NULL;
            size_t value_len = 0;
            int found = 0, cb;
            const DblmQueryCandidate *candidate = &keytag_candidates.items[ci];
            const unsigned char *key = dblm_query_candidate_key(&keytag_candidates, candidate);
            if (!dblm_selector_matches(&selector, key, candidate->key_len)) continue;
            if (flat_dblm_get(ctx->dblm, query_id, dblm_task_id(ctx), key, candidate->key_len,
                    &value, ctx->pool, &found, ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
                optimized = -1; break;
            }
            if (!found || dblm_value_view(ctx, &value, &value_bytes, &value_len) != 0) continue;
            state.records_fetched++;
            cb = dblm_query_scan_item(key, candidate->key_len, value_bytes, value_len, &state);
            if (cb < 0) { optimized = -1; break; }
            if (cb > 0) break;
        }
        metrics.actual_counts[0] = (int64_t)keytag_candidates.count;
    } else {
        optimized = dblm_query_try_linear_plan(ctx, query_id, query, &state, &selector, &metrics);
    }
    if (optimized < 0) {
        if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
        dblm_query_candidates_free(&keytag_candidates);
        dblm_query_candidates_free(&json_candidates);
        dblm_key_filter_destroy(&key_filter);
        dblm_linear_plan_free(&plan); flat_json_query_free(query);
        return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", code);
    }
    if (optimized == 0) {
        /* A primary scan is the normal plan when no safe index program exists;
         * mark fallback only when an indexed program was actually abandoned. */
        metrics.fallback = plan.count != 0;
        state.index_candidates = 0;
        if (flat_dblm_scan(ctx->dblm, query_id, dblm_task_id(ctx), selector.kind,
                selector.start, selector.start_len, selector.end, selector.end_len,
                dblm_query_scan_item, &state, ctx->panic_detail,
                sizeof(ctx->panic_detail), &code) != 0) {
            if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
            dblm_query_candidates_free(&keytag_candidates);
            dblm_query_candidates_free(&json_candidates);
            dblm_key_filter_destroy(&key_filter);
            dblm_linear_plan_free(&plan); flat_json_query_free(query);
            return dblm_lmdb_fail(ctx, "dblm.explainAnalyze.failed", code);
        }
    }
    if (owned_tx) (void)flat_dblm_abort(ctx->dblm, tx_id, dblm_task_id(ctx), tx_err, sizeof(tx_err), &code);
    elapsed = dblm_explain_now_us() - started;
    metrics.records_fetched = state.records_fetched;
    metrics.records_evaluated = state.records_evaluated;
    metrics.records_matched = state.matched;
    if (metrics.cursor_merge) {
        plan_name = metrics.cursor_multiway ? "cursor_streaming_multiway_intersection" : "cursor_streaming_intersection";
        snprintf(reason, sizeof(reason), metrics.cursor_multiway
                 ? "multiple_sorted_index_cursors_merged" : "two_sorted_index_cursors_merged");
    }
    if (metrics.fallback && strcmp(plan_name, "primary_scan") != 0)
        snprintf(reason, sizeof(reason), "linear_plan_fallback_to_primary_scan");

    /* Compatibility index list: ordinary index scans, or both source families
     * for the synthetic cross-index intersection instruction. */
    {
        int n = 0;
        char keys[5][FLAT_OBJ_KEY_MAX + 1] = {{"name"},{"path"},{"estimate"},{"order"},{"estimateKnown"}};
        if (keytag_selected == 2) {
            const char *names[2] = {"key_tags", "json_secondary_indexes"};
            const char *paths[2] = {"keyQuery", "JSON_QUERY"};
            uint64_t estimates[2] = {mixed_tag_estimate, mixed_json_estimate};
            for (i = 0; i < 2; ++i) {
                FlatValue v[5], item;
                if (dblm_explain_set_text(ctx, &v[0], names[i]) != 0 ||
                    dblm_explain_set_text(ctx, &v[1], paths[i]) != 0 ||
                    flat_value_set_number(&v[2], (double)estimates[i]) != 0 ||
                    flat_value_set_number(&v[3], (double)i) != 0 ||
                    flat_value_set_bool(&v[4], i == 0 ? mixed_tag_estimate_known : 1) != 0 ||
                    flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])keys, v, 5, &object_id) != 0 ||
                    flat_value_set_object(&item, object_id) != 0) { failed = 1; break; }
                flat_value_retain(ctx->coll, ctx->pool, &item); index_items[n++] = item;
            }
        } else {
            for (i = 0; i < plan.count && n < 256; ++i) if (plan.ops[i].kind == DBLM_LINEAR_INDEX_SCAN) {
                FlatValue v[5], item;
                if (dblm_explain_set_text(ctx, &v[0], plan.ops[i].index_name) != 0 ||
                    dblm_explain_set_text(ctx, &v[1], plan.ops[i].path) != 0 ||
                    flat_value_set_number(&v[2], (double)plan.ops[i].estimated_count) != 0 ||
                    flat_value_set_number(&v[3], (double)n) != 0 ||
                    flat_value_set_bool(&v[4], 1) != 0 ||
                    flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])keys, v, 5, &object_id) != 0 ||
                    flat_value_set_object(&item, object_id) != 0) { failed = 1; break; }
                flat_value_retain(ctx->coll, ctx->pool, &item); index_items[n++] = item;
            }
        }
        if (!failed && flat_list_build(ctx->coll, ctx->pool, index_items, n, &indexes_list) != 0) failed = 1;
        for (i = 0; i < (size_t)n && !failed; ++i) flat_value_release(ctx->coll, ctx->pool, &index_items[i]);
    }
    if (!failed && flat_value_set_list(&indexes_value, indexes_list) == 0) flat_value_retain(ctx->coll, ctx->pool, &indexes_value); else failed = 1;

    if (!failed) {
        char keys[16][FLAT_OBJ_KEY_MAX + 1] = {{"op"},{"slot"},{"left"},{"right"},{"index"},{"path"},{"estimate"},{"actualCount"},{"strategy"},{"postingKeysRead"},{"candidatesBefore"},{"candidatesAfter"},{"temporaryBytes"},{"cursorReads"},{"mergeSteps"},{"indexProbes"}};
        for (i = 0; i < plan.count; ++i) {
            DblmLinearOp *op = &plan.ops[i]; FlatValue v[16], item;
            const char *strategy = op->kind == DBLM_LINEAR_CROSS_INTERSECTION
                ? (mixed_intersection_strategy == 5 ? "keytag_json_cursor_union" : mixed_intersection_strategy == 4 ? "keytag_json_cursor_probe" : mixed_intersection_strategy == 3 ? "streaming_posting_probe" : mixed_intersection_strategy == 2 ? "sparse_binary_probe" : "sorted_merge")
                : (metrics.cursor_merge && (int)i == root_slot ? (metrics.cursor_multiway ? "multiway_cursor_merge" : "cursor_merge") :
                   (metrics.cursor_merge && op->kind == DBLM_LINEAR_INDEX_SCAN ? "cursor_input" : "none"));
            const char *name = op->kind == DBLM_LINEAR_INDEX_SCAN ? "index_scan" :
                               op->kind == DBLM_LINEAR_KEYTAG_SCAN ? "key_tag_posting_scan" :
                               op->kind == DBLM_LINEAR_CROSS_INTERSECTION ? "cross_index_intersection" :
                               (metrics.cursor_merge && (int)i == root_slot) ? (metrics.cursor_multiway ? "multiway_cursor_intersection" : "cursor_intersection") :
                               op->kind == DBLM_LINEAR_UNION ? "union" : "intersection";
            if (dblm_explain_set_text(ctx, &v[0], name) != 0 ||
                flat_value_set_number(&v[1], (double)i) != 0 ||
                flat_value_set_number(&v[2], (double)op->left_slot) != 0 ||
                flat_value_set_number(&v[3], (double)op->right_slot) != 0 ||
                dblm_explain_set_text(ctx, &v[4], op->index_name) != 0 ||
                dblm_explain_set_text(ctx, &v[5], op->path) != 0 ||
                flat_value_set_number(&v[6], (double)op->estimated_count) != 0 ||
                flat_value_set_number(&v[7], (double)metrics.actual_counts[i]) != 0 ||
                dblm_explain_set_text(ctx, &v[8], strategy) != 0 ||
                flat_value_set_number(&v[9], (double)mixed_postings_read) != 0 ||
                flat_value_set_number(&v[10], (double)mixed_candidates_before) != 0 ||
                flat_value_set_number(&v[11], (double)mixed_candidates_after) != 0 ||
                flat_value_set_number(&v[12], (double)mixed_temporary_bytes) != 0 ||
                flat_value_set_number(&v[13], (double)metrics.cursor_reads[i]) != 0 ||
                flat_value_set_number(&v[14], (double)((metrics.cursor_merge && (int)i == root_slot) ? metrics.cursor_merge_steps : 0)) != 0 ||
                flat_value_set_number(&v[15], (double)mixed_index_probes) != 0 ||
                flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])keys, v, 16, &object_id) != 0 ||
                flat_value_set_object(&item, object_id) != 0) { failed = 1; break; }
            flat_value_retain(ctx->coll, ctx->pool, &item); operation_items[i] = item;
        }
        if (!failed && flat_list_build(ctx->coll, ctx->pool, operation_items, (int)plan.count, &operations_list) != 0) failed = 1;
        for (i = 0; i < plan.count && !failed; ++i) flat_value_release(ctx->coll, ctx->pool, &operation_items[i]);
    }
    if (!failed && flat_value_set_list(&operations_value, operations_list) == 0) flat_value_retain(ctx->coll, ctx->pool, &operations_value); else failed = 1;

    if (!failed) {
        char ek[5][FLAT_OBJ_KEY_MAX + 1] = {{"elapsedUs"},{"recordsFetched"},{"recordsEvaluated"},{"recordsMatched"},{"fallback"}};
        FlatValue ev[5];
        if (flat_value_set_number(&ev[0], (double)elapsed) != 0 ||
            flat_value_set_number(&ev[1], (double)metrics.records_fetched) != 0 ||
            flat_value_set_number(&ev[2], (double)metrics.records_evaluated) != 0 ||
            flat_value_set_number(&ev[3], (double)metrics.records_matched) != 0 ||
            flat_value_set_bool(&ev[4], metrics.fallback) != 0 ||
            flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])ek, ev, 5, &object_id) != 0 ||
            flat_value_set_object(&execution_value, object_id) != 0) failed = 1;
        else flat_value_retain(ctx->coll, ctx->pool, &execution_value);
    }
    if (!failed) {
        char keytag_keys[8][FLAT_OBJ_KEY_MAX + 1] = {
            {"strategy"}, {"numericIndexUsed"}, {"numericIndexState"},
            {"postingsRead"}, {"candidatesBefore"}, {"candidatesAfter"},
            {"fallbackReason"}, {"temporaryBytes"}
        };
        FlatValue kv[8];
        const char *strategy = "not_applicable";
        const char *state_name = "NOT_APPLICABLE";
        const char *fallback_reason = "not_applicable";
        uint64_t postings_read = keytag_candidates.keytag_postings_read;
        size_t candidates_before = (size_t)postings_read;
        size_t candidates_after = keytag_candidates.count;
        int numeric_state = keytag_candidates.numeric_range_state;
        if (state.key_query) {
            if (numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_DISABLED) state_name = "DISABLED";
            else if (numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND) state_name = "NOT_FOUND";
            else if (numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_BUILDING) state_name = "BUILDING";
            else if (numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_PAUSED) state_name = "PAUSED";
            else if (numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_READY) state_name = "READY";
            else if (numeric_state == -2) state_name = "MIXED";
            if (keytag_candidates.numeric_range_used) {
                strategy = "numeric_btree_range";
                fallback_reason = "none";
            } else if (keytag_candidates.numeric_range_fallback &&
                       !(keytag_selected == 2 && mixed_intersection_strategy >= 3)) {
                strategy = "keytag_dictionary_scan";
                fallback_reason = numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_DISABLED ? "numeric_index_disabled" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND ? "numeric_index_not_built" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_BUILDING ? "numeric_index_building" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_PAUSED ? "numeric_index_paused" :
                    "numeric_index_unavailable";
            } else if (keytag_selected == 2 && mixed_intersection_strategy >= 3) {
                strategy = "keytag_posting_stream";
                fallback_reason = keytag_candidates.numeric_range_fallback && numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_READY
                    ? "numeric_range_candidate_budget" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_DISABLED ? "numeric_index_disabled" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND ? "numeric_index_not_built" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_BUILDING ? "numeric_index_building" :
                    numeric_state == FLAT_DBLM_NUMERIC_LOOKUP_PAUSED ? "numeric_index_paused" :
                    "numeric_range_not_selected_by_streaming_plan";
                candidates_before = mixed_candidates_before;
                candidates_after = mixed_candidates_after;
            } else if (keytag_selected) {
                strategy = "keytag_posting_plan";
                fallback_reason = "numeric_range_not_applicable";
            } else {
                strategy = "primary_scan";
                fallback_reason = "no_safe_keytag_candidate_plan";
            }
        }
        if (dblm_explain_set_text(ctx, &kv[0], strategy) != 0 ||
            flat_value_set_bool(&kv[1], keytag_candidates.numeric_range_used) != 0 ||
            dblm_explain_set_text(ctx, &kv[2], state_name) != 0 ||
            flat_value_set_number(&kv[3], (double)postings_read) != 0 ||
            flat_value_set_number(&kv[4], (double)candidates_before) != 0 ||
            flat_value_set_number(&kv[5], (double)candidates_after) != 0 ||
            dblm_explain_set_text(ctx, &kv[6], fallback_reason) != 0 ||
            flat_value_set_number(&kv[7], (double)keytag_candidates.stream_temporary_bytes) != 0 ||
            flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])keytag_keys, kv, 8, &keytags_object_id) != 0 ||
            flat_value_set_object(&keytags_value, keytags_object_id) != 0) failed = 1;
        else flat_value_retain(ctx->coll, ctx->pool, &keytags_value);
    }
    if (!failed) {
        FlatValue v[9];
        if (dblm_explain_set_text(ctx, &v[0], plan_name) != 0 ||
            dblm_explain_set_text(ctx, &v[1], reason) != 0 ||
            (v[2] = indexes_value, 0) || (v[3] = operations_value, 0) ||
            flat_value_set_number(&v[4], estimated) != 0 ||
            flat_value_set_number(&v[5], (double)root_slot) != 0 ||
            flat_value_set_number(&v[6], (double)metrics.records_matched) != 0 ||
            (v[7] = execution_value, 0) || (v[8] = keytags_value, 0) ||
            flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX+1])object_keys, v, 9, &object_id) != 0 ||
            flat_value_set_object(&object_value, object_id) != 0) failed = 1;
    }
    if (indexes_value.tag == VAL_LIST) flat_value_release(ctx->coll, ctx->pool, &indexes_value);
    if (operations_value.tag == VAL_LIST) flat_value_release(ctx->coll, ctx->pool, &operations_value);
    if (execution_value.tag == VAL_OBJECT) flat_value_release(ctx->coll, ctx->pool, &execution_value);
    if (keytags_value.tag == VAL_OBJECT) flat_value_release(ctx->coll, ctx->pool, &keytags_value);
    dblm_query_candidates_free(&keytag_candidates);
    dblm_query_candidates_free(&json_candidates);
    dblm_key_filter_destroy(&key_filter);
    dblm_linear_plan_free(&plan); flat_json_query_free(query);
    if (failed) return dblm_fail(ctx, "dblm.explainAnalyze.memory");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}


int flat_native_dblm_index_check(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    FlatDblmIndexCheck report;
    FlatValue values[6], object;
    char keys[6][FLAT_OBJ_KEY_MAX + 1] = {
        {"valid"}, {"checkedRecords"}, {"expectedEntries"},
        {"actualEntries"}, {"missingEntries"}, {"orphanEntries"}
    };
    uint32_t id, object_id;
    int argc, code = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexCheck.args");
    ctx->panic_detail[0] = '\0';
    if (flat_dblm_index_check(ctx->dblm, id, dblm_task_id(ctx), name, strlen(name), &report,
                              ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexCheck.failed", code);
    if (flat_value_set_bool(&values[0], report.missing_entries == 0 && report.orphan_entries == 0 &&
                            report.expected_entries == report.actual_entries) != 0 ||
        flat_value_set_number(&values[1], (double)report.checked_records) != 0 ||
        flat_value_set_number(&values[2], (double)report.expected_entries) != 0 ||
        flat_value_set_number(&values[3], (double)report.actual_entries) != 0 ||
        flat_value_set_number(&values[4], (double)report.missing_entries) != 0 ||
        flat_value_set_number(&values[5], (double)report.orphan_entries) != 0 ||
        flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, 6, &object_id) != 0 ||
        flat_value_set_object(&object, object_id) != 0)
        return dblm_fail(ctx, "dblm.indexCheck.memory");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}


int flat_native_dblm_cursor(FlatNativeCtx *ctx) {
    char buf[256], *args[1];
    int count, code = 0;
    uint32_t source_id, cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &source_id) != 0) return dblm_fail(ctx, "dblm.cursor.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_open(ctx->dblm, source_id, dblm_task_id(ctx), &cursor_id,
                              ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)cursor_id);
}

int flat_native_dblm_cursor_close(FlatNativeCtx *ctx) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &cursor_id) != 0) return dblm_fail(ctx, "dblm.cursorClose.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_close(ctx->dblm, cursor_id, dblm_task_id(ctx),
                               ctx->panic_detail, sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursorClose.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int dblm_native_cursor_move(FlatNativeCtx *ctx, int operation, int with_key) {
    char buf[4096], *args[2];
    int count, code = 0, found = 0;
    uint32_t cursor_id;
    FlatValue key_value;
    const void *key = NULL;
    size_t key_len = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 2, &count) != 0 ||
        count != (with_key ? 2 : 1) || dblm_parse_id(ctx, args[0], &cursor_id) != 0 ||
        (with_key && dblm_parse_key(ctx, args[1], &key_value, &key, &key_len) != 0))
        return dblm_fail(ctx, "dblm.cursor.move.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_move(ctx->dblm, cursor_id, dblm_task_id(ctx), operation,
                              key, key_len, &found, ctx->panic_detail,
                              sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.move.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, found);
}

int flat_native_dblm_first(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 0, 0); }
int flat_native_dblm_last(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 1, 0); }
int flat_native_dblm_next(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 2, 0); }
int flat_native_dblm_prev(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 3, 0); }
int flat_native_dblm_seek(FlatNativeCtx *ctx) { return dblm_native_cursor_move(ctx, 4, 1); }

static int dblm_native_cursor_get(FlatNativeCtx *ctx, int want_key) {
    char buf[128], *args[1];
    int count, code = 0;
    uint32_t cursor_id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof buf, args, 1, &count) != 0 || count != 1 ||
        dblm_parse_id(ctx, args[0], &cursor_id) != 0)
        return dblm_fail(ctx, "dblm.cursor.value.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_cursor_value(ctx->dblm, cursor_id, dblm_task_id(ctx), want_key,
                               ctx->out, ctx->pool, ctx->panic_detail,
                               sizeof ctx->panic_detail, &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.cursor.value.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return 0;
}

int flat_native_dblm_cursor_key(FlatNativeCtx *ctx) { return dblm_native_cursor_get(ctx, 1); }
int flat_native_dblm_cursor_value(FlatNativeCtx *ctx) { return dblm_native_cursor_get(ctx, 0); }


int flat_native_dblm_index_define(FlatNativeCtx *ctx) {
    char buf[1024], *args[4], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
    int argc, code = 0, unique = 0;
    uint32_t id;
    FlatValue flag;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 4, &argc) != 0 ||
        (argc != 3 && argc != 4) || dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0 ||
        dblm_parse_text_arg(ctx, args[2], path, sizeof(path)) != 0)
        return dblm_fail(ctx, "dblm.indexDefine.args");
    if (argc == 4) {
        if (flat_native_parse_expr(ctx, args[3], &flag) != 0 || flag.tag != VAL_BOOL)
            return dblm_fail(ctx, "dblm.indexDefine.unique");
        unique = flag.u.boolean ? 1 : 0;
    }
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_define(ctx->dblm, id, name, strlen(name), path, strlen(path), unique,
                               ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexDefine.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_index_build(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0; uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexBuild.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_build(ctx->dblm, id, name, strlen(name),
                              ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexBuild.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_index_rebuild(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0; uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexRebuild.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_rebuild(ctx->dblm, id, name, strlen(name),
                                ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexRebuild.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static const char *dblm_rebuild_state_name(FlatDblmIndexRebuildState state) {
    switch (state) {
        case FLAT_DBLM_REBUILD_READY: return "READY";
        case FLAT_DBLM_REBUILD_BUILDING: return "BUILDING";
        case FLAT_DBLM_REBUILD_PAUSED: return "PAUSED";
        case FLAT_DBLM_REBUILD_NOT_FOUND: default: return "NOT_FOUND";
    }
}

static int dblm_rebuild_status_value(FlatNativeCtx *ctx,
                                     const FlatDblmIndexRebuildStatus *status) {
    static const char *const key_names[8] = {
        "state", "rebuilding", "processed", "total", "progress", "done",
        "journalEntries", "journalBytes"
    };
    char keys[8][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[8], object;
    uint32_t object_id; size_t i;
    const char *state;
    if (!ctx || !status) return -1;
    state = dblm_rebuild_state_name(status->state);
    if (flat_value_set_str_inline(&values[0], state, strlen(state)) != 0 ||
        flat_value_set_bool(&values[1], status->rebuilding != 0) != 0 ||
        flat_value_set_number(&values[2], (double)status->processed) != 0 ||
        flat_value_set_number(&values[3], (double)status->total) != 0 ||
        flat_value_set_number(&values[4], (double)status->progress) != 0 ||
        flat_value_set_bool(&values[5], status->done != 0) != 0 ||
        flat_value_set_number(&values[6], (double)status->journal_entries) != 0 ||
        flat_value_set_number(&values[7], (double)status->journal_bytes) != 0) return -1;
    for (i = 0; i < 8; ++i) snprintf(keys[i], sizeof(keys[i]), "%s", key_names[i]);
    if (flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                       values, 8, &object_id) != 0 || flat_value_set_object(&object, object_id) != 0)
        return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}

int flat_native_dblm_index_rebuild_start(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0; uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 || dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexRebuildStart.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_rebuild_start(ctx->dblm, id, name, strlen(name),
                                      ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexRebuildStart.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_index_rebuild_step(FlatNativeCtx *ctx) {
    char buf[512], *args[3], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0; uint32_t id, batch_size;
    FlatDblmIndexRebuildStatus status;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 3, &argc) != 0 || argc != 3 ||
        dblm_parse_id(ctx, args[0], &id) != 0 || dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0 ||
        dblm_parse_id(ctx, args[2], &batch_size) != 0)
        return dblm_fail(ctx, "dblm.indexRebuildStep.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_rebuild_step(ctx->dblm, id, name, strlen(name), batch_size, &status,
                                     ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexRebuildStep.failed", code);
    return dblm_rebuild_status_value(ctx, &status);
}

int flat_native_dblm_index_rebuild_status(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0; uint32_t id;
    FlatDblmIndexRebuildStatus status;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 || dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexRebuildStatus.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_rebuild_status(ctx->dblm, id, dblm_task_id(ctx), name, strlen(name), &status,
                                       ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexRebuildStatus.failed", code);
    return dblm_rebuild_status_value(ctx, &status);
}

int flat_native_dblm_keytag_rebuild_start(FlatNativeCtx *ctx) {
    char buf[256], *args[1]; int argc, code=0; uint32_t id;
    if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dblm||
       dblm_split_args(ctx->inner,buf,sizeof(buf),args,1,&argc)!=0||argc!=1||dblm_parse_id(ctx,args[0],&id)!=0)
        return dblm_fail(ctx,"dblm.keyTagRebuildStart.args");
    ctx->panic_detail[0]=0;
    if(flat_dblm_keytag_rebuild_start(ctx->dblm,id,ctx->panic_detail,sizeof(ctx->panic_detail),&code)!=0)
        return dblm_lmdb_fail(ctx,"dblm.keyTagRebuildStart.failed",code);
    *ctx->io_status=FLAT_IO_OK;return flat_value_set_bool(ctx->out,1);
}
int flat_native_dblm_keytag_rebuild_step(FlatNativeCtx *ctx) {
    char buf[256], *args[2]; int argc,code=0;uint32_t id,batch;FlatDblmIndexRebuildStatus status;
    if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dblm||
       dblm_split_args(ctx->inner,buf,sizeof(buf),args,2,&argc)!=0||argc!=2||
       dblm_parse_id(ctx,args[0],&id)!=0||dblm_parse_id(ctx,args[1],&batch)!=0)
        return dblm_fail(ctx,"dblm.keyTagRebuildStep.args");
    ctx->panic_detail[0]=0;
    if(flat_dblm_keytag_rebuild_step(ctx->dblm,id,batch,&status,ctx->panic_detail,sizeof(ctx->panic_detail),&code)!=0)
        return dblm_lmdb_fail(ctx,"dblm.keyTagRebuildStep.failed",code);
    return dblm_rebuild_status_value(ctx,&status);
}
int flat_native_dblm_numeric_index_build(FlatNativeCtx *ctx) {
    char buf[256], *args[1]; int argc, code = 0; uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 1, &argc) != 0 ||
        argc != 1 || dblm_parse_id(ctx, args[0], &id) != 0)
        return dblm_fail(ctx, "dblm.numericIndexBuild.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_numeric_index_build(ctx->dblm, id, ctx->panic_detail,
            sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.numericIndexBuild.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_dblm_numeric_index_build_step(FlatNativeCtx *ctx) {
    char buf[256], *args[2]; int argc, code = 0; uint32_t id, batch;
    FlatDblmIndexRebuildStatus status;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 || dblm_parse_id(ctx, args[1], &batch) != 0)
        return dblm_fail(ctx, "dblm.numericIndexBuildStep.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_numeric_index_build_step(ctx->dblm, id, batch, &status,
            ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.numericIndexBuildStep.failed", code);
    return dblm_rebuild_status_value(ctx, &status);
}

int flat_native_dblm_numeric_index_build_status(FlatNativeCtx *ctx) {
    char buf[256], *args[1]; int argc, code = 0; uint32_t id;
    FlatDblmIndexRebuildStatus status;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 1, &argc) != 0 ||
        argc != 1 || dblm_parse_id(ctx, args[0], &id) != 0)
        return dblm_fail(ctx, "dblm.numericIndexBuildStatus.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_numeric_index_build_status(ctx->dblm, id, &status,
            ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.numericIndexBuildStatus.failed", code);
    return dblm_rebuild_status_value(ctx, &status);
}

int flat_native_dblm_keytag_stats(FlatNativeCtx *ctx) {
    static const char *const key_names[6] = {
        "keyTagMode", "tagRecords", "hashEntries", "postingEntries",
        "tagsWithoutPostings", "orphanPostings"
    };
    char keys[6][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[6];
    FlatDblmKeyTagStats stats;
    uint32_t id, object_id;
    uint64_t numbers[6];
    int code = 0;
    size_t i;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "keyTagStats") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_keytag_stats(ctx->dblm, id, dblm_task_id(ctx), &stats,
            ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.keyTagStats.failed", code);
    numbers[0] = stats.key_tag_mode;
    numbers[1] = stats.tag_records;
    numbers[2] = stats.hash_entries;
    numbers[3] = stats.posting_entries;
    numbers[4] = stats.tags_without_postings;
    numbers[5] = stats.orphan_postings;
    for (i = 0; i < 6; ++i) {
        snprintf(keys[i], sizeof keys[i], "%s", key_names[i]);
        if (flat_value_set_number(&values[i], (double)numbers[i]) != 0)
            return dblm_fail(ctx, "dblm.keyTagStats.value");
    }
    if (flat_obj_build(ctx->coll, ctx->pool,
            (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 6, &object_id) != 0)
        return dblm_fail(ctx, "dblm.keyTagStats.object");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}

int flat_native_dblm_keytag_prune(FlatNativeCtx *ctx) {
    static const char *const key_names[3] = {
        "dictionaryRecordsRemoved", "hashEntriesRemoved", "orphanPostingsRemoved"
    };
    char keys[3][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    FlatValue values[3];
    FlatDblmKeyTagPruneResult result;
    uint32_t id, object_id;
    uint64_t numbers[3];
    int code = 0;
    size_t i;
    if (!ctx || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_parse_single_id(ctx, &id, "keyTagPrune") != 0) return -1;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_keytag_prune(ctx->dblm, id, dblm_task_id(ctx), &result,
            ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.keyTagPrune.failed", code);
    numbers[0] = result.dictionary_records_removed;
    numbers[1] = result.hash_entries_removed;
    numbers[2] = result.orphan_postings_removed;
    for (i = 0; i < 3; ++i) {
        snprintf(keys[i], sizeof keys[i], "%s", key_names[i]);
        if (flat_value_set_number(&values[i], (double)numbers[i]) != 0)
            return dblm_fail(ctx, "dblm.keyTagPrune.value");
    }
    if (flat_obj_build(ctx->coll, ctx->pool,
            (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys, values, 3, &object_id) != 0)
        return dblm_fail(ctx, "dblm.keyTagPrune.object");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_object(ctx->out, object_id);
}

int flat_native_dblm_keytag_rebuild_status(FlatNativeCtx *ctx) {
    char buf[256], *args[1];int argc,code=0;uint32_t id;FlatDblmIndexRebuildStatus status;
    if(!ctx||!ctx->inner||!ctx->out||!ctx->io_status||!ctx->dblm||
       dblm_split_args(ctx->inner,buf,sizeof(buf),args,1,&argc)!=0||argc!=1||dblm_parse_id(ctx,args[0],&id)!=0)
        return dblm_fail(ctx,"dblm.keyTagRebuildStatus.args");
    ctx->panic_detail[0]=0;
    if(flat_dblm_keytag_rebuild_status(ctx->dblm,id,&status,ctx->panic_detail,sizeof(ctx->panic_detail),&code)!=0)
        return dblm_lmdb_fail(ctx,"dblm.keyTagRebuildStatus.failed",code);
    return dblm_rebuild_status_value(ctx,&status);
}

static int flat_native_dblm_index_rebuild_cleanup(FlatNativeCtx *ctx, int drop) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0, changed = 0; uint32_t id; int rc;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm ||
        dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 || dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, drop ? "dblm.indexRebuildDrop.args" : "dblm.indexRebuildStop.args");
    ctx->panic_detail[0] = 0;
    if (drop) rc = flat_dblm_index_rebuild_drop(ctx->dblm, id, name, strlen(name), &changed,
                                               ctx->panic_detail, sizeof(ctx->panic_detail), &code);
    else rc = flat_dblm_index_rebuild_stop(ctx->dblm, id, name, strlen(name), &changed,
                                          ctx->panic_detail, sizeof(ctx->panic_detail), &code);
    if (rc != 0) return dblm_lmdb_fail(ctx, drop ? "dblm.indexRebuildDrop.failed" : "dblm.indexRebuildStop.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, changed != 0);
}

int flat_native_dblm_index_rebuild_stop(FlatNativeCtx *ctx) {
    return flat_native_dblm_index_rebuild_cleanup(ctx, 0);
}
int flat_native_dblm_index_rebuild_drop(FlatNativeCtx *ctx) {
    return flat_native_dblm_index_rebuild_cleanup(ctx, 1);
}

int flat_native_dblm_index_drop(FlatNativeCtx *ctx) {
    char buf[512], *args[2], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0, dropped = 0;
    uint32_t id;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 2, &argc) != 0 || argc != 2 ||
        dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0)
        return dblm_fail(ctx, "dblm.indexDrop.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_drop(ctx->dblm, id, name, strlen(name), &dropped,
                             ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexDrop.failed", code);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, dropped);
}


typedef struct DblmIndexLookupState {
    FlatNativeCtx *ctx;
    FlatValue *items;
    int count;
    int capacity;
    int limit;
} DblmIndexLookupState;

static int dblm_index_lookup_collect(const void *key, size_t key_len,
                                     const void *record_value, size_t record_value_len, void *user) {
    (void)record_value; (void)record_value_len;
    DblmIndexLookupState *state = (DblmIndexLookupState *)user;
    FlatNativeCtx *ctx = state->ctx;
    FlatValue value;
    if (state->count >= state->limit) return 1;
    if (key_len <= FLAT_INLINE_STR_MAX) {
        if (flat_value_set_str_inline(&value, (const char *)key, key_len) != 0) return -1;
    } else {
        uint32_t ref_id;
        if (flat_pool_alloc_copy(ctx->pool, key, key_len, &ref_id) != 0 ||
            flat_value_set_str_ref(&value, ref_id) != 0) return -1;
    }
    if (state->count == state->capacity) {
        int next_capacity = state->capacity ? state->capacity * 2 : 16;
        FlatValue *next;
        if (next_capacity > state->limit) next_capacity = state->limit;
        next = (FlatValue *)realloc(state->items, (size_t)next_capacity * sizeof(*next));
        if (!next) return -1;
        state->items = next;
        state->capacity = next_capacity;
    }
    flat_value_retain(ctx->coll, ctx->pool, &value);
    state->items[state->count++] = value;
    return state->count >= state->limit ? 1 : 0;
}

int flat_native_dblm_index_lookup(FlatNativeCtx *ctx) {
    char buf[2048], *args[5], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0, i;
    uint32_t id, list_id;
    uint64_t limit = FLAT_LIST_MAX_ELEMS, offset = 0, found = 0;
    FlatValue value;
    const void *bytes = NULL;
    size_t len = 0;
    unsigned char *encoded = NULL;
    size_t encoded_len = 0;
    DblmIndexLookupState state;
    double number;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 5, &argc) != 0 ||
        argc < 3 || argc > 5 || dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0 ||
        flat_native_parse_expr(ctx, args[2], &value) != 0)
        return dblm_fail(ctx, "dblm.indexLookup.args");
    if (argc >= 4 && dblm_parse_nonnegative(ctx, args[3], FLAT_LIST_MAX_ELEMS, &limit) != 0)
        return dblm_fail(ctx, "dblm.indexLookup.limit");
    if (argc == 5 && dblm_parse_nonnegative(ctx, args[4], UINT32_MAX, &offset) != 0)
        return dblm_fail(ctx, "dblm.indexLookup.offset");
    if (value.tag == VAL_STR_INLINE || value.tag == VAL_STR_REF) {
        if (dblm_value_view(ctx, &value, &bytes, &len) != 0 || len > SIZE_MAX - 1)
            return dblm_fail(ctx, "dblm.indexLookup.value");
        encoded = (unsigned char *)malloc(len + 1);
        if (!encoded) return dblm_fail(ctx, "dblm.indexLookup.memory");
        encoded[0] = 1;
        if (len) memcpy(encoded + 1, bytes, len);
        encoded_len = len + 1;
    } else if (value.tag == VAL_NUMBER) {
        uint64_t bits;
        int j;
        number = flat_number_as_f64(&value);
        if (!isfinite(number)) return dblm_fail(ctx, "dblm.indexLookup.value");
        if (number == 0.0) number = 0.0;
        memcpy(&bits, &number, sizeof(bits));
        encoded = (unsigned char *)malloc(9);
        if (!encoded) return dblm_fail(ctx, "dblm.indexLookup.memory");
        encoded[0] = 2;
        for (j = 0; j < 8; ++j) encoded[j + 1] = (unsigned char)(bits >> (56 - j * 8));
        encoded_len = 9;
    } else if (value.tag == VAL_BOOL) {
        encoded = (unsigned char *)malloc(2);
        if (!encoded) return dblm_fail(ctx, "dblm.indexLookup.memory");
        encoded[0] = 3; encoded[1] = value.u.boolean ? 1 : 0; encoded_len = 2;
    } else return dblm_fail(ctx, "dblm.indexLookup.value");

    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    state.limit = (int)limit;
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_lookup(ctx->dblm, id, dblm_task_id(ctx), name, strlen(name),
                               NULL, 0, encoded, encoded_len, limit, offset,
                               dblm_index_lookup_collect, &state, &found,
                               ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
        free(encoded);
        for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
        free(state.items);
        return dblm_lmdb_fail(ctx, "dblm.indexLookup.failed", code);
    }
    free(encoded);
    if (flat_list_build(ctx->coll, ctx->pool, state.items, state.count, &list_id) != 0) {
        for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
        free(state.items);
        return dblm_fail(ctx, "dblm.indexLookup.memory");
    }
    for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
    free(state.items);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, list_id);
}


static int dblm_native_index_lookup_string(FlatNativeCtx *ctx, int is_range) {
    char buf[2048], *args[6], name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int argc, code = 0, i;
    uint32_t id, list_id;
    uint64_t limit = FLAT_LIST_MAX_ELEMS, offset = 0, found = 0;
    FlatValue first, second;
    const void *first_bytes = NULL, *second_bytes = NULL;
    size_t first_len = 0, second_len = 0;
    DblmIndexLookupState state;
    int expected_min = is_range ? 4 : 3;
    int expected_max = is_range ? 6 : 5;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->pool || !ctx->coll)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 6, &argc) != 0 ||
        argc < expected_min || argc > expected_max || dblm_parse_id(ctx, args[0], &id) != 0 ||
        dblm_parse_text_arg(ctx, args[1], name, sizeof(name)) != 0 ||
        flat_native_parse_expr(ctx, args[2], &first) != 0 ||
        (first.tag != VAL_STR_INLINE && first.tag != VAL_STR_REF))
        return dblm_fail(ctx, is_range ? "dblm.indexLookupRange.args" : "dblm.indexLookupPrefix.args");
    if (dblm_value_view(ctx, &first, &first_bytes, &first_len) != 0)
        return dblm_fail(ctx, is_range ? "dblm.indexLookupRange.value" : "dblm.indexLookupPrefix.value");
    if (is_range) {
        if (flat_native_parse_expr(ctx, args[3], &second) != 0 ||
            (second.tag != VAL_STR_INLINE && second.tag != VAL_STR_REF) ||
            dblm_value_view(ctx, &second, &second_bytes, &second_len) != 0)
            return dblm_fail(ctx, "dblm.indexLookupRange.value");
    }
    if (argc >= (is_range ? 5 : 4) &&
        dblm_parse_nonnegative(ctx, args[is_range ? 4 : 3], FLAT_LIST_MAX_ELEMS, &limit) != 0)
        return dblm_fail(ctx, is_range ? "dblm.indexLookupRange.limit" : "dblm.indexLookupPrefix.limit");
    if (argc == expected_max &&
        dblm_parse_nonnegative(ctx, args[is_range ? 5 : 4], UINT32_MAX, &offset) != 0)
        return dblm_fail(ctx, is_range ? "dblm.indexLookupRange.offset" : "dblm.indexLookupPrefix.offset");
    memset(&state, 0, sizeof(state));
    state.ctx = ctx;
    state.limit = (int)limit;
    ctx->panic_detail[0] = 0;
    if (is_range) {
        if (flat_dblm_index_lookup_range(ctx->dblm, id, dblm_task_id(ctx), name, strlen(name),
                                         first_bytes, first_len, second_bytes, second_len,
                                         limit, offset, dblm_index_lookup_collect, &state, &found,
                                         ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
            free(state.items);
            return dblm_lmdb_fail(ctx, "dblm.indexLookupRange.failed", code);
        }
    } else {
        if (flat_dblm_index_lookup_prefix(ctx->dblm, id, dblm_task_id(ctx), name, strlen(name),
                                          first_bytes, first_len, limit, offset,
                                          dblm_index_lookup_collect, &state, &found,
                                          ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0) {
            for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
            free(state.items);
            return dblm_lmdb_fail(ctx, "dblm.indexLookupPrefix.failed", code);
        }
    }
    if (flat_list_build(ctx->coll, ctx->pool, state.items, state.count, &list_id) != 0) {
        for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
        free(state.items);
        return dblm_fail(ctx, "dblm.indexLookup.memory");
    }
    for (i = 0; i < state.count; ++i) flat_value_release(ctx->coll, ctx->pool, &state.items[i]);
    free(state.items);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, list_id);
}

int flat_native_dblm_index_lookup_prefix(FlatNativeCtx *ctx) {
    return dblm_native_index_lookup_string(ctx, 0);
}

int flat_native_dblm_index_lookup_range(FlatNativeCtx *ctx) {
    return dblm_native_index_lookup_string(ctx, 1);
}

int flat_native_dblm_index_list(FlatNativeCtx *ctx) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES];
    FlatValue items[FLAT_DBLM_MAX_INDEXES];
    char keys[4][FLAT_OBJ_KEY_MAX + 1] = {{0}};
    size_t count = 0, i;
    uint32_t list_id;
    uint32_t id;
    char buf[256], *args[1];
    int argc, code = 0;
    if (!ctx || !ctx->inner || !ctx->out || !ctx->io_status || !ctx->dblm || !ctx->coll || !ctx->pool)
        return dblm_fail(ctx, "dblm.context");
    if (dblm_split_args(ctx->inner, buf, sizeof(buf), args, 1, &argc) != 0 || argc != 1 ||
        dblm_parse_id(ctx, args[0], &id) != 0)
        return dblm_fail(ctx, "dblm.indexList.args");
    ctx->panic_detail[0] = 0;
    if (flat_dblm_index_list(ctx->dblm, id, dblm_task_id(ctx), defs, FLAT_DBLM_MAX_INDEXES, &count,
                             ctx->panic_detail, sizeof(ctx->panic_detail), &code) != 0)
        return dblm_lmdb_fail(ctx, "dblm.indexList.failed", code);
    snprintf(keys[0], sizeof(keys[0]), "name");
    snprintf(keys[1], sizeof(keys[1]), "path");
    snprintf(keys[2], sizeof(keys[2]), "unique");
    snprintf(keys[3], sizeof(keys[3]), "ready");
    for (i = 0; i < count; ++i) {
        FlatValue values[4], object;
        uint32_t object_id, path_ref;
        if (flat_value_set_str_inline(&values[0], defs[i].name, strlen(defs[i].name)) != 0)
            goto memory_fail;
        if (strlen(defs[i].path) <= FLAT_INLINE_STR_MAX) {
            if (flat_value_set_str_inline(&values[1], defs[i].path, strlen(defs[i].path)) != 0)
                goto memory_fail;
        } else {
            if (flat_pool_alloc_copy(ctx->pool, defs[i].path, strlen(defs[i].path), &path_ref) != 0 ||
                flat_value_set_str_ref(&values[1], path_ref) != 0)
                goto memory_fail;
        }
        if (flat_value_set_bool(&values[2], defs[i].unique) != 0 ||
            flat_value_set_bool(&values[3], defs[i].ready) != 0 ||
            flat_obj_build(ctx->coll, ctx->pool, (const char (*)[FLAT_OBJ_KEY_MAX + 1])keys,
                           values, 4, &object_id) != 0 ||
            flat_value_set_object(&object, object_id) != 0)
            goto memory_fail;
        flat_value_retain(ctx->coll, ctx->pool, &object);
        items[i] = object;
    }
    if (flat_list_build(ctx->coll, ctx->pool, items, (int)count, &list_id) != 0)
        goto memory_fail;
    for (i = 0; i < count; ++i) flat_value_release(ctx->coll, ctx->pool, &items[i]);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_list(ctx->out, list_id);
memory_fail:
    while (i > 0) { --i; flat_value_release(ctx->coll, ctx->pool, &items[i]); }
    return dblm_fail(ctx, "dblm.indexList.memory");
}
