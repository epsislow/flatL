#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_value.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)

typedef struct ProcEnvEntry {
    char *name;
    char *value;
    struct ProcEnvEntry *next;
} ProcEnvEntry;

typedef struct ProcConfig {
    uint64_t id;
    char *executable;
    char **args;
    size_t argc;
    char *cwd;
    ProcEnvEntry *env;
    int stream_mode[3]; /* stdin, stdout, stderr: pipe=0, inherit=1, ignore=2 */
    struct ProcConfig *next;
} ProcConfig;

typedef struct ProcRegistry {
    void *owner;
    uint64_t next_id;
    ProcConfig *processes;
    struct ProcRegistry *next;
} ProcRegistry;

static pthread_mutex_t proc_registry_lock = PTHREAD_MUTEX_INITIALIZER;
static ProcRegistry *proc_registries;

static int proc_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static int proc_ok(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_OK;
    return 0;
}

static void proc_config_free(ProcConfig *p) {
    size_t i;
    ProcEnvEntry *e, *next;
    if (!p) return;
    free(p->executable);
    free(p->cwd);
    for (i = 0; i < p->argc; ++i) free(p->args[i]);
    free(p->args);
    for (e = p->env; e; e = next) {
        next = e->next;
        free(e->name);
        free(e->value);
        free(e);
    }
    free(p);
}

static void proc_registry_free(ProcRegistry *r) {
    ProcConfig *p, *next;
    if (!r) return;
    for (p = r->processes; p; p = next) {
        next = p->next;
        proc_config_free(p);
    }
    free(r);
}

void flat_native_proc_owner_destroy(void *owner) {
    ProcRegistry **link, *r;
    if (!owner) return;
    pthread_mutex_lock(&proc_registry_lock);
    for (link = &proc_registries; *link; link = &(*link)->next) {
        if ((*link)->owner == owner) {
            r = *link;
            *link = r->next;
            pthread_mutex_unlock(&proc_registry_lock);
            proc_registry_free(r);
            return;
        }
    }
    pthread_mutex_unlock(&proc_registry_lock);
}

static ProcRegistry *proc_registry_get(FlatNativeCtx *ctx, int create) {
    void *owner;
    ProcRegistry *r;
    if (!ctx) return NULL;
    owner = ctx->runtime_context ? (void *)ctx->runtime_context : (void *)ctx->pool;
    if (!owner) return NULL;
    for (r = proc_registries; r; r = r->next) if (r->owner == owner) return r;
    if (!create) return NULL;
    r = (ProcRegistry *)calloc(1, sizeof *r);
    if (!r) return NULL;
    r->owner = owner;
    r->next_id = 1;
    r->next = proc_registries;
    proc_registries = r;
    return r;
}

static int proc_value_string(FlatNativeCtx *ctx, const FlatValue *v, char **out) {
    const uint8_t *bytes;
    size_t len;
    if (!ctx || !v || !out) return -1;
    *out = NULL;
    if (v->tag == VAL_STR_INLINE) {
        bytes = (const uint8_t *)v->u.ins.bytes;
        len = v->u.ins.len;
    } else if (v->tag == VAL_STR_REF) {
        bytes = flat_pool_read(ctx->pool, v->u.ref_id, &len);
        if (!bytes) return -1;
    } else return -1;
    if (memchr(bytes, '\0', len)) return -1;
    *out = (char *)malloc(len + 1);
    if (!*out) return -1;
    memcpy(*out, bytes, len);
    (*out)[len] = '\0';
    return 0;
}

