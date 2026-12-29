#include "flat_number.h"
#include "flat_time.h"
#include "flat_date.h"
#include "flat_number.h"
#include "flat_native_mod.h"
#include "flat_clock_runtime.h"
#include "flat_native_util.h"
#include "flat_value.h"

#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int io_ok(FlatNativeCtx *ctx) {
    if (ctx->io_status) {
        *ctx->io_status = FLAT_IO_OK;
    }
    return 0;
}

static int date_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) {
        *ctx->io_status = FLAT_IO_ERR;
    }
    if (ctx && why) {
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    }
    return -1;
}

static int split_two_args(char *inner, char **left, char **right) {
    int depth = 0;
    char quote = 0;
    char *p;
    for (p = inner; *p; p++) {
        if (!quote && (*p == '\'' || *p == '"')) {
            quote = *p;
        } else if (quote && *p == quote) {
            quote = 0;
        } else if (!quote && (*p == '[' || *p == '(')) {
            depth++;
        } else if (!quote && (*p == ']' || *p == ')')) {
            if (depth > 0) {
                depth--;
            }
        } else if (!quote && depth == 0 && *p == ',') {
            *p = '\0';
            *left = flat_native_trim(inner);
            *right = flat_native_trim(p + 1);
            return 0;
        }
    }
    return -1;
}

static int string_from_value(const FlatValue *v, FlatStringPool *pool, char *buf, size_t buf_sz) {
    if (v->tag == VAL_STR_INLINE) {
        snprintf(buf, buf_sz, "%s", v->u.ins.bytes);
        return 0;
    }
    if (v->tag == VAL_STR_REF) {
        size_t len = 0;
        const uint8_t *bp = flat_pool_read(pool, v->u.ref_id, &len);
        if (!bp || len >= buf_sz) {
            return -1;
        }
        memcpy(buf, bp, len);
        buf[len] = '\0';
        return 0;
    }
    return -1;
}

static char *string_dup_from_value(const FlatValue *v, FlatStringPool *pool) {
    const uint8_t *bytes = NULL;
    size_t len = 0;
    char *copy;
    if (!v) return NULL;
    if (v->tag == VAL_STR_INLINE) {
        bytes = (const uint8_t *)v->u.ins.bytes;
        len = strlen(v->u.ins.bytes);
    } else if (v->tag == VAL_STR_REF) {
        bytes = flat_pool_read(pool, v->u.ref_id, &len);
    }
    if (!bytes || len == SIZE_MAX) return NULL;
    copy = (char *)malloc(len + 1u);
    if (!copy) return NULL;
    memcpy(copy, bytes, len);
    copy[len] = '\0';
    return copy;
}

static int emit_string(FlatNativeCtx *ctx, const char *s) {
    size_t len = strlen(s);
    uint32_t id;
    if (!ctx->out) {
        return -1;
    }
    if (len == 0) {
        return flat_value_set_str_inline(ctx->out, "", 0);
    }
    if (len <= FLAT_INLINE_STR_MAX) {
        return flat_value_set_str_inline(ctx->out, s, len);
    }
    if (flat_pool_alloc_copy(ctx->pool, s, len, &id) != 0) {
        return -1;
    }
    return flat_value_set_str_ref(ctx->out, id);
}

static int string_from_inner(FlatNativeCtx *ctx, char *token, size_t token_size) {
    FlatValue src;
    char inner_buf[4096];
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, inner_buf, &src) != 0) {
        return -1;
    }
    return string_from_value(&src, ctx->pool, token, token_size);
}