static int proc_split_args(char *buf, char **parts, int max_parts, int *count) {
    char *p, *start;
    int depth = 0, n = 0;
    char quote = 0;
    int escaped = 0;
    if (!buf || !parts || !count || max_parts <= 0) return -1;
    start = flat_native_trim(buf);
    if (!*start) { *count = 0; return 0; }
    parts[n++] = start;
    for (p = start; *p; ++p) {
        if (quote) {
            if (escaped) escaped = 0;
            else if (*p == '\\') escaped = 1;
            else if (*p == quote) quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '"') quote = *p;
        else if (*p == '(' || *p == '[' || *p == '{') depth++;
        else if (*p == ')' || *p == ']' || *p == '}') { if (--depth < 0) return -1; }
        else if (*p == ',' && depth == 0) {
            *p = '\0';
            if (n >= max_parts) return -1;
            start = flat_native_trim(p + 1);
            if (!*start) return -1;
            parts[n++] = start;
            p = start - 1;
        }
    }
    if (quote || depth) return -1;
    *count = n;
    return 0;
}

static int proc_parse_values(FlatNativeCtx *ctx, char *buf, FlatValue *values,
                             int max_values, int *count) {
    char *parts[8];
    int n = 0, i;
    if (proc_split_args(buf, parts, max_values, &n) != 0 || n > max_values) return -1;
    for (i = 0; i < n; ++i) {
        memset(&values[i], 0, sizeof values[i]);
        if (flat_native_parse_rhs(ctx, parts[i], &values[i]) != 0) {
            while (i-- > 0) flat_native_parse_rhs_release(ctx, &values[i]);
            return -1;
        }
    }
    *count = n;
    return 0;
}

static void proc_release_values(FlatNativeCtx *ctx, FlatValue *v, int n) {
    int i;
    for (i = 0; i < n; ++i) flat_native_parse_rhs_release(ctx, &v[i]);
}

static int proc_value_id(const FlatValue *v, uint64_t *id) {
    double n;
    if (!v || v->tag != VAL_NUMBER || !id) return -1;
    n = flat_number_as_f64(v);
    if (!(n >= 1.0) || n > 9007199254740991.0 || n != (double)(uint64_t)n) return -1;
    *id = (uint64_t)n;
    return 0;
}

static ProcConfig *proc_find(ProcRegistry *r, uint64_t id) {
    ProcConfig *p;
    for (p = r ? r->processes : NULL; p; p = p->next) if (p->id == id) return p;
    return NULL;
}

static ProcConfig *proc_config_new(void) {
    ProcConfig *p = (ProcConfig *)calloc(1, sizeof *p);
    if (p) p->stream_mode[0] = p->stream_mode[1] = p->stream_mode[2] = 1;
    return p;
}

static int proc_publish_id(FlatNativeCtx *ctx, ProcRegistry *r, ProcConfig *p) {
    if (!r || !p || r->next_id == 0 || r->next_id > 9007199254740991ULL) return proc_fail(ctx, "proc.id.exhausted");
    p->id = r->next_id++;
    p->next = r->processes;
    r->processes = p;
    proc_ok(ctx);
    return flat_value_set_number(ctx->out, (double)p->id);
}