int flat_native_date_format(FlatNativeCtx *ctx) {
    char inner_buf[4096];
    char *a;
    char *b = NULL;
    FlatValue src;
    int64_t sec;
    char out[512];
    FlatDateRunState *st = (ctx ? ctx->date : NULL);

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.format");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (split_two_args(inner_buf, &a, &b) != 0) {
        a = flat_native_trim(inner_buf);
        b = NULL;
    }
    memset(&src, 0, sizeof src);
    if (flat_native_parse_rhs(ctx, a, &src) != 0) {
        return date_fail(ctx, "date.format.args");
    }
    if (flat_date_value_to_utc_sec(&src, ctx->pool, &sec, st) != 0) {
        flat_native_parse_rhs_release(ctx, &src);
        return date_fail(ctx, "date.format.src");
    }
    {
        const char *pattern = "YYYY-MM-DD";
        char fmtbuf[256];

        if (b) {
            FlatValue vf;
            if (flat_native_parse_expr(ctx, b, &vf) != 0 ||
                string_from_value(&vf, ctx->pool, fmtbuf, sizeof fmtbuf) != 0) {
                flat_native_parse_rhs_release(ctx, &src);
                return date_fail(ctx, "date.format.fmt");
            }
            pattern = fmtbuf;
        }
        if (flat_date_format(sec, pattern, out, sizeof out, st) != 0) {
            flat_native_parse_rhs_release(ctx, &src);
            return date_fail(ctx, "date.format.fmt");
        }
    }
    flat_native_parse_rhs_release(ctx, &src);
    return emit_string(ctx, out);
}

int flat_native_date_parse_auto(FlatNativeCtx *ctx) {
    char inner_buf[4096];
    FlatValue v;
    int64_t sec;
    FlatDateRunState *st = (ctx ? ctx->date : NULL);

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.parse_auto");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &v) != 0) {
        return date_fail(ctx, "date.parse_auto.args");
    }
    if (v.tag == VAL_NUMBER) {
        if (flat_date_value_to_utc_sec(&v, ctx->pool, &sec, st) != 0) {
            return date_fail(ctx, "date.parse_auto");
        }
        return flat_value_set_number(ctx->out, (double)sec);
    }
    if (v.tag == VAL_STR_INLINE || v.tag == VAL_STR_REF) {
        char token[512];
        if (string_from_value(&v, ctx->pool, token, sizeof token) != 0) {
            return date_fail(ctx, "date.parse_auto.args");
        }
        if (flat_date_parse_auto(flat_native_trim(token), &sec, st) != 0) {
            return date_fail(ctx, "date.parse_auto");
        }
        return flat_value_set_number(ctx->out, (double)sec);
    }
    return date_fail(ctx, "date.parse_auto.type");
}

int flat_native_date_parse(FlatNativeCtx *ctx) {
    char inner_buf[4096];
    char *s;
    char *fmt;
    char stok[512];
    char ftok[256];
    int64_t sec;
    FlatDateRunState *st = (ctx ? ctx->date : NULL);

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.parse");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (split_two_args(inner_buf, &s, &fmt) != 0) {
        return date_fail(ctx, "date.parse.args");
    }
    {
        FlatValue vs;
        memset(&vs, 0, sizeof vs);
        if (flat_native_parse_rhs(ctx, s, &vs) != 0 ||
            string_from_value(&vs, ctx->pool, stok, sizeof stok) != 0) {
            flat_native_parse_rhs_release(ctx, &vs);
            return date_fail(ctx, "date.parse.args");
        }
        {
            FlatValue vf;
            if (flat_native_parse_expr(ctx, fmt, &vf) != 0 ||
                string_from_value(&vf, ctx->pool, ftok, sizeof ftok) != 0) {
                flat_native_parse_rhs_release(ctx, &vs);
                return date_fail(ctx, "date.parse.fmt");
            }
        }
        flat_native_parse_rhs_release(ctx, &vs);
    }
    if (ftok[0] == '\0') {
        return date_fail(ctx, "date.parse.empty");
    }
    if (flat_date_parse_strict(stok, ftok, &sec, st) != 0) {
        return date_fail(ctx, "date.parse");
    }
    return flat_value_set_number(ctx->out, (double)sec);
}

int flat_native_date_now(FlatNativeCtx *ctx) {
    FlatDateRunState *st = (ctx ? ctx->date : NULL);
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.now");
    }
    io_ok(ctx);
    return flat_value_set_number(ctx->out, (double)flat_date_now_sec(st));
}

int flat_native_date_today(FlatNativeCtx *ctx) {
    char out[32];
    FlatDateRunState *st = (ctx ? ctx->date : NULL);
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.today");
    }
    io_ok(ctx);
    if (flat_date_today_string(out, sizeof out, st) != 0) {
        return date_fail(ctx, "date.today");
    }
    return emit_string(ctx, out);
}

int flat_native_date_add(FlatNativeCtx *ctx) {
    char *inner_buf = NULL;
    char *base;
    char *mod;
    FlatValue vb;
    int64_t sec;
    char out[64];
    FlatDateRunState *st = (ctx ? ctx->date : NULL);
    int rc = -1;

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.add");
    }
    io_ok(ctx);
    {
        const char *inner = ctx->inner ? ctx->inner : "";
        size_t len = strlen(inner);
        if (len == SIZE_MAX) return date_fail(ctx, "date.add.args");
        inner_buf = (char *)malloc(len + 1u);
        if (!inner_buf) return date_fail(ctx, "date.add.args");
        memcpy(inner_buf, inner, len + 1u);
    }
    if (split_two_args(inner_buf, &base, &mod) != 0) {
        date_fail(ctx, "date.add.args");
        goto done;
    }
    memset(&vb, 0, sizeof vb);
    if (flat_native_parse_rhs(ctx, base, &vb) != 0) {
        date_fail(ctx, "date.add.args");
        goto done;
    }
    if (flat_date_value_to_utc_sec(&vb, ctx->pool, &sec, st) != 0) {
        flat_native_parse_rhs_release(ctx, &vb);
        date_fail(ctx, "date.add.base");
        goto done;
    }
    {
        FlatValue vm;
        char *modtok;
        if (flat_native_parse_expr(ctx, mod, &vm) != 0) {
            flat_native_parse_rhs_release(ctx, &vb);
            date_fail(ctx, "date.add.mod");
            goto done;
        }
        modtok = string_dup_from_value(&vm, ctx->pool);
        if (!modtok || flat_date_add_modifier(sec, modtok, &sec) != 0) {
            free(modtok);
            flat_native_parse_rhs_release(ctx, &vb);
            date_fail(ctx, "date.add.mod");
            goto done;
        }
        free(modtok);
    }
    flat_native_parse_rhs_release(ctx, &vb);
    if (vb.tag == VAL_NUMBER) {
        rc = flat_value_set_number(ctx->out, (double)sec);
        goto done;
    }
    if (flat_date_iso_z_from_sec(sec, out, sizeof out) != 0) {
        date_fail(ctx, "date.add");
        goto done;
    }
    rc = emit_string(ctx, out);

done:
    free(inner_buf);
    return rc;
}

int flat_native_date_cmp(FlatNativeCtx *ctx) {
    char inner_buf[4096];
    char *a;
    char *b;
    FlatValue va;
    FlatValue vb;
    int64_t sa;
    int64_t sb;
    FlatDateRunState *st = (ctx ? ctx->date : NULL);

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.cmp");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (split_two_args(inner_buf, &a, &b) != 0) {
        return date_fail(ctx, "date.cmp.args");
    }
    memset(&va, 0, sizeof va);
    memset(&vb, 0, sizeof vb);
    if (flat_native_parse_rhs(ctx, a, &va) != 0) {
        return date_fail(ctx, "date.cmp.args");
    }
    if (flat_native_parse_rhs(ctx, b, &vb) != 0) {
        flat_native_parse_rhs_release(ctx, &va);
        return date_fail(ctx, "date.cmp.args");
    }
    if (flat_date_value_to_utc_sec(&va, ctx->pool, &sa, st) != 0 ||
        flat_date_value_to_utc_sec(&vb, ctx->pool, &sb, st) != 0) {
        flat_native_parse_rhs_release(ctx, &va);
        flat_native_parse_rhs_release(ctx, &vb);
        return date_fail(ctx, "date.cmp.src");
    }
    flat_native_parse_rhs_release(ctx, &va);
    flat_native_parse_rhs_release(ctx, &vb);
    if (sa < sb) {
        return flat_value_set_number(ctx->out, -1.0);
    }
    if (sa > sb) {
        return flat_value_set_number(ctx->out, 1.0);
    }
    return flat_value_set_number(ctx->out, 0.0);
}

int flat_native_date_to_seconds(FlatNativeCtx *ctx) {
    FlatValue v;
    char inner_buf[4096];
    int64_t sec;
    FlatDateRunState *st = (ctx ? ctx->date : NULL);

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.to_seconds");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &v) != 0) {
        return date_fail(ctx, "date.to_seconds.args");
    }
    if (flat_date_value_to_utc_sec(&v, ctx->pool, &sec, st) != 0) {
        return date_fail(ctx, "date.to_seconds");
    }
    return flat_value_set_number(ctx->out, (double)sec);
}