static int proc_create_common(FlatNativeCtx *ctx, int clone) {
    char raw[FGIR_MAX_LINE];
    FlatValue v[1];
    int n = 0;
    uint64_t source_id = 0;
    ProcRegistry *r;
    ProcConfig *p = NULL, *src;
    size_t i;
    if (!ctx || !ctx->out || !ctx->inner) return proc_fail(ctx, "proc.create.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 1, &n) != 0 || n != (clone ? 1 : 0)) {
        if (n) proc_release_values(ctx, v, n);
        return proc_fail(ctx, clone ? "proc.clone.args" : "proc.create.args");
    }
    if (clone && proc_value_id(&v[0], &source_id) != 0) {
        proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.clone.id");
    }
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 1);
    if (!r) { pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.memory"); }
    if (clone) {
        src = proc_find(r, source_id);
        if (!src) { pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.process.unknown"); }
        p = proc_config_new();
        if (p && src->executable && !(p->executable = strdup(src->executable))) goto clone_memory;
        if (p && src->cwd && !(p->cwd = strdup(src->cwd))) goto clone_memory;
        if (p && src->argc) {
            p->args = (char **)calloc(src->argc, sizeof *p->args);
            if (!p->args) goto clone_memory;
            for (i = 0; i < src->argc; ++i) {
                p->args[i] = strdup(src->args[i]);
                if (!p->args[i]) goto clone_memory;
                p->argc++;
            }
        }
        if (p) {
            ProcEnvEntry **tail = &p->env, *e;
            for (e = src->env; e; e = e->next) {
                ProcEnvEntry *copy = (ProcEnvEntry *)calloc(1, sizeof *copy);
                if (!copy || !(copy->name = strdup(e->name)) ||
                    (e->value && !(copy->value = strdup(e->value)))) {
                    if (copy) { free(copy->name); free(copy->value); free(copy); }
                    goto clone_memory;
                }
                *tail = copy; tail = &copy->next;
            }
            memcpy(p->stream_mode, src->stream_mode, sizeof p->stream_mode);
        }
    } else p = proc_config_new();
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.memory"); }
    {
        int rc = proc_publish_id(ctx, r, p);
        pthread_mutex_unlock(&proc_registry_lock);
        proc_release_values(ctx, v, n);
        return rc;
    }
clone_memory:
    proc_config_free(p);
    pthread_mutex_unlock(&proc_registry_lock);
    proc_release_values(ctx, v, n);
    return proc_fail(ctx, "proc.memory");
}

int flat_native_proc_create(FlatNativeCtx *ctx) { return proc_create_common(ctx, 0); }
int flat_native_proc_clone(FlatNativeCtx *ctx) { return proc_create_common(ctx, 1); }

static int proc_set_string(FlatNativeCtx *ctx, const char *which) {
    char raw[FGIR_MAX_LINE];
    FlatValue v[2];
    int n = 0;
    uint64_t id;
    char *value = NULL;
    ProcRegistry *r;
    ProcConfig *p;
    char **target;
    if (!ctx || !ctx->inner || !ctx->out) return proc_fail(ctx, "proc.config.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 || proc_value_id(&v[0], &id) != 0 || proc_value_string(ctx, &v[1], &value) != 0 || !value[0]) {
        free(value); if (n) proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.config.args");
    }
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0); p = proc_find(r, id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); free(value); proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.process.unknown"); }
    if (which[0] == 'e') target = &p->executable; else target = &p->cwd;
    free(*target); *target = value;
    pthread_mutex_unlock(&proc_registry_lock);
    proc_release_values(ctx, v, n);
    proc_ok(ctx); return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_set_executable(FlatNativeCtx *ctx) { return proc_set_string(ctx, "executable"); }
int flat_native_proc_set_cwd(FlatNativeCtx *ctx) { return proc_set_string(ctx, "cwd"); }

int flat_native_proc_set_args(FlatNativeCtx *ctx) {
    char raw[FGIR_MAX_LINE];
    FlatValue v[2], item;
    int n = 0, len = 0, i;
    uint64_t id;
    char **args = NULL;
    ProcRegistry *r; ProcConfig *p;
    if (!ctx || !ctx->inner || !ctx->out) return proc_fail(ctx, "proc.setArgs.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 || proc_value_id(&v[0], &id) != 0 ||
        v[1].tag != VAL_LIST || flat_list_len(ctx->coll, v[1].u.coll_id, &len) != 0 || len < 0 || len > 65535) {
        if (n) proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.setArgs.args");
    }
    if (len) { args = (char **)calloc((size_t)len, sizeof *args); if (!args) { proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.memory"); } }
    for (i = 0; i < len; ++i) {
        memset(&item, 0, sizeof item);
        if (flat_list_get(ctx->coll, v[1].u.coll_id, i, &item) != 0 || proc_value_string(ctx, &item, &args[i]) != 0) {
            int j; for (j = 0; j <= i; ++j) free(args[j]); free(args); proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.setArgs.string-list-required");
        }
    }
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0); p = proc_find(r, id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); for (i=0;i<len;i++) free(args[i]); free(args); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.unknown"); }
    for (i = 0; i < (int)p->argc; ++i) free(p->args[i]);
    free(p->args); p->args = args; p->argc = (size_t)len;
    pthread_mutex_unlock(&proc_registry_lock);
    proc_release_values(ctx, v, n); proc_ok(ctx); return flat_value_set_bool(ctx->out, 1);
}

static int proc_set_env_common(FlatNativeCtx *ctx, int unset) {
    char raw[FGIR_MAX_LINE];
    FlatValue v[3];
    int n = 0;
    uint64_t id;
    char *name = NULL, *value = NULL;
    ProcRegistry *r; ProcConfig *p; ProcEnvEntry **link, *e;
    if (!ctx || !ctx->inner || !ctx->out) return proc_fail(ctx, "proc.env.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 3, &n) != 0 || n != (unset ? 2 : 3) || proc_value_id(&v[0], &id) != 0 ||
        proc_value_string(ctx, &v[1], &name) != 0 || !name[0] || strchr(name, '=')) {
        free(name); if (n) proc_release_values(ctx, v, n); return proc_fail(ctx, "proc.env.args");
    }
    if (!unset && (proc_value_string(ctx, &v[2], &value) != 0)) { free(name); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.env.value"); }
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0); p = proc_find(r, id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); free(name); free(value); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.unknown"); }
    for (link = &p->env; *link && strcmp((*link)->name, name) != 0; link = &(*link)->next) {}
    e = *link;
    if (e) {
        free(e->value);
        e->value = unset ? NULL : value;
        if (!unset) value = NULL;
    } else {
        e = (ProcEnvEntry *)calloc(1, sizeof *e);
        if (!e || !(e->name = strdup(name))) { free(e); pthread_mutex_unlock(&proc_registry_lock); free(name); free(value); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.memory"); }
        e->value = unset ? NULL : value;
        if (!unset) value = NULL;
        e->next = p->env; p->env = e;
    }
    pthread_mutex_unlock(&proc_registry_lock);
    free(name); free(value); proc_release_values(ctx,v,n); proc_ok(ctx); return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_set_env(FlatNativeCtx *ctx) { return proc_set_env_common(ctx, 0); }
int flat_native_proc_unset_env(FlatNativeCtx *ctx) { return proc_set_env_common(ctx, 1); }

static int proc_set_stream(FlatNativeCtx *ctx, int stream) {
    char raw[FGIR_MAX_LINE], *mode;
    FlatValue v[2]; int n = 0, m;
    uint64_t id;
    ProcRegistry *r; ProcConfig *p;
    if (!ctx || !ctx->inner || !ctx->out) return proc_fail(ctx, "proc.stream.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 || proc_value_id(&v[0], &id) != 0 || proc_value_string(ctx, &v[1], &mode) != 0) {
        if (n) proc_release_values(ctx,v,n);
        return proc_fail(ctx,"proc.stream.args");
    }
    if (strcmp(mode,"pipe")==0) m=0; else if (strcmp(mode,"inherit")==0) m=1; else if (strcmp(mode,"ignore")==0) m=2; else { free(mode); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.stream.mode"); }
    free(mode);
    pthread_mutex_lock(&proc_registry_lock); r=proc_registry_get(ctx,0); p=proc_find(r,id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.unknown"); }
    p->stream_mode[stream]=m;
    pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx,v,n); proc_ok(ctx); return flat_value_set_bool(ctx->out,1);
}
int flat_native_proc_set_stdin(FlatNativeCtx *ctx) { return proc_set_stream(ctx,0); }
int flat_native_proc_set_stdout(FlatNativeCtx *ctx) { return proc_set_stream(ctx,1); }
int flat_native_proc_set_stderr(FlatNativeCtx *ctx) { return proc_set_stream(ctx,2); }

#else
void flat_native_proc_owner_destroy(void *owner) { (void)owner; }
int flat_native_proc_create(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_clone(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_executable(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_args(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_cwd(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_env(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_unset_env(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_stdin(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_stdout(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_set_stderr(FlatNativeCtx *ctx) { (void)ctx; return -1; }
#endif