int flat_native_date_from_seconds(FlatNativeCtx *ctx) {
    FlatValue v;
    char inner_buf[4096];
    char out[64];
    int64_t sec;

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.from_seconds");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &v) != 0 || v.tag != VAL_NUMBER) {
        return date_fail(ctx, "date.from_seconds.args");
    }
    sec = (int64_t)flat_number_as_f64(&v);
    if (flat_date_iso_z_from_sec(sec, out, sizeof out) != 0) {
        return date_fail(ctx, "date.from_seconds");
    }
    return emit_string(ctx, out);
}

int flat_native_date_to_ms(FlatNativeCtx *ctx) {
    if (flat_native_date_to_seconds(ctx) != 0) {
        if (ctx && ctx->panic_detail[0] != '\0') {
            /* remap to_seconds.* → to_ms.* when detail is ours */
            if (strncmp(ctx->panic_detail, "date.to_seconds", 15) == 0) {
                char rest[48];
                snprintf(rest, sizeof rest, "%s", ctx->panic_detail + 15);
                snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "date.to_ms%s", rest);
            }
        }
        return -1;
    }
    if (ctx->out->tag == VAL_NUMBER) {
        double d = flat_number_as_f64(ctx->out) * 1000.0;
        flat_value_set_number(ctx->out, d);
    }
    return 0;
}

int flat_native_date_from_ms(FlatNativeCtx *ctx) {
    FlatValue v;
    char inner_buf[4096];
    char out[64];
    int64_t sec;
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.from_ms");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &v) != 0 || v.tag != VAL_NUMBER) {
        return date_fail(ctx, "date.from_ms.args");
    }
    sec = (int64_t)(flat_number_as_f64(&v) / 1000.0);
    if (flat_date_iso_z_from_sec(sec, out, sizeof out) != 0) {
        return date_fail(ctx, "date.from_ms");
    }
    return emit_string(ctx, out);
}

int flat_native_date_time_to_sec(FlatNativeCtx *ctx) {
    char token[64];
    int sec;
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.time_to_sec");
    }
    io_ok(ctx);
    if (string_from_inner(ctx, token, sizeof token) != 0) {
        return date_fail(ctx, "date.time_to_sec.type");
    }
    if (flat_date_time_to_sec(flat_native_trim(token), &sec) != 0) {
        return date_fail(ctx, "date.time_to_sec");
    }
    return flat_value_set_number(ctx->out, (double)sec);
}

int flat_native_date_sec_to_time(FlatNativeCtx *ctx) {
    FlatValue v;
    char inner_buf[4096];
    char out[16];
    int sec;

    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "date.sec_to_time");
    }
    io_ok(ctx);
    snprintf(inner_buf, sizeof inner_buf, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_parse_expr(ctx, flat_native_trim(inner_buf), &v) != 0 || v.tag != VAL_NUMBER) {
        return date_fail(ctx, "date.sec_to_time.args");
    }
    sec = (int)flat_number_as_f64(&v);
    if (flat_date_sec_to_time(sec, out, sizeof out) != 0) {
        return date_fail(ctx, "date.sec_to_time.range");
    }
    return emit_string(ctx, out);
}

int flat_native_date_run_offset(FlatNativeCtx *ctx) {
    char token[64];
    FlatDateRunState *st = (ctx ? ctx->date : NULL);
    if (!ctx || !ctx->io_status || !st) {
        return date_fail(ctx, "date.run_offset");
    }
    io_ok(ctx);
    if (string_from_inner(ctx, token, sizeof token) != 0) {
        return date_fail(ctx, "date.run_offset.type");
    }
    flat_native_trim(token);
    if (token[0] == '\0' || strcmp(token, "Z") == 0 || strcmp(token, "+00:00") == 0) {
        st->run_offset_min = 0;
        st->has_run_offset = 0;
        return 0;
    }
    if (flat_date_parse_offset_hhmm(token, &st->run_offset_min) != 0) {
        return date_fail(ctx, "date.run_offset");
    }
    st->has_run_offset = 1;
    return 0;
}

int flat_native_str_to_date(FlatNativeCtx *ctx) {
    char token[512];
    char out[32];
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "str.to_date");
    }
    io_ok(ctx);
    if (string_from_inner(ctx, token, sizeof token) != 0) {
        return date_fail(ctx, "str.to_date.type");
    }
    if (flat_date_str_to_date(flat_native_trim(token), out, sizeof out) != 0) {
        return date_fail(ctx, "str.to_date");
    }
    return emit_string(ctx, out);
}

int flat_native_str_to_time(FlatNativeCtx *ctx) {
    char token[512];
    char out[32];
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "str.to_time");
    }
    io_ok(ctx);
    if (string_from_inner(ctx, token, sizeof token) != 0) {
        return date_fail(ctx, "str.to_time.type");
    }
    if (flat_date_str_to_time(flat_native_trim(token), out, sizeof out) != 0) {
        return date_fail(ctx, "str.to_time");
    }
    return emit_string(ctx, out);
}

int flat_native_str_to_datetime(FlatNativeCtx *ctx) {
    char token[512];
    char out[64];
    if (!ctx->out || !ctx->io_status) {
        return date_fail(ctx, "str.to_datetime");
    }
    io_ok(ctx);
    if (string_from_inner(ctx, token, sizeof token) != 0) {
        return date_fail(ctx, "str.to_datetime.type");
    }
    if (flat_date_str_to_datetime(flat_native_trim(token), out, sizeof out) != 0) {
        return date_fail(ctx, "str.to_datetime");
    }
    return emit_string(ctx, out);
}


/* Monotonic performance clock. Values are elapsed units from an unspecified
 * origin; callers should compare differences, never interpret them as dates. */
static int clock_sw_fail(FlatNativeCtx *ctx, const char *why) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && why) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", why);
    return -1;
}

int flat_native_clock_now(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->out || !ctx->io_status) {
        return clock_sw_fail(ctx, "clock.now");
    }
    io_ok(ctx);
    return flat_value_set_number(ctx->out, flat_time_monotonic_ms());
}

int flat_native_clock_now_us(FlatNativeCtx *ctx) {
    if (!ctx || !ctx->out || !ctx->io_status) {
        return clock_sw_fail(ctx, "clock.now_us");
    }
    io_ok(ctx);
    return flat_value_set_number(ctx->out, flat_time_monotonic_ms() * 1000.0);
}

/* Stopwatch resources share the VM's monotonic clock and are owned by one VM run. */
int flat_clock_stopwatch_live(const FlatClockRuntime *rt, uint32_t id) {
    return rt && rt->sw && id >= 1u && id < rt->sw_capacity && rt->sw[id].live;
}

void flat_clock_runtime_destroy(FlatClockRuntime *rt) {
    uint32_t i;
    if (!rt) return;
    if (rt->sw) {
        for (i = 0; i < rt->sw_capacity; ++i) {
            free(rt->sw[i].laps);
            rt->sw[i].laps = NULL;
        }
    }
    free(rt->sw);
    rt->sw = NULL;
    rt->sw_capacity = 0;
}

static int clock_sw_reserve_slots(FlatClockRuntime *rt, uint32_t needed) {
    uint32_t cap;
    FlatClockStopwatch *sw;
    if (!rt) return -1;
    if (needed <= rt->sw_capacity) return 0;
    cap = rt->sw_capacity ? rt->sw_capacity : FLAT_CLOCK_INITIAL_STOPWATCH_CAPACITY;
    while (cap < needed) {
        if (cap > UINT32_MAX / 2u) {
            cap = UINT32_MAX;
            break;
        }
        cap *= 2u;
    }
    if (cap < needed) return -1;
#if SIZE_MAX <= UINT32_MAX
    if ((size_t)cap > SIZE_MAX / sizeof(*sw)) return -1;
#endif
    sw = (FlatClockStopwatch *)realloc(rt->sw, (size_t)cap * sizeof(*sw));
    if (!sw) return -1;
    memset(sw + rt->sw_capacity, 0, (size_t)(cap - rt->sw_capacity) * sizeof(*sw));
    rt->sw = sw;
    rt->sw_capacity = cap;
    return 0;
}

static int clock_sw_reserve_laps(FlatClockStopwatch *sw, uint32_t needed) {
    uint32_t cap;
    double *laps;
    if (!sw) return -1;
    if (needed <= sw->lap_capacity) return 0;
    cap = sw->lap_capacity ? sw->lap_capacity : FLAT_CLOCK_INITIAL_LAP_CAPACITY;
    while (cap < needed) {
        if (cap > UINT32_MAX / 2u) {
            cap = UINT32_MAX;
            break;
        }
        cap *= 2u;
    }
    if (cap < needed) return -1;
#if SIZE_MAX <= UINT32_MAX
    if ((size_t)cap > SIZE_MAX / sizeof(*laps)) return -1;
#endif
    laps = (double *)realloc(sw->laps, (size_t)cap * sizeof(*laps));
    if (!laps) return -1;
    sw->laps = laps;
    sw->lap_capacity = cap;
    return 0;
}

static void clock_sw_release(FlatClockStopwatch *sw) {
    if (!sw) return;
    free(sw->laps);
    memset(sw, 0, sizeof(*sw));
}

static int clock_sw_out_num(FlatNativeCtx *ctx, double n) {
    if (!ctx || !ctx->out || !ctx->io_status) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, n);
}

static int clock_sw_out_bool(FlatNativeCtx *ctx, int b) {
    if (!ctx || !ctx->out || !ctx->io_status) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, b);
}

static int clock_sw_parse_num(FlatNativeCtx *ctx, const char *expr, double *out) {
    FlatValue v;
    if (!ctx || !expr || !out || flat_native_parse_expr(ctx, expr, &v) != 0 || v.tag != VAL_NUMBER) return -1;
    *out = flat_number_as_f64(&v);
    return 0;
}

static int clock_sw_args(FlatNativeCtx *ctx, double *a, double *b, int need_two) {
    char buf[512], *comma;
    double x, y = 0;
    if (!ctx || !ctx->inner) return -1;
    snprintf(buf, sizeof buf, "%s", ctx->inner);
    comma = strchr(buf, ',');
    if (need_two) {
        if (!comma) return -1;
        *comma++ = '\0';
        if (strchr(comma, ',')) return -1;
    } else if (comma) return -1;
    if (clock_sw_parse_num(ctx, flat_native_trim(buf), &x) != 0) return -1;
    if (need_two && clock_sw_parse_num(ctx, flat_native_trim(comma), &y) != 0) return -1;
    *a = x; if (b) *b = y;
    return 0;
}

static int clock_sw_resolve(FlatNativeCtx *ctx, uint32_t *id) {
    double n;
    if (clock_sw_args(ctx, &n, NULL, 0) != 0 || n < 1.0 ||
        n >= (double)UINT32_MAX || floor(n) != n) return -1;
    *id = (uint32_t)n;
    return flat_clock_stopwatch_live(ctx->clock, *id) ? 0 : -1;
}

static double clock_sw_elapsed_at(const FlatClockStopwatch *sw, double now) {
    return sw->accumulated_ms + (sw->running ? now - sw->started_ms : 0.0);
}

int flat_native_clock_create(FlatNativeCtx *ctx) {
    uint32_t i;
    FlatClockRuntime *rt;
    if (!ctx || !ctx->clock) return clock_sw_fail(ctx, "clock.create");
    rt = ctx->clock;
    for (;;) {
        for (i = 1; i < rt->sw_capacity; ++i) {
            if (!rt->sw[i].live) {
                memset(&rt->sw[i], 0, sizeof rt->sw[i]);
                rt->sw[i].live = 1;
                return clock_sw_out_num(ctx, (double)i);
            }
        }
        if (rt->sw_capacity == UINT32_MAX) return clock_sw_fail(ctx, "clock.create.limit");
        {
            uint32_t needed = rt->sw_capacity ? rt->sw_capacity + 1u : FLAT_CLOCK_INITIAL_STOPWATCH_CAPACITY;
            if (clock_sw_reserve_slots(rt, needed) != 0) return clock_sw_fail(ctx, "clock.create.alloc");
        }
    }
}

int flat_native_clock_start(FlatNativeCtx *ctx) {
    uint32_t id; FlatClockStopwatch *sw;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.start.id");
    sw = &ctx->clock->sw[id];
    if (!sw->running) { sw->started_ms = flat_time_monotonic_ms(); sw->running = 1; }
    *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_clock_stop(FlatNativeCtx *ctx) {
    uint32_t id; FlatClockStopwatch *sw; double now;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.stop.id");
    sw = &ctx->clock->sw[id];
    if (sw->running) { now = flat_time_monotonic_ms(); sw->accumulated_ms += now - sw->started_ms; sw->running = 0; }
    *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_clock_reset(FlatNativeCtx *ctx) {
    uint32_t id;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.reset.id");
    clock_sw_release(&ctx->clock->sw[id]); ctx->clock->sw[id].live = 1;
    *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_clock_elapsed(FlatNativeCtx *ctx) {
    uint32_t id;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.elapsed.id");
    return clock_sw_out_num(ctx, clock_sw_elapsed_at(&ctx->clock->sw[id], flat_time_monotonic_ms()));
}

int flat_native_clock_running(FlatNativeCtx *ctx) {
    uint32_t id;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.running.id");
    return clock_sw_out_bool(ctx, ctx->clock->sw[id].running);
}

int flat_native_clock_lap(FlatNativeCtx *ctx) {
    uint32_t id; FlatClockStopwatch *sw; double total, lap;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.lap.id");
    sw = &ctx->clock->sw[id];
    if (!sw->running) return clock_sw_fail(ctx, "clock.lap.stopped");
    if (sw->lap_count == UINT32_MAX) return clock_sw_fail(ctx, "clock.lap.limit");
    if (clock_sw_reserve_laps(sw, sw->lap_count + 1u) != 0) return clock_sw_fail(ctx, "clock.lap.alloc");
    total = clock_sw_elapsed_at(sw, flat_time_monotonic_ms());
    lap = total - sw->last_lap_ms;
    sw->last_lap_ms = total;
    sw->laps[sw->lap_count++] = total;
    return clock_sw_out_num(ctx, lap);
}

int flat_native_clock_lap_count(FlatNativeCtx *ctx) {
    uint32_t id;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.lapCount.id");
    return clock_sw_out_num(ctx, (double)ctx->clock->sw[id].lap_count);
}

int flat_native_clock_lap_last(FlatNativeCtx *ctx) {
    uint32_t id; FlatClockStopwatch *sw; double total;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.lapLast.id");
    sw = &ctx->clock->sw[id];
    if (!sw->lap_count) return clock_sw_fail(ctx, "clock.lapLast.empty");
    total = sw->laps[sw->lap_count - 1u];
    return clock_sw_out_num(ctx, total - (sw->lap_count > 1u ? sw->laps[sw->lap_count - 2u] : 0.0));
}

int flat_native_clock_lap_get(FlatNativeCtx *ctx) {
    double did, dindex; uint32_t id, index;
    if (clock_sw_args(ctx, &did, &dindex, 1) != 0 || did < 1.0 || did >= (double)UINT32_MAX ||
        floor(did) != did || dindex < 0.0 || dindex >= (double)UINT32_MAX || floor(dindex) != dindex)
        return clock_sw_fail(ctx, "clock.lapGet.arg");
    id = (uint32_t)did; index = (uint32_t)dindex;
    if (!flat_clock_stopwatch_live(ctx->clock, id)) return clock_sw_fail(ctx, "clock.lapGet.id");
    if (index >= ctx->clock->sw[id].lap_count) return clock_sw_fail(ctx, "clock.lapGet.index");
    return clock_sw_out_num(ctx, ctx->clock->sw[id].laps[index]);
}

int flat_native_clock_lap_clear(FlatNativeCtx *ctx) {
    uint32_t id; FlatClockStopwatch *sw;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.lapClear.id");
    sw = &ctx->clock->sw[id];
    free(sw->laps); sw->laps = NULL; sw->lap_count = 0; sw->lap_capacity = 0;
    sw->last_lap_ms = clock_sw_elapsed_at(sw, flat_time_monotonic_ms());
    *ctx->io_status = FLAT_IO_OK; return 0;
}

int flat_native_clock_close(FlatNativeCtx *ctx) {
    uint32_t id;
    if (clock_sw_resolve(ctx, &id) != 0) return clock_sw_fail(ctx, "clock.close.id");
    clock_sw_release(&ctx->clock->sw[id]);
    *ctx->io_status = FLAT_IO_OK; return 0;
}
