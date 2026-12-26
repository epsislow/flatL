#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_number.h"
#include "flat_value.h"
#include "flat_runtime_event.h"
#include "flat_runtime.h"

#include <pthread.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)

typedef struct ProcEnvEntry {
    char *name;
    char *value;
    struct ProcEnvEntry *next;
} ProcEnvEntry;

typedef struct ProcRegistry ProcRegistry;
typedef struct ProcConfig {
    ProcRegistry *registry;
    uint64_t id;
    char *executable;
    char **args;
    size_t argc;
    char *cwd;
    ProcEnvEntry *env;
    int stream_mode[3]; /* stdin, stdout, stderr: pipe=0, inherit=1, ignore=2 */
    pid_t os_pid;
    int has_run;
    int starting;
    int wait_in_progress;
    int running;
    int start_failed;
    int closing;
    int exit_valid;
    int exit_code;
    int stream_fd[3]; /* parent side: stdin write, stdout/stderr read */
    unsigned int stream_users[3];
    int stream_closing[3];
    int stream_consumer[3]; /* stdout/stderr: 0 undecided, 1 proc.read, 2 event broker */
    FlatRuntime *event_runtime;
    pthread_t event_thread;
    int event_thread_started;
    int event_thread_done;
    int event_stop;
    int event_exit_published;
    uint64_t event_activity_id;
    uint64_t pipe_group_id;
    struct ProcConfig *next;
} ProcConfig;

typedef struct ProcPipeGroup {
    uint64_t id;
    uint64_t *members;
    size_t count;
    size_t capacity;
    int starting;
    int has_run;
    int start_failed;
    int closing;
    unsigned int waiters;
    int event_exit_published;
    struct ProcPipeGroup *next;
} ProcPipeGroup;

struct ProcRegistry {
    void *owner;
    uint64_t next_id;
    uint64_t next_pipe_id;
    ProcConfig *processes;
    ProcPipeGroup *pipe_groups;
    struct ProcRegistry *next;
};

static pthread_mutex_t proc_registry_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t proc_registry_cond = PTHREAD_COND_INITIALIZER;
static ProcRegistry *proc_registries;
static int proc_reap(ProcConfig *p, int block, int *done);
static uint64_t proc_monotonic_ms(void);
static void proc_pause_10ms(void);
static int proc_event_worker_start(FlatNativeCtx *ctx, ProcConfig *p);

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
    { int k; for (k = 0; k < 3; ++k) if (p->stream_fd[k] >= 0) close(p->stream_fd[k]); }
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
    ProcPipeGroup *g, *gnext;
    for (p = r->processes; p; p = next) {
        next = p->next;
        proc_config_free(p);
    }
    for (g = r->pipe_groups; g; g = gnext) {
        gnext = g->next;
        free(g->members);
        free(g);
    }
    free(r);
}

void flat_native_proc_owner_destroy(void *owner) {
    ProcRegistry **link, *r;
    if (!owner) return;
    pthread_mutex_lock(&proc_registry_lock);
    for (;;) {
        ProcConfig *scan;
        int closing = 0;
        for (link = &proc_registries; *link && (*link)->owner != owner; link = &(*link)->next) {}
        if (!*link) {
            pthread_mutex_unlock(&proc_registry_lock);
            return;
        }
        r = *link;
        for (scan = r->processes; scan; scan = scan->next)
            if (scan->closing) { closing = 1; break; }
        if (!closing) break;
        /* proc.close() is joining its monitor outside the registry lock. */
        pthread_cond_wait(&proc_registry_cond, &proc_registry_lock);
    }
    *link = r->next;
    {
        ProcConfig *p;
        for (p = r->processes; p; p = p->next) {
            p->event_stop = 1;
            if (p->running && p->os_pid > 0) kill(p->os_pid, SIGKILL);
        }
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        for (p = r->processes; p; p = p->next)
            if (p->event_thread_started) pthread_join(p->event_thread, NULL);
        for (p = r->processes; p; p = p->next) {
            if (p->running && p->os_pid > 0) {
                int st; while (waitpid(p->os_pid, &st, 0) < 0 && errno == EINTR) {}
                p->running = 0;
            }
        }
    }
    proc_registry_free(r);
}

/* Runtime shutdown participation uses the coordinator already owned by
 * FlatRuntime. DRAIN asks every live child to stop gracefully; CANCEL kills
 * children immediately and asks existing event monitors to leave. The poll
 * callback only confirms that children have been reaped and monitors have
 * finished; it does not introduce another thread or cleanup mechanism. */
int flat_native_proc_runtime_drain(void *runtime) {
    ProcRegistry *r;
    ProcConfig *p;
    int failed = 0;
    if (!runtime) return -1;
    pthread_mutex_lock(&proc_registry_lock);
    for (r = proc_registries; r && r->owner != runtime; r = r->next) {}
    if (!r) { pthread_mutex_unlock(&proc_registry_lock); return 0; }
    for (p = r->processes; p; p = p->next) {
        if (p->running && p->os_pid > 0 && kill(p->os_pid, SIGTERM) != 0 && errno != ESRCH)
            failed = 1;
    }
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    return failed ? -1 : 0;
}

int flat_native_proc_runtime_cancel(void *runtime) {
    ProcRegistry *r;
    ProcConfig *p;
    int failed = 0;
    if (!runtime) return -1;
    pthread_mutex_lock(&proc_registry_lock);
    for (r = proc_registries; r && r->owner != runtime; r = r->next) {}
    if (!r) { pthread_mutex_unlock(&proc_registry_lock); return 0; }
    for (p = r->processes; p; p = p->next) {
        p->event_stop = 1;
        if (p->running && p->os_pid > 0 && kill(p->os_pid, SIGKILL) != 0 && errno != ESRCH)
            failed = 1;
    }
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    return failed ? -1 : 0;
}

int flat_native_proc_runtime_poll(void *runtime) {
    ProcRegistry *r;
    ProcConfig *p;
    int pending = 0, failed = 0;
    if (!runtime) return -1;
    pthread_mutex_lock(&proc_registry_lock);
    for (r = proc_registries; r && r->owner != runtime; r = r->next) {}
    if (!r) { pthread_mutex_unlock(&proc_registry_lock); return 0; }
    for (p = r->processes; p; p = p->next) {
        int done = 0;
        if (p->starting) {
            pending = 1;
        } else if (p->running) {
            if (p->has_run && !p->wait_in_progress) {
                if (proc_reap(p, 0, &done) != 0) failed = 1;
            }
            if (p->running) pending = 1;
        }
        if (p->event_thread_started && !p->event_thread_done) pending = 1;
    }
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    return failed ? -1 : pending;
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
    r->next_pipe_id = 1;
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

static ProcConfig *proc_find_any(ProcRegistry *r, uint64_t id) {
    ProcConfig *p;
    for (p = r ? r->processes : NULL; p; p = p->next)
        if (p->id == id) return p;
    return NULL;
}

static ProcConfig *proc_find(ProcRegistry *r, uint64_t id) {
    ProcConfig *p = proc_find_any(r, id);
    return p && !p->closing ? p : NULL;
}

static ProcConfig *proc_config_new(void) {
    ProcConfig *p = (ProcConfig *)calloc(1, sizeof *p);
    if (p) { p->stream_mode[0] = p->stream_mode[1] = p->stream_mode[2] = 1; p->stream_fd[0] = p->stream_fd[1] = p->stream_fd[2] = -1; }
    return p;
}

static int proc_publish_id(FlatNativeCtx *ctx, ProcRegistry *r, ProcConfig *p) {
    if (!r || !p || r->next_id == 0 || r->next_id > 9007199254740991ULL) return proc_fail(ctx, "proc.id.exhausted");
    p->registry = r;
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
    if (p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); for (i=0;i<len;i++) free(args[i]); free(args); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.already-started"); }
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
    if (p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); free(name); free(value); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.already-started"); }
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
    if (p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx,v,n); return proc_fail(ctx,"proc.process.already-started"); }
    p->stream_mode[stream]=m;
    pthread_mutex_unlock(&proc_registry_lock); proc_release_values(ctx,v,n); proc_ok(ctx); return flat_value_set_bool(ctx->out,1);
}
int flat_native_proc_set_stdin(FlatNativeCtx *ctx) { return proc_set_stream(ctx,0); }
int flat_native_proc_set_stdout(FlatNativeCtx *ctx) { return proc_set_stream(ctx,1); }
int flat_native_proc_set_stderr(FlatNativeCtx *ctx) { return proc_set_stream(ctx,2); }



static ProcPipeGroup *proc_pipe_find(ProcRegistry *r, uint64_t id) {
    ProcPipeGroup *g;
    for (g = r ? r->pipe_groups : NULL; g; g = g->next) if (g->id == id) return g;
    return NULL;
}

static int proc_pipe_reserve(ProcPipeGroup *g, size_t additional) {
    uint64_t *next;
    size_t need, cap;
    if (!g || additional > 64 || g->count > 64 - additional) return -1;
    need = g->count + additional;
    if (need <= g->capacity) return 0;
    cap = g->capacity ? g->capacity : 4;
    while (cap < need) { cap *= 2; if (cap > 64) cap = 64; }
    next = (uint64_t *)realloc(g->members, cap * sizeof *next);
    if (!next) return -1;
    g->members = next; g->capacity = cap;
    return 0;
}

static int proc_pipe_append(ProcPipeGroup *g, uint64_t id) {
    if (proc_pipe_reserve(g, 1) != 0) return -1;
    g->members[g->count++] = id;
    return 0;
}

static int proc_pipe_parse_ids(FlatNativeCtx *ctx, uint64_t *ids, int max, int *count) {
    char raw[FGIR_MAX_LINE]; FlatValue vals[8]; int n = 0, i;
    if (!ctx || !ctx->inner || max > 8) return -1;
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, vals, max, &n) != 0 || n < 2) {
        if (n) proc_release_values(ctx, vals, n);
        return -1;
    }
    for (i = 0; i < n; ++i) {
        if (proc_value_id(&vals[i], &ids[i]) != 0) {
            proc_release_values(ctx, vals, n); return -1;
        }
    }
    proc_release_values(ctx, vals, n); *count = n; return 0;
}

int flat_native_proc_pipe_to(FlatNativeCtx *ctx) {
    uint64_t ids[8]; int n = 0, i; ProcRegistry *r; ProcPipeGroup *g = NULL; ProcConfig *p;
    if (!ctx || !ctx->out || proc_pipe_parse_ids(ctx, ids, 8, &n) != 0)
        return proc_fail(ctx, "proc.pipeTo.args");
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 1);
    if (!r) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.memory"); }
    for (i = 0; i < n; ++i) {
        int j;
        p = proc_find(r, ids[i]);
        if (!p) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.process.unknown"); }
        if (p->pipe_group_id || p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.process-unavailable"); }
        for (j = 0; j < i; ++j) if (ids[j] == ids[i]) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.duplicate-process"); }
    }
    if (!r->next_pipe_id || r->next_pipe_id > 9007199254740991ULL) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.id-exhausted"); }
    g = (ProcPipeGroup *)calloc(1, sizeof *g);
    if (!g) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.memory"); }
    g->id = r->next_pipe_id++;
    for (i = 0; i < n; ++i) {
        if (proc_pipe_append(g, ids[i]) != 0) { free(g->members); free(g); pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.memory"); }
    }
    g->next = r->pipe_groups; r->pipe_groups = g;
    for (i = 0; i < n; ++i) proc_find(r, ids[i])->pipe_group_id = g->id;
    pthread_mutex_unlock(&proc_registry_lock);
    proc_ok(ctx); return flat_value_set_number(ctx->out, (double)g->id);
}

int flat_native_proc_add_pipe_to(FlatNativeCtx *ctx) {
    uint64_t ids[8]; int n = 0, i; ProcRegistry *r; ProcPipeGroup *g; ProcConfig *p;
    if (!ctx || !ctx->out || proc_pipe_parse_ids(ctx, ids, 8, &n) != 0)
        return proc_fail(ctx, "proc.addPipeTo.args");
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0); g = r ? proc_pipe_find(r, ids[0]) : NULL;
    if (!g) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.unknown"); }
    if (g->closing || g->starting || g->has_run) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.already-started"); }
    if (g->count + (size_t)(n - 1) > 64) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.too-many-processes"); }
    for (i = 1; i < n; ++i) {
        int j;
        p = proc_find(r, ids[i]);
        if (!p) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.process.unknown"); }
        if (p->pipe_group_id || p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.process-unavailable"); }
        for (j = 1; j < i; ++j) if (ids[j] == ids[i]) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.duplicate-process"); }
    }
    if (proc_pipe_reserve(g, (size_t)(n - 1)) != 0) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.memory"); }
    for (i = 1; i < n; ++i) {
        g->members[g->count++] = ids[i];
        proc_find(r, ids[i])->pipe_group_id = g->id;
    }
    pthread_mutex_unlock(&proc_registry_lock); proc_ok(ctx); return flat_value_set_bool(ctx->out, 1);
}

static char *proc_env_lookup(char **envp, const char *name) {
    size_t n = strlen(name); int i;
    for (i = 0; envp && envp[i]; ++i) if (strncmp(envp[i], name, n) == 0 && envp[i][n] == '=') return envp[i] + n + 1;
    return NULL;
}

static char **proc_build_env(ProcConfig *p) {
    extern char **environ;
    size_t base = 0, overrides = 0, i, out = 0;
    char **envp;
    ProcEnvEntry *e;
    while (environ && environ[base]) base++;
    for (e = p->env; e; e = e->next) overrides++;
    envp = (char **)calloc(base + overrides + 1, sizeof(char *));
    if (!envp) return NULL;
    for (i = 0; i < base; ++i) {
        char *eq = strchr(environ[i], '='); size_t n = eq ? (size_t)(eq - environ[i]) : 0;
        int replaced = 0;
        for (e = p->env; e; e = e->next) if (strlen(e->name) == n && memcmp(e->name, environ[i], n) == 0) { replaced = 1; break; }
        if (!replaced && !(envp[out++] = strdup(environ[i]))) goto fail;
    }
    for (e = p->env; e; e = e->next) if (e->value) {
        size_t n = strlen(e->name) + strlen(e->value) + 2;
        envp[out] = (char *)malloc(n);
        if (!envp[out]) goto fail;
        snprintf(envp[out++], n, "%s=%s", e->name, e->value);
    }
    envp[out] = NULL;
    return envp;
fail:
    for (i = 0; i < out; ++i) free(envp[i]);
    free(envp); return NULL;
}

static void proc_free_envp(char **envp) { size_t i; if (!envp) return; for (i=0; envp[i]; ++i) free(envp[i]); free(envp); }

static void proc_close_pair(int f[2]) { if (f[0] >= 0) close(f[0]); if (f[1] >= 0) close(f[1]); f[0] = f[1] = -1; }
static int proc_make_pipe(int f[2]) {
    if (pipe(f) != 0) return -1;
    (void)fcntl(f[0], F_SETFD, FD_CLOEXEC); (void)fcntl(f[1], F_SETFD, FD_CLOEXEC);
    return 0;
}

static char **proc_exec_candidates(const char *exe, char **envp) {
    char *path, *cursor, *part;
    char **items;
    size_t count = 0, cap = 8, i;
    if (strchr(exe, '/')) {
        items = (char **)calloc(2, sizeof(char *));
        if (!items || !(items[0] = strdup(exe))) { free(items); return NULL; }
        return items;
    }
    path = proc_env_lookup(envp, "PATH");
    if (!path) path = "/bin:/usr/bin";
    cursor = strdup(path);
    if (!cursor) return NULL;
    items = (char **)calloc(cap, sizeof(char *));
    if (!items) { free(cursor); return NULL; }
    part = cursor;
    for (;;) {
        char *colon = strchr(part, ':');
        size_t dn, n;
        if (colon) *colon = '\0';
        dn = strlen(part); n = dn + strlen(exe) + 2;
        if (count + 2 > cap) {
            char **grown; cap *= 2; grown = (char **)realloc(items, cap * sizeof(char *));
            if (!grown) goto fail;
            items = grown;
        }
        items[count] = (char *)malloc(n);
        if (!items[count]) goto fail;
        snprintf(items[count], n, "%s%s%s", dn ? part : ".", dn ? "/" : "/", exe);
        count++;
        if (!colon) break;
        part = colon + 1;
    }
    free(cursor); items[count] = NULL; return items;
fail:
    free(cursor); for (i=0;i<count;i++) free(items[i]); free(items); return NULL;
}
static void proc_free_candidates(char **items) { size_t i; if(!items)return; for(i=0;items[i];i++)free(items[i]); free(items); }

static int proc_reap(ProcConfig *p, int block, int *done) {
    int st; pid_t rc;
    if (!p || !done) return -1;
    *done = p->exit_valid;
    if (p->exit_valid) return 0;
    if (p->wait_in_progress) { *done = 0; return 0; }
    if (!p->has_run || !p->running || p->os_pid <= 0) { *done = 0; return 0; }
    do { rc = waitpid(p->os_pid, &st, block ? 0 : WNOHANG); } while (rc < 0 && errno == EINTR);
    if (rc == 0) { *done = 0; return 0; }
    if (rc < 0) return -1;
    p->running = 0; p->exit_valid = 1;
    if (WIFEXITED(st)) p->exit_code = WEXITSTATUS(st);
    else if (WIFSIGNALED(st)) p->exit_code = 128 + WTERMSIG(st);
    else p->exit_code = 255;
    *done = 1; return 0;
}

/* WAIT overflow is bounded by the subscription queue.  During runtime
 * teardown, however, producers must stop waiting: no FlatL consumer is
 * guaranteed to drain those queues once CANCEL begins. */
static int proc_event_publish_wait(ProcConfig *process, FlatRuntime *runtime, uint64_t source_id,
                                   const char *kind, const char *name,
                                   const FlatValue *value,
                                   FlatCollectionPool *coll, FlatStringPool *pool) {
    int rc;
    if (!runtime) return -1;
    for (;;) {
        rc = flat_runtime_event_publish(runtime, source_id, kind, name, value,
                                        coll, pool, NULL);
        if (rc != -2) return rc;
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_RUNNING) return -1;
        if (process) {
            int stopping;
            pthread_mutex_lock(&proc_registry_lock);
            stopping = process->event_stop;
            pthread_mutex_unlock(&proc_registry_lock);
            if (stopping) return -1;
        }
        {
            struct timespec pause = {0, 10000000};
            nanosleep(&pause, NULL);
        }
    }
}

static int proc_event_publish_string(ProcConfig *process, FlatRuntime *runtime, uint64_t source_id,
                                     const char *kind, const char *name,
                                     const void *bytes, size_t length) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    uint32_t sid;
    int rc;
    if (!coll || !pool) { if (coll) flat_coll_destroy(coll); if (pool) flat_pool_destroy(pool); return -1; }
    memset(&value, 0, sizeof value);
    if (flat_pool_alloc_copy(pool, bytes, length, &sid) != 0 ||
        flat_value_set_str_ref(&value, sid) != 0) {
        flat_coll_destroy(coll); flat_pool_destroy(pool); return -1;
    }
    flat_value_retain(coll, pool, &value);
    rc = proc_event_publish_wait(process, runtime, source_id, kind, name, &value, coll, pool);
    flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll); flat_pool_destroy(pool);
    return rc;
}

static int proc_event_publish_number(ProcConfig *process, FlatRuntime *runtime, uint64_t source_id,
                                     const char *kind, const char *name, double number) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc;
    if (!coll || !pool) { if (coll) flat_coll_destroy(coll); if (pool) flat_pool_destroy(pool); return -1; }
    memset(&value, 0, sizeof value);
    flat_value_set_number(&value, number);
    rc = proc_event_publish_wait(process, runtime, source_id, kind, name, &value, coll, pool);
    flat_coll_destroy(coll); flat_pool_destroy(pool);
    return rc;
}

static int proc_event_publish_group_exit(ProcConfig *p) {
    ProcRegistry *r = p ? p->registry : NULL;
    ProcPipeGroup *g;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue *items = NULL, payload;
    uint64_t gid;
    size_t i, n;
    uint32_t list_id;
    int rc = -1;
    if (!r || !p->event_runtime || !p->pipe_group_id) return 0;
    pthread_mutex_lock(&proc_registry_lock);
    gid = p->pipe_group_id;
    for (g = r->pipe_groups; g && g->id != gid; g = g->next) {}
    if (!g || g->event_exit_published != 0) { pthread_mutex_unlock(&proc_registry_lock); return 0; }
    n = g->count;
    for (i = 0; i < n; ++i) {
        ProcConfig *member = proc_find_any(r, g->members[i]);
        if (member && member->has_run && !member->exit_valid) {
            pthread_mutex_unlock(&proc_registry_lock);
            return 0;
        }
    }
    g->event_exit_published = 1;
    items = (FlatValue *)calloc(n ? n : 1, sizeof(*items));
    if (!items) { pthread_mutex_unlock(&proc_registry_lock); return -1; }
    for (i = 0; i < n; ++i) {
        ProcConfig *member = proc_find_any(r, g->members[i]);
        if (member && member->has_run && member->exit_valid) flat_value_set_number(&items[i], (double)member->exit_code);
        else flat_value_set_null(&items[i]);
    }
    pthread_mutex_unlock(&proc_registry_lock);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!coll || !pool) goto done;
    memset(&payload, 0, sizeof payload);
    if (flat_list_build(coll, pool, items, (int)n, &list_id) != 0 ||
        flat_value_set_list(&payload, list_id) != 0) goto done;
    flat_value_retain(coll, pool, &payload);
    rc = proc_event_publish_wait(p, p->event_runtime, gid, "proc.pipe", "exit",
                                 &payload, coll, pool);
    flat_value_release(coll, pool, &payload);
done:
    free(items);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}

static void *proc_event_worker(void *arg) {
    ProcConfig *p = (ProcConfig *)arg;
    FlatRuntime *runtime = p->event_runtime;
    int exit_code = 0, publish_exit = 0;
    for (;;) {
        struct pollfd pfds[2];
        int streams[2] = {1, 2};
        int poll_streams[2] = {-1, -1};
        nfds_t nfds = 0;
        int should_stop = 0, done = 0, i;
        if (flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_CANCELLING) {
            ProcConfig *member;
            pthread_mutex_lock(&proc_registry_lock);
            for (member = p->registry ? p->registry->processes : NULL; member; member = member->next) {
                member->event_stop = 1;
                if (member->running && member->os_pid > 0) (void)kill(member->os_pid, SIGKILL);
            }
            pthread_cond_broadcast(&proc_registry_cond);
            pthread_mutex_unlock(&proc_registry_lock);
            break;
        }
        pthread_mutex_lock(&proc_registry_lock);
        if (p->event_stop) should_stop = 1;
        if (!should_stop && p->running && !p->exit_valid) {
            if (proc_reap(p, 0, &done) == 0 && done) {
                /* The event is emitted below after dropping the registry lock. */
            }
        }
        if (!should_stop && p->exit_valid && !p->event_exit_published) {
            p->event_exit_published = 1;
            exit_code = p->exit_code;
            publish_exit = 1;
        }
        if (!should_stop) {
            for (i = 0; i < 2; ++i) {
                int stream = streams[i];
                const char *event_name = stream == 1 ? "stdout" : "stderr";
                if (p->stream_fd[stream] >= 0 && p->stream_consumer[stream] == 0 &&
                    flat_runtime_event_count_subscriptions(runtime, p->id, "proc.proc", event_name) > 0)
                    p->stream_consumer[stream] = 2;
                if (p->stream_fd[stream] >= 0 && p->stream_consumer[stream] == 2 &&
                    !p->stream_closing[stream] && p->stream_users[stream] == 0) {
                    p->stream_users[stream] = 1;
                    pfds[nfds].fd = p->stream_fd[stream];
                    pfds[nfds].events = POLLIN | POLLHUP | POLLERR;
                    pfds[nfds].revents = 0;
                    poll_streams[nfds] = stream;
                    nfds++;
                }
            }
            if (p->exit_valid) {
                int event_stream_open = 0;
                for (i = 1; i <= 2; ++i)
                    if (p->stream_consumer[i] == 2 && p->stream_fd[i] >= 0) event_stream_open = 1;
                if (!event_stream_open) should_stop = 1;
            }
        }
        pthread_mutex_unlock(&proc_registry_lock);

        if (publish_exit) {
            (void)proc_event_publish_number(p, runtime, p->id, "proc.proc", "exit", (double)exit_code);
            (void)proc_event_publish_group_exit(p);
            publish_exit = 0;
        }
        if (should_stop) break;
        if (nfds == 0) {
            struct timespec pause = {0, 20000000};
            nanosleep(&pause, NULL);
            continue;
        }
        {
            int pr;
            do { pr = poll(pfds, nfds, 50); } while (pr < 0 && errno == EINTR);
            for (i = 0; i < (int)nfds; ++i) {
                int stream = poll_streams[i];
                if (stream < 0) continue;
                if (pfds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    uint8_t bytes[4096];
                    ssize_t got;
                    do { got = read(pfds[i].fd, bytes, sizeof bytes); } while (got < 0 && errno == EINTR);
                    if (got > 0) {
                        const char *event_name = stream == 1 ? "stdout" : "stderr";
                        int pub = proc_event_publish_string(p, runtime, p->id, "proc.proc", event_name, bytes, (size_t)got);
                        if (pub < 0) {
                            (void)proc_event_publish_string(p, runtime, p->id, "proc.proc", "error",
                                                            "event-publish-failed", 20);
                            if (p->pipe_group_id)
                                (void)proc_event_publish_string(p, runtime, p->pipe_group_id, "proc.pipe", "error",
                                                                "member-event-publish-failed", 27);
                        }
                    } else if (got == 0 || (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        pthread_mutex_lock(&proc_registry_lock);
                        if (p->stream_fd[stream] == pfds[i].fd && !p->stream_closing[stream]) {
                            close(p->stream_fd[stream]);
                            p->stream_fd[stream] = -1;
                        }
                        if (p->stream_users[stream]) p->stream_users[stream]--;
                        pthread_cond_broadcast(&proc_registry_cond);
                        pthread_mutex_unlock(&proc_registry_lock);
                        if (got < 0) {
                            (void)proc_event_publish_string(p, runtime, p->id, "proc.proc", "error",
                                                            "stream-read-failed", 18);
                            if (p->pipe_group_id)
                                (void)proc_event_publish_string(p, runtime, p->pipe_group_id, "proc.pipe", "error",
                                                                "member-stream-read-failed", 25);
                        }
                        continue;
                    }
                }
                pthread_mutex_lock(&proc_registry_lock);
                if (p->stream_users[stream]) p->stream_users[stream]--;
                pthread_cond_broadcast(&proc_registry_cond);
                pthread_mutex_unlock(&proc_registry_lock);
            }
        }
    }
    pthread_mutex_lock(&proc_registry_lock);
    p->event_thread_done = 1;
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    (void)flat_runtime_activity_release(runtime, p->event_activity_id);
    return NULL;
}

static int proc_event_worker_start(FlatNativeCtx *ctx, ProcConfig *p) {
    uint64_t activity_id = 0;
    FlatRuntime *runtime;
    int rc;
    if (!ctx || !p || !(runtime = ctx->runtime_context)) return 0;
    pthread_mutex_lock(&proc_registry_lock);
    if (p->event_thread_started) { pthread_mutex_unlock(&proc_registry_lock); return 0; }
    p->event_runtime = runtime;
    if (p->stream_fd[1] >= 0 && p->stream_consumer[1] == 0 &&
        flat_runtime_event_count_subscriptions(runtime, p->id, "proc.proc", "stdout") > 0)
        p->stream_consumer[1] = 2;
    if (p->stream_fd[2] >= 0 && p->stream_consumer[2] == 0 &&
        flat_runtime_event_count_subscriptions(runtime, p->id, "proc.proc", "stderr") > 0)
        p->stream_consumer[2] = 2;
    pthread_mutex_unlock(&proc_registry_lock);
    if (flat_runtime_activity_acquire(runtime, &activity_id) != 0) {
        pthread_mutex_lock(&proc_registry_lock);
        if (p->stream_consumer[1] == 2) p->stream_consumer[1] = 0;
        if (p->stream_consumer[2] == 2) p->stream_consumer[2] = 0;
        p->event_runtime = NULL;
        pthread_mutex_unlock(&proc_registry_lock);
        return -1;
    }
    pthread_mutex_lock(&proc_registry_lock);
    p->event_activity_id = activity_id;
    p->event_thread_done = 0;
    p->event_stop = 0;
    rc = pthread_create(&p->event_thread, NULL, proc_event_worker, p);
    if (rc == 0) p->event_thread_started = 1;
    else {
        if (p->stream_consumer[1] == 2) p->stream_consumer[1] = 0;
        if (p->stream_consumer[2] == 2) p->stream_consumer[2] = 0;
        p->event_runtime = NULL;
    }
    pthread_mutex_unlock(&proc_registry_lock);
    if (rc != 0) {
        (void)flat_runtime_activity_release(runtime, activity_id);
        return -1;
    }
    return 0;
}

static int proc_event_worker_start_after_run(FlatNativeCtx *ctx, ProcConfig *p) {
    if (proc_event_worker_start(ctx, p) == 0) return 0;
    /* If shutdown won the race after fork/exec, its participant already owns
     * child termination and event publication is no longer accepted. Do not
     * turn a successfully launched child into a task failure just because a
     * new monitor lease can no longer be acquired. */
    if (ctx && ctx->runtime_context &&
        flat_runtime_lifecycle(ctx->runtime_context) != FLAT_RUNTIME_RUNNING)
        return 0;
    return -1;
}

static int proc_parse_one_id(FlatNativeCtx *ctx, uint64_t *id) {
    char raw[FGIR_MAX_LINE]; FlatValue v[1]; int n=0;
    if (!ctx || !ctx->inner) return -1;
    snprintf(raw,sizeof raw,"%s",ctx->inner);
    if (proc_parse_values(ctx,raw,v,1,&n)!=0 || n!=1 || proc_value_id(&v[0],id)!=0) { if(n) proc_release_values(ctx,v,n); return -1; }
    proc_release_values(ctx,v,n); return 0;
}

int flat_native_proc_run(FlatNativeCtx *ctx) {
    uint64_t id; ProcRegistry *r; ProcConfig *p; char **envp=NULL, **argv=NULL, **candidates=NULL; size_t i;
    int in[2]={-1,-1}, out[2]={-1,-1}, err[2]={-1,-1}, ep[2]={-1,-1};
    int nullin=-1, nullout=-1, execerr=0; pid_t pid; ssize_t got;
    if (proc_parse_one_id(ctx,&id)!=0) return proc_fail(ctx,"proc.run.args");
    pthread_mutex_lock(&proc_registry_lock);
    if (ctx->runtime_context && flat_runtime_lifecycle(ctx->runtime_context) != FLAT_RUNTIME_RUNNING) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.runtime.shutting-down");
    }
    r=proc_registry_get(ctx,0); p=proc_find(r,id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx,"proc.process.unknown"); }
    if (p->has_run || p->starting) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx,"proc.process.already-started"); }
    if (p->pipe_group_id) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx,"proc.process.in-pipe-group"); }
    if (!p->executable || !p->executable[0]) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx,"proc.executable.required"); }
    envp=proc_build_env(p); argv=(char **)calloc(p->argc+2,sizeof(char *));
    if (!envp || !argv) goto setup_fail_locked;
    candidates=proc_exec_candidates(p->executable,envp); if(!candidates) goto setup_fail_locked;
    argv[0]=p->executable; for(i=0;i<p->argc;i++) argv[i+1]=p->args[i]; argv[p->argc+1]=NULL;
    if ((p->stream_mode[0]==0 && proc_make_pipe(in)!=0) || (p->stream_mode[1]==0 && proc_make_pipe(out)!=0) || (p->stream_mode[2]==0 && proc_make_pipe(err)!=0) || proc_make_pipe(ep)!=0) goto setup_fail_locked;
    if (p->stream_mode[0]==2 && (nullin=open("/dev/null",O_RDONLY))<0) goto setup_fail_locked;
    if ((p->stream_mode[1]==2 || p->stream_mode[2]==2) && (nullout=open("/dev/null",O_WRONLY))<0) goto setup_fail_locked;
    p->starting=1;
    pid=fork();
    if (pid<0) { p->starting=0; goto setup_fail_locked; }
    if (pid==0) {
        int e;
        close(ep[0]);
        if (p->cwd && chdir(p->cwd)!=0) { e=errno; (void)write(ep[1],&e,sizeof e); _exit(127); }
        if (p->stream_mode[0]==0) { if(dup2(in[0],STDIN_FILENO)<0) goto child_error; }
        else if(p->stream_mode[0]==2) { if(dup2(nullin,STDIN_FILENO)<0) goto child_error; }
        if (p->stream_mode[1]==0) { if(dup2(out[1],STDOUT_FILENO)<0) goto child_error; }
        else if(p->stream_mode[1]==2) { if(dup2(nullout,STDOUT_FILENO)<0) goto child_error; }
        if (p->stream_mode[2]==0) { if(dup2(err[1],STDERR_FILENO)<0) goto child_error; }
        else if(p->stream_mode[2]==2) { if(dup2(nullout,STDERR_FILENO)<0) goto child_error; }
        proc_close_pair(in); proc_close_pair(out); proc_close_pair(err);
        if (nullin >= 0) close(nullin);
        if (nullout >= 0) close(nullout);
        e=ENOENT;
        for (i=0; candidates[i]; ++i) {
            execve(candidates[i],argv,envp);
            if(errno==EACCES) e=EACCES;
            else if(errno!=ENOENT && errno!=ENOTDIR) e=errno;
        }
        (void)write(ep[1],&e,sizeof e); _exit(127);
child_error:
        e=errno; (void)write(ep[1],&e,sizeof e); _exit(127);
    }
    close(ep[1]); ep[1]=-1;
    /* Publish the child PID before dropping the registry lock for the exec
       handshake, so a concurrent DRAIN/CANCEL cannot miss a starting child. */
    p->os_pid = pid;
    p->running = 1;
    if(in[0]>=0){close(in[0]);in[0]=-1;p->stream_fd[0]=in[1];in[1]=-1;}
    if(out[1]>=0){close(out[1]);out[1]=-1;p->stream_fd[1]=out[0];out[0]=-1;}
    if(err[1]>=0){close(err[1]);err[1]=-1;p->stream_fd[2]=err[0];err[0]=-1;}
    if(nullin>=0){close(nullin);nullin=-1;} if(nullout>=0){close(nullout);nullout=-1;}
    pthread_mutex_unlock(&proc_registry_lock);
    do { got=read(ep[0],&execerr,sizeof execerr); } while(got<0 && errno==EINTR);
    close(ep[0]); ep[0]=-1; proc_free_envp(envp); proc_free_candidates(candidates); free(argv);
    if(got<0) {
        int st; kill(pid,SIGKILL); while(waitpid(pid,&st,0)<0 && errno==EINTR){}
        pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id);
        if(p) {
            int k;
            p->starting=0; p->running=0; p->os_pid=0; p->start_failed=1;
            for(k=0;k<3;k++) if(p->stream_fd[k]>=0){close(p->stream_fd[k]);p->stream_fd[k]=-1;}
        }
        pthread_cond_broadcast(&proc_registry_cond); pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx,"proc.exec-status.failed");
    }
    if(got>0) {
        int st; while(waitpid(pid,&st,0)<0 && errno==EINTR){}
        pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id); if(p) { int k; p->starting=0; p->running=0; p->os_pid=0; p->start_failed=1; for(k=0;k<3;k++) if(p->stream_fd[k]>=0){close(p->stream_fd[k]);p->stream_fd[k]=-1;} } pthread_cond_broadcast(&proc_registry_cond); pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, execerr==ENOENT?"proc.exec.not-found":execerr==EACCES?"proc.exec.permission":"proc.exec.failed");
    }
    pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id);
    if (p) { p->starting=0; p->os_pid=pid; p->has_run=1; p->running=1; }
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    if (p && proc_event_worker_start_after_run(ctx, p) != 0)
        return proc_fail(ctx, "proc.events.worker-start-failed");
    proc_ok(ctx); return flat_value_set_bool(ctx->out,1);
setup_fail_locked:
    pthread_mutex_unlock(&proc_registry_lock); proc_close_pair(in); proc_close_pair(out); proc_close_pair(err); proc_close_pair(ep);
    if (nullin >= 0) close(nullin);
    if (nullout >= 0) close(nullout);
    proc_free_envp(envp); proc_free_candidates(candidates); free(argv);
    return proc_fail(ctx,"proc.run.setup-failed");
}

typedef struct ProcPipeLaunch {
    ProcConfig *process;
    char **envp;
    char **argv;
    char **candidates;
    int exec_pipe[2];
    int stderr_pipe[2];
    pid_t pid;
    int exec_errno;
    int exec_ok;
} ProcPipeLaunch;

static void proc_pipe_launch_cleanup(ProcPipeLaunch *items, size_t count,
                                     int (*edges)[2], size_t edge_count,
                                     int first_in[2], int last_out[2],
                                     int null_fd) {
    size_t i;
    if (items) {
        for (i = 0; i < count; ++i) {
            proc_close_pair(items[i].exec_pipe);
            proc_close_pair(items[i].stderr_pipe);
            proc_free_envp(items[i].envp);
            proc_free_candidates(items[i].candidates);
            free(items[i].argv);
        }
    }
    if (edges) for (i = 0; i < edge_count; ++i) proc_close_pair(edges[i]);
    proc_close_pair(first_in);
    proc_close_pair(last_out);
    if (null_fd >= 0) close(null_fd);
}

static int proc_wait_pid(pid_t pid, int *status) {
    pid_t rc;
    do { rc = waitpid(pid, status, 0); } while (rc < 0 && errno == EINTR);
    return rc == pid ? 0 : -1;
}

int flat_native_proc_run_pipe(FlatNativeCtx *ctx) {
    uint64_t group_id;
    ProcRegistry *r;
    ProcPipeGroup *g;
    ProcPipeLaunch *items = NULL;
    int (*edges)[2] = NULL;
    int first_in[2] = {-1, -1}, last_out[2] = {-1, -1};
    int null_fd = -1;
    size_t n = 0, i, j, spawned = 0;
    int failed = 0, failure_errno = 0;

    if (proc_parse_one_id(ctx, &group_id) != 0)
        return proc_fail(ctx, "proc.runPipe.args");

    pthread_mutex_lock(&proc_registry_lock);
    if (ctx->runtime_context && flat_runtime_lifecycle(ctx->runtime_context) != FLAT_RUNTIME_RUNNING) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.runtime.shutting-down");
    }
    r = proc_registry_get(ctx, 0);
    g = r ? proc_pipe_find(r, group_id) : NULL;
    if (!g) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.unknown");
    }
    if (g->closing || g->starting || g->has_run) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.already-started");
    }
    n = g->count;
    if (n < 2 || n > 64) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.invalid-size");
    }

    items = (ProcPipeLaunch *)calloc(n, sizeof *items);
    edges = (int (*)[2])malloc((n - 1) * sizeof *edges);
    if (items) {
        for (i = 0; i < n; ++i) {
            items[i].exec_pipe[0] = items[i].exec_pipe[1] = -1;
            items[i].stderr_pipe[0] = items[i].stderr_pipe[1] = -1;
            items[i].pid = -1;
        }
    }
    if (edges) for (i = 0; i + 1 < n; ++i) edges[i][0] = edges[i][1] = -1;
    if (!items || !edges) goto setup_failed;
    for (i = 0; i < n; ++i) {
        items[i].process = proc_find(r, g->members[i]);
        if (!items[i].process || items[i].process->has_run ||
            items[i].process->starting || items[i].process->pipe_group_id != g->id ||
            !items[i].process->executable || !items[i].process->executable[0]) {
            pthread_mutex_unlock(&proc_registry_lock);
            proc_pipe_launch_cleanup(items, n, edges, n - 1, first_in, last_out, null_fd);
            free(edges); free(items);
            return proc_fail(ctx, "proc.pipe.process-not-ready");
        }
    }

    for (i = 0; i + 1 < n; ++i) {
        edges[i][0] = edges[i][1] = -1;
        if (proc_make_pipe(edges[i]) != 0) goto setup_failed;
    }
    if (items[0].process->stream_mode[0] == 0 && proc_make_pipe(first_in) != 0)
        goto setup_failed;
    if (items[n - 1].process->stream_mode[1] == 0 && proc_make_pipe(last_out) != 0)
        goto setup_failed;

    for (i = 0; i < n; ++i) {
        ProcConfig *p = items[i].process;
        if (p->stream_mode[2] == 0 && proc_make_pipe(items[i].stderr_pipe) != 0)
            goto setup_failed;
        if ((i == 0 && p->stream_mode[0] == 2) ||
            (i + 1 == n && p->stream_mode[1] == 2) || p->stream_mode[2] == 2) {
            if (null_fd < 0 && (null_fd = open("/dev/null", O_RDWR)) < 0)
                goto setup_failed;
        }
        items[i].envp = proc_build_env(p);
        items[i].argv = (char **)calloc(p->argc + 2, sizeof(char *));
        if (!items[i].envp || !items[i].argv) goto setup_failed;
        items[i].argv[0] = p->executable;
        for (j = 0; j < p->argc; ++j) items[i].argv[j + 1] = p->args[j];
        items[i].argv[p->argc + 1] = NULL;
        items[i].candidates = proc_exec_candidates(p->executable, items[i].envp);
        if (!items[i].candidates || proc_make_pipe(items[i].exec_pipe) != 0)
            goto setup_failed;
    }

    g->starting = 1;
    for (i = 0; i < n; ++i) items[i].process->starting = 1;

    for (i = 0; i < n; ++i) {
        pid_t pid = fork();
        if (pid < 0) { failure_errno = errno; failed = 1; break; }
        if (pid == 0) {
            int e = 0;
            /* Keep only this child's exec-status writer until exec succeeds. */
            for (j = 0; j < n; ++j) {
                close(items[j].exec_pipe[0]);
                if (j != i) close(items[j].exec_pipe[1]);
            }
            if (items[i].process->cwd && chdir(items[i].process->cwd) != 0) {
                e = errno; (void)write(items[i].exec_pipe[1], &e, sizeof e); _exit(127);
            }
            if (i > 0) {
                if (dup2(edges[i - 1][0], STDIN_FILENO) < 0) goto pipe_child_error;
            } else if (items[i].process->stream_mode[0] == 0) {
                if (dup2(first_in[0], STDIN_FILENO) < 0) goto pipe_child_error;
            } else if (items[i].process->stream_mode[0] == 2) {
                if (dup2(null_fd, STDIN_FILENO) < 0) goto pipe_child_error;
            }
            if (i + 1 < n) {
                if (dup2(edges[i][1], STDOUT_FILENO) < 0) goto pipe_child_error;
            } else if (items[i].process->stream_mode[1] == 0) {
                if (dup2(last_out[1], STDOUT_FILENO) < 0) goto pipe_child_error;
            } else if (items[i].process->stream_mode[1] == 2) {
                if (dup2(null_fd, STDOUT_FILENO) < 0) goto pipe_child_error;
            }
            if (items[i].process->stream_mode[2] == 0) {
                if (dup2(items[i].stderr_pipe[1], STDERR_FILENO) < 0) goto pipe_child_error;
            } else if (items[i].process->stream_mode[2] == 2) {
                if (dup2(null_fd, STDERR_FILENO) < 0) goto pipe_child_error;
            }
            for (j = 0; j + 1 < n; ++j) {
                close(edges[j][0]); close(edges[j][1]);
            }
            if (first_in[0] >= 0) close(first_in[0]);
            if (first_in[1] >= 0) close(first_in[1]);
            if (last_out[0] >= 0) close(last_out[0]);
            if (last_out[1] >= 0) close(last_out[1]);
            for (j = 0; j < n; ++j) {
                if (items[j].stderr_pipe[0] >= 0) close(items[j].stderr_pipe[0]);
                if (items[j].stderr_pipe[1] >= 0) close(items[j].stderr_pipe[1]);
            }
            if (null_fd >= 0) close(null_fd);
            e = ENOENT;
            for (j = 0; items[i].candidates[j]; ++j) {
                execve(items[i].candidates[j], items[i].argv, items[i].envp);
                if (errno == EACCES) e = EACCES;
                else if (errno != ENOENT && errno != ENOTDIR) e = errno;
            }
            (void)write(items[i].exec_pipe[1], &e, sizeof e);
            _exit(127);
pipe_child_error:
            e = errno;
            (void)write(items[i].exec_pipe[1], &e, sizeof e);
            _exit(127);
        }
        items[i].pid = pid;
        spawned++;
    }

    if (failed) {
        for (i = 0; i < spawned; ++i) (void)kill(items[i].pid, SIGKILL);
        for (i = 0; i < spawned; ++i) { int st; (void)proc_wait_pid(items[i].pid, &st); }
        for (i = 0; i < n; ++i) items[i].process->starting = 0;
        g->starting = 0; g->start_failed = 1;
        pthread_mutex_unlock(&proc_registry_lock);
        proc_pipe_launch_cleanup(items, n, edges, n - 1, first_in, last_out, null_fd);
        free(edges); free(items);
        return proc_fail(ctx, failure_errno == EAGAIN ? "proc.fork.resource-limit" : "proc.fork.failed");
    }

    /* Parent closes every child-side endpoint before checking exec status. */
    for (i = 0; i + 1 < n; ++i) { close(edges[i][0]); edges[i][0] = -1; close(edges[i][1]); edges[i][1] = -1; }
    if (first_in[0] >= 0) { close(first_in[0]); first_in[0] = -1; }
    if (last_out[1] >= 0) { close(last_out[1]); last_out[1] = -1; }
    if (null_fd >= 0) { close(null_fd); null_fd = -1; }
    for (i = 0; i < n; ++i) {
        if (items[i].stderr_pipe[1] >= 0) { close(items[i].stderr_pipe[1]); items[i].stderr_pipe[1] = -1; }
        close(items[i].exec_pipe[1]); items[i].exec_pipe[1] = -1;
    }

    for (i = 0; i < n; ++i) {
        ssize_t got;
        do { got = read(items[i].exec_pipe[0], &items[i].exec_errno, sizeof(int)); }
        while (got < 0 && errno == EINTR);
        if (got == 0) items[i].exec_ok = 1;
        else { failed = 1; if (got < 0) failure_errno = errno; }
        close(items[i].exec_pipe[0]); items[i].exec_pipe[0] = -1;
    }

    if (failed) {
        for (i = 0; i < n; ++i) (void)kill(items[i].pid, SIGKILL);
        for (i = 0; i < n; ++i) {
            int st = 0;
            if (proc_wait_pid(items[i].pid, &st) == 0 && items[i].exec_ok) {
                ProcConfig *p = items[i].process;
                p->has_run = 1; p->os_pid = items[i].pid; p->running = 0;
                p->exit_valid = 1;
                p->exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 255);
            } else {
                items[i].process->start_failed = 1;
            }
            items[i].process->starting = 0;
        }
        g->starting = 0; g->start_failed = 1;
        pthread_mutex_unlock(&proc_registry_lock);
        proc_pipe_launch_cleanup(items, n, edges, n - 1, first_in, last_out, null_fd);
        free(edges); free(items);
        return proc_fail(ctx, "proc.pipe.exec-failed");
    }

    /* Publish the complete group only after every exec succeeded. */
    for (i = 0; i < n; ++i) {
        ProcConfig *p = items[i].process;
        p->starting = 0; p->has_run = 1; p->running = 1; p->os_pid = items[i].pid;
        if (i == 0 && first_in[1] >= 0) { p->stream_fd[0] = first_in[1]; first_in[1] = -1; }
        if (i + 1 == n && last_out[0] >= 0) { p->stream_fd[1] = last_out[0]; last_out[0] = -1; }
        if (items[i].stderr_pipe[0] >= 0) { p->stream_fd[2] = items[i].stderr_pipe[0]; items[i].stderr_pipe[0] = -1; }
    }
    g->starting = 0; g->has_run = 1;
    pthread_mutex_unlock(&proc_registry_lock);

    for (i = 0; i < n; ++i) {
        if (proc_event_worker_start_after_run(ctx, items[i].process) != 0) {
            /* Launch succeeded; preserve process state and surface the monitor failure. */
            proc_pipe_launch_cleanup(items, n, edges, n - 1, first_in, last_out, null_fd);
            free(edges); free(items);
            return proc_fail(ctx, "proc.events.worker-start-failed");
        }
    }
    proc_pipe_launch_cleanup(items, n, edges, n - 1, first_in, last_out, null_fd);
    free(edges); free(items);
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);

setup_failed:
    for (i = 0; i < n; ++i) if (items && items[i].process) items[i].process->starting = 0;
    if (g) { g->starting = 0; g->start_failed = 1; }
    pthread_mutex_unlock(&proc_registry_lock);
    proc_pipe_launch_cleanup(items, n, edges, n ? n - 1 : 0, first_in, last_out, null_fd);
    free(edges); free(items);
    return proc_fail(ctx, "proc.runPipe.setup-failed");
}

static int proc_status_call(FlatNativeCtx *ctx, int kind) {
    uint64_t id; ProcRegistry *r; ProcConfig *p; int done=0, rc=0; pid_t pid=0;
    if(proc_parse_one_id(ctx,&id)!=0) return proc_fail(ctx,"proc.status.args");
    pthread_mutex_lock(&proc_registry_lock); r=proc_registry_get(ctx,0); p=proc_find(r,id);
    if(!p){pthread_mutex_unlock(&proc_registry_lock);return proc_fail(ctx,"proc.process.unknown");}
    pid=p->os_pid;
    if(kind==0) { if(!p->has_run){pthread_mutex_unlock(&proc_registry_lock);return proc_fail(ctx,"proc.process.not-started");} }
    pthread_mutex_unlock(&proc_registry_lock);
    if(kind==0) {
        int st=0; pid_t w=0;
        pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id);
        while(p && p->wait_in_progress && !p->exit_valid) pthread_cond_wait(&proc_registry_cond,&proc_registry_lock);
        if(p && p->exit_valid) { pthread_mutex_unlock(&proc_registry_lock); proc_ok(ctx); return flat_value_set_bool(ctx->out,1); }
        if(!p) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx,"proc.process.unknown"); }
        p->wait_in_progress=1; pid=p->os_pid;
        pthread_mutex_unlock(&proc_registry_lock);
        do{w=waitpid(pid,&st,0);}while(w<0&&errno==EINTR);
        pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id);
        if(p) {
            p->wait_in_progress=0;
            if(w>0 && !p->exit_valid){p->running=0;p->exit_valid=1;p->exit_code=WIFEXITED(st)?WEXITSTATUS(st):(WIFSIGNALED(st)?128+WTERMSIG(st):255);}
            pthread_cond_broadcast(&proc_registry_cond);
        }
        pthread_mutex_unlock(&proc_registry_lock);
        if(w<0) return proc_fail(ctx,"proc.wait.failed");
        proc_ok(ctx); return flat_value_set_bool(ctx->out,1);
    }
    pthread_mutex_lock(&proc_registry_lock); p=proc_find(proc_registry_get(ctx,0),id);
    if(kind==1) { if(proc_reap(p,0,&done)!=0) rc=-1; }
    else if(kind==2) { rc=flat_value_set_bool(ctx->out,p->has_run); }
    else if(kind==3) { if(proc_reap(p,0,&done)!=0) rc=-1; else rc=flat_value_set_bool(ctx->out,p->running); }
    else if(kind==4) { if(proc_reap(p,0,&done)!=0) rc=-1; else if(p->exit_valid) rc=flat_value_set_number(ctx->out,(double)p->exit_code); else rc=flat_value_set_null(ctx->out); }
    else if(kind==5) { if(p->has_run) rc=flat_value_set_number(ctx->out,(double)p->os_pid); else rc=flat_value_set_null(ctx->out); }
    pthread_mutex_unlock(&proc_registry_lock);
    if(rc<0) return proc_fail(ctx,"proc.wait.failed");
    if(kind==1) rc=flat_value_set_bool(ctx->out,done);
    proc_ok(ctx); return rc;
}
int flat_native_proc_wait(FlatNativeCtx *ctx){return proc_status_call(ctx,0);}
int flat_native_proc_try_wait(FlatNativeCtx *ctx){return proc_status_call(ctx,1);}
int flat_native_proc_has_run(FlatNativeCtx *ctx){return proc_status_call(ctx,2);}
int flat_native_proc_is_running(FlatNativeCtx *ctx){return proc_status_call(ctx,3);}
int flat_native_proc_exit_code(FlatNativeCtx *ctx){return proc_status_call(ctx,4);}
int flat_native_proc_pid(FlatNativeCtx *ctx){return proc_status_call(ctx,5);}


static int proc_pipe_parse_id(FlatNativeCtx *ctx, uint64_t *id) {
    char raw[FGIR_MAX_LINE]; FlatValue v[1]; int n = 0;
    if (!ctx || !ctx->inner || !id) return -1;
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 1, &n) != 0 || n != 1 ||
        proc_value_id(&v[0], id) != 0) {
        if (n) proc_release_values(ctx, v, n);
        return -1;
    }
    proc_release_values(ctx, v, n);
    return 0;
}

static int proc_wait_member(FlatNativeCtx *ctx, uint64_t id) {
    ProcRegistry *r;
    ProcConfig *p;
    pid_t pid, w;
    int st = 0;
    for (;;) {
        pthread_mutex_lock(&proc_registry_lock);
        r = proc_registry_get(ctx, 0);
        p = proc_find(r, id);
        if (!p) {
            pthread_mutex_unlock(&proc_registry_lock);
            return -1;
        }
        if (!p->has_run || p->exit_valid) {
            pthread_mutex_unlock(&proc_registry_lock);
            return 0;
        }
        while (p->wait_in_progress && !p->exit_valid) {
            pthread_cond_wait(&proc_registry_cond, &proc_registry_lock);
            r = proc_registry_get(ctx, 0);
            p = proc_find(r, id);
            if (!p) {
                pthread_mutex_unlock(&proc_registry_lock);
                return -1;
            }
        }
        if (p->exit_valid) {
            pthread_mutex_unlock(&proc_registry_lock);
            return 0;
        }
        if (!p->running || p->os_pid <= 0) {
            int done = 0;
            int rc = proc_reap(p, 0, &done);
            pthread_mutex_unlock(&proc_registry_lock);
            return rc == 0 && done ? 0 : -1;
        }
        p->wait_in_progress = 1;
        pid = p->os_pid;
        pthread_mutex_unlock(&proc_registry_lock);

        do { w = waitpid(pid, &st, 0); } while (w < 0 && errno == EINTR);

        pthread_mutex_lock(&proc_registry_lock);
        r = proc_registry_get(ctx, 0);
        p = proc_find(r, id);
        if (p) {
            p->wait_in_progress = 0;
            if (w > 0 && !p->exit_valid) {
                p->running = 0;
                p->exit_valid = 1;
                p->exit_code = WIFEXITED(st) ? WEXITSTATUS(st) :
                    (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 255);
            }
        }
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        return w > 0 ? 0 : -1;
    }
}

int flat_native_proc_wait_pipe(FlatNativeCtx *ctx) {
    uint64_t gid, *members = NULL;
    size_t n = 0, i;
    ProcRegistry *r;
    ProcPipeGroup *g;
    int failed = 0;
    if (proc_pipe_parse_id(ctx, &gid) != 0) return proc_fail(ctx, "proc.pipe.wait.args");
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    g = proc_pipe_find(r, gid);
    if (!g) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.unknown"); }
    if (g->closing || g->starting || (!g->has_run && !g->start_failed)) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.not-started");
    }
    n = g->count;
    members = n ? (uint64_t *)malloc(n * sizeof(*members)) : NULL;
    if (n && !members) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.memory"); }
    if (n) memcpy(members, g->members, n * sizeof(*members));
    g->waiters++;
    pthread_mutex_unlock(&proc_registry_lock);

    for (i = 0; i < n; ++i) {
        int started;
        pthread_mutex_lock(&proc_registry_lock);
        r = proc_registry_get(ctx, 0);
        { ProcConfig *p = proc_find(r, members[i]); started = p ? p->has_run : 0; }
        pthread_mutex_unlock(&proc_registry_lock);
        if (started && proc_wait_member(ctx, members[i]) != 0) { failed = 1; break; }
    }

    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    g = proc_pipe_find(r, gid);
    if (g && g->waiters) g->waiters--;
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    free(members);
    if (failed) return proc_fail(ctx, "proc.pipe.wait.failed");
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_pipe_exit_code(FlatNativeCtx *ctx) {
    uint64_t gid;
    ProcRegistry *r;
    ProcPipeGroup *g;
    FlatValue *items = NULL;
    uint64_t *members = NULL;
    size_t n = 0, i;
    uint32_t list_id;
    int failed = 0;
    if (proc_pipe_parse_id(ctx, &gid) != 0) return proc_fail(ctx, "proc.pipe.exit-code.args");
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    g = proc_pipe_find(r, gid);
    if (!g) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.unknown"); }
    if (g->closing) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.pipe.active"); }
    n = g->count;
    members = n ? (uint64_t *)malloc(n * sizeof(*members)) : NULL;
    items = n ? (FlatValue *)calloc(n, sizeof(*items)) : NULL;
    if (n && (!members || !items)) failed = 1;
    if (!failed && n) memcpy(members, g->members, n * sizeof(*members));
    pthread_mutex_unlock(&proc_registry_lock);
    if (failed) { free(members); free(items); return proc_fail(ctx, "proc.memory"); }

    for (i = 0; i < n; ++i) {
        ProcConfig *p;
        int done = 0;
        pthread_mutex_lock(&proc_registry_lock);
        r = proc_registry_get(ctx, 0);
        p = proc_find(r, members[i]);
        if (!p || proc_reap(p, 0, &done) != 0) failed = 1;
        else if (p->exit_valid) flat_value_set_number(&items[i], (double)p->exit_code);
        else flat_value_set_null(&items[i]);
        pthread_mutex_unlock(&proc_registry_lock);
        if (failed) break;
    }
    if (!failed && flat_list_build(ctx->coll, ctx->pool, items, (int)n, &list_id) != 0) failed = 1;
    free(members);
    free(items);
    if (failed) return proc_fail(ctx, "proc.pipe.exit-code.failed");
    if (flat_value_set_list(ctx->out, list_id) != 0) return proc_fail(ctx, "proc.pipe.exit-code.result");
    proc_ok(ctx);
    return 0;
}

static int proc_pipe_close_common(FlatNativeCtx *ctx, int forced) {
    uint64_t gid, timeout_ms = 5000, deadline = 0;
    ProcRegistry *r;
    ProcPipeGroup *g;
    uint64_t *members = NULL;
    ProcConfig **processes = NULL;
    pthread_t *threads = NULL;
    unsigned char *join_flags = NULL;
    size_t n = 0, i;
    int any_started = 0, done_all = 0, failed = 0;
    FlatValue values[2];
    int value_count = 0;
    char raw[FGIR_MAX_LINE];

    if (!ctx || !ctx->inner) return proc_fail(ctx, forced ? "proc.forceClosePipe.args" : "proc.closePipe.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, values, 2, &value_count) != 0 ||
        value_count < 1 || value_count > (forced ? 1 : 2) ||
        proc_value_id(&values[0], &gid) != 0) {
        if (value_count) proc_release_values(ctx, values, value_count);
        return proc_fail(ctx, forced ? "proc.forceClosePipe.args" : "proc.closePipe.args");
    }
    if (!forced && value_count == 2) {
        double number;
        if (values[1].tag != VAL_NUMBER) {
            proc_release_values(ctx, values, value_count);
            return proc_fail(ctx, "proc.closePipe.timeout.args");
        }
        number = flat_number_as_f64(&values[1]);
        if (!(number >= 0.0) || number > 86400000.0 || number != (double)(uint64_t)number) {
            proc_release_values(ctx, values, value_count);
            return proc_fail(ctx, "proc.closePipe.timeout.range");
        }
        timeout_ms = (uint64_t)number;
    }
    proc_release_values(ctx, values, value_count);

    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    g = proc_pipe_find(r, gid);
    if (!g) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.unknown");
    }
    if (g->closing || g->starting || g->waiters) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.pipe.active");
    }
    n = g->count;
    members = n ? (uint64_t *)malloc(n * sizeof(*members)) : NULL;
    processes = n ? (ProcConfig **)calloc(n, sizeof(*processes)) : NULL;
    threads = n ? (pthread_t *)calloc(n, sizeof(*threads)) : NULL;
    join_flags = n ? (unsigned char *)calloc(n, sizeof(*join_flags)) : NULL;
    if (n && (!members || !processes || !threads || !join_flags)) {
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        return proc_fail(ctx, "proc.memory");
    }
    if (n) memcpy(members, g->members, n * sizeof(*members));

    for (i = 0; i < n; ++i) {
        ProcConfig *p = proc_find(r, members[i]);
        int done = 0;
        if (!p || p->pipe_group_id != gid || p->closing || p->starting ||
            p->wait_in_progress || p->stream_users[0] || p->stream_users[1] || p->stream_users[2] ||
            p->stream_closing[0] || p->stream_closing[1] || p->stream_closing[2]) {
            pthread_mutex_unlock(&proc_registry_lock);
            free(members); free(processes); free(threads); free(join_flags);
            return proc_fail(ctx, "proc.pipe.active");
        }
        if (p->has_run) {
            if (proc_reap(p, 0, &done) != 0) {
                pthread_mutex_unlock(&proc_registry_lock);
                free(members); free(processes); free(threads); free(join_flags);
                return proc_fail(ctx, "proc.pipe.close.status-failed");
            }
            any_started = 1;
        }
        processes[i] = p;
    }

    /* An unstarted group owns only its topology. Detach it without changing
       the configured process objects, so they can be run individually. */
    if (!any_started) {
        for (i = 0; i < n; ++i) processes[i]->pipe_group_id = 0;
        {
            ProcPipeGroup **link;
            for (link = &r->pipe_groups; *link && *link != g; link = &(*link)->next) {}
            if (*link == g) *link = g->next;
        }
        free(g->members);
        free(g);
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        proc_ok(ctx);
        return flat_value_set_bool(ctx->out, 1);
    }

    g->closing = 1;
    for (i = 0; i < n; ++i) processes[i]->closing = 1;

    /* Signal every live member before waiting for any member. */
    for (i = 0; i < n; ++i) {
        ProcConfig *p = processes[i];
        int done = 0;
        if (!p->has_run || proc_reap(p, 0, &done) != 0 || done || !p->running) continue;
        if (kill(p->os_pid, forced ? SIGKILL : SIGTERM) != 0 && errno != ESRCH) {
            failed = 1;
            break;
        }
    }
    if (failed) {
        g->closing = 0;
        for (i = 0; i < n; ++i) processes[i]->closing = 0;
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        return proc_fail(ctx, forced ? "proc.forceClosePipe.signal-failed" : "proc.closePipe.signal-failed");
    }

    if (!forced) {
        uint64_t now = proc_monotonic_ms();
        if (!now) {
            g->closing = 0;
            for (i = 0; i < n; ++i) processes[i]->closing = 0;
            pthread_cond_broadcast(&proc_registry_cond);
            pthread_mutex_unlock(&proc_registry_lock);
            free(members); free(processes); free(threads); free(join_flags);
            return proc_fail(ctx, "proc.closePipe.clock-failed");
        }
        deadline = now + timeout_ms;
    }
    pthread_mutex_unlock(&proc_registry_lock);

    for (;;) {
        done_all = 1;
        pthread_mutex_lock(&proc_registry_lock);
        for (i = 0; i < n; ++i) {
            ProcConfig *p = processes[i];
            int done = 1;
            if (p->has_run && !p->exit_valid) {
                if (proc_reap(p, 0, &done) != 0) {
                    failed = 1;
                    done_all = 0;
                    break;
                }
            }
            if (!done) done_all = 0;
        }
        pthread_mutex_unlock(&proc_registry_lock);
        if (failed || done_all) break;
        if (!forced) {
            uint64_t now = proc_monotonic_ms();
            if (!now || now >= deadline) break;
        }
        proc_pause_10ms();
    }

    if (failed || !done_all) {
        pthread_mutex_lock(&proc_registry_lock);
        g = proc_pipe_find(r, gid);
        if (g) g->closing = 0;
        for (i = 0; i < n; ++i) processes[i]->closing = 0;
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        return proc_fail(ctx, failed ? (forced ? "proc.forceClosePipe.wait-failed" : "proc.closePipe.wait-failed") : "proc.closePipe.timeout");
    }

    /* Children have exited. Let event monitors drain EOF and publish their
       final process/group events naturally; keep the group registered until
       every monitor has finished using its membership. */
    pthread_mutex_lock(&proc_registry_lock);
    for (i = 0; i < n; ++i) {
        if (processes[i]->event_thread_started) {
            threads[i] = processes[i]->event_thread;
            join_flags[i] = 1;
        }
    }
    pthread_mutex_unlock(&proc_registry_lock);

    for (i = 0; i < n; ++i) {
        if (join_flags[i]) {
            if (pthread_join(threads[i], NULL) != 0) {
                failed = 1;
                break;
            }
            join_flags[i] = 2;
        }
    }
    if (failed) {
        pthread_mutex_lock(&proc_registry_lock);
        g = proc_pipe_find(r, gid);
        if (g) g->closing = 0;
        for (i = 0; i < n; ++i) {
            processes[i]->closing = 0;
            if (join_flags[i] == 2) processes[i]->event_thread_started = 0;
        }
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        return proc_fail(ctx, forced ? "proc.forceClosePipe.event-join-failed" : "proc.closePipe.event-join-failed");
    }

    pthread_mutex_lock(&proc_registry_lock);
    g = proc_pipe_find(r, gid);
    if (!g) {
        pthread_mutex_unlock(&proc_registry_lock);
        free(members); free(processes); free(threads); free(join_flags);
        return proc_fail(ctx, "proc.pipe.unknown");
    }
    for (i = 0; i < n; ++i) {
        processes[i]->pipe_group_id = 0;
        processes[i]->closing = 0;
        if (join_flags[i] == 2) processes[i]->event_thread_started = 0;
    }
    {
        ProcPipeGroup **link;
        for (link = &r->pipe_groups; *link && *link != g; link = &(*link)->next) {}
        if (*link == g) *link = g->next;
    }
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);

    /* The group topology is released, but process IDs/configurations remain
       available for exitCode(), stream inspection, or a later proc.close(). */
    free(g->members);
    free(g);
    free(members); free(processes); free(threads); free(join_flags);
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_close_pipe(FlatNativeCtx *ctx) { return proc_pipe_close_common(ctx, 0); }
int flat_native_proc_force_close_pipe(FlatNativeCtx *ctx) { return proc_pipe_close_common(ctx, 1); }


static int proc_stream_index(const FlatValue *v, const FlatStringPool *pool, int allow_stdin) {
    if (flat_value_str_equal_cstr(v, pool, "stdin", 5)) return allow_stdin ? 0 : -1;
    if (flat_value_str_equal_cstr(v, pool, "stdout", 6)) return 1;
    if (flat_value_str_equal_cstr(v, pool, "stderr", 6)) return 2;
    return -1;
}

static int proc_value_bytes(FlatNativeCtx *ctx, const FlatValue *v,
                            const uint8_t **bytes, size_t *len) {
    if (!ctx || !v || !bytes || !len) return -1;
    if (v->tag == VAL_STR_INLINE) {
        *bytes = (const uint8_t *)v->u.ins.bytes;
        *len = v->u.ins.len;
        return 0;
    }
    if (v->tag == VAL_STR_REF) {
        *bytes = flat_pool_read(ctx->pool, v->u.ref_id, len);
        return *bytes ? 0 : -1;
    }
    return -1;
}

static int proc_stream_acquire(FlatNativeCtx *ctx, uint64_t id, int stream, int *fd) {
    ProcRegistry *r;
    ProcConfig *p;
    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    p = proc_find(r, id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); return -1; }
    while (p->stream_users[stream] && !p->stream_closing[stream]) {
        pthread_cond_wait(&proc_registry_cond, &proc_registry_lock);
        r = proc_registry_get(ctx, 0);
        p = proc_find(r, id);
        if (!p) { pthread_mutex_unlock(&proc_registry_lock); return -1; }
    }
    if (!p->has_run || p->stream_fd[stream] < 0 || p->stream_closing[stream]) {
        pthread_mutex_unlock(&proc_registry_lock);
        return -1;
    }
    if (stream > 0) {
        if (p->stream_consumer[stream] == 2) {
            pthread_mutex_unlock(&proc_registry_lock);
            return -1;
        }
        p->stream_consumer[stream] = 1;
    }
    /* Serialize operations per stream so concurrent writers cannot interleave. */
    p->stream_users[stream] = 1;
    *fd = p->stream_fd[stream];
    pthread_mutex_unlock(&proc_registry_lock);
    return 0;
}

static void proc_stream_release(FlatNativeCtx *ctx, uint64_t id, int stream) {
    ProcConfig *p;
    pthread_mutex_lock(&proc_registry_lock);
    p = proc_find(proc_registry_get(ctx, 0), id);
    if (p && p->stream_users[stream]) p->stream_users[stream]--;
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
}

static int proc_stream_result_string(FlatNativeCtx *ctx, const uint8_t *data, size_t len) {
    uint32_t ref;
    if (len <= FLAT_INLINE_STR_MAX)
        return flat_value_set_str_inline(ctx->out, (const char *)data, len);
    if (flat_pool_alloc_copy(ctx->pool, data, len, &ref) != 0) return -1;
    return flat_value_set_str_ref(ctx->out, ref);
}

int flat_native_proc_read(FlatNativeCtx *ctx) {
    uint64_t id;
    FlatValue v[3];
    int n = 0, stream, fd, rc;
    double max_num;
    size_t cap;
    uint8_t *buf;
    ssize_t got;
    char raw[FGIR_MAX_LINE];
    if (!ctx || !ctx->inner) return proc_fail(ctx, "proc.read.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 3, &n) != 0 || n != 3 ||
        proc_value_id(&v[0], &id) != 0 ||
        (stream = proc_stream_index(&v[1], ctx->pool, 0)) < 1 ||
        v[2].tag != VAL_NUMBER) {
        if (n) proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.read.args");
    }
    max_num = flat_number_as_f64(&v[2]);
    proc_release_values(ctx, v, n);
    if (!(max_num >= 1.0) || max_num > (double)FLAT_POOL_MAX_CHUNK ||
        max_num != (double)(size_t)max_num) return proc_fail(ctx, "proc.read.max-bytes");
    cap = (size_t)max_num;
    if (proc_stream_acquire(ctx, id, stream, &fd) != 0)
        return proc_fail(ctx, "proc.stream.not-open");
    buf = (uint8_t *)malloc(cap);
    if (!buf) { proc_stream_release(ctx, id, stream); return proc_fail(ctx, "proc.memory"); }
    do { got = read(fd, buf, cap); } while (got < 0 && errno == EINTR);
    if (got < 0) rc = -1;
    else if (got == 0) rc = flat_value_set_null(ctx->out);
    else rc = proc_stream_result_string(ctx, buf, (size_t)got);
    free(buf);
    proc_stream_release(ctx, id, stream);
    if (rc != 0) return proc_fail(ctx, "proc.read.failed");
    proc_ok(ctx);
    return 0;
}

static int proc_write_no_sigpipe(int fd, const uint8_t *data, size_t len, int *error_out) {
    sigset_t set, old, pending;
    struct timespec zero = {0, 0};
    int had_pending = 0, result = 0, saved_error = 0, mask_error;
    size_t off = 0;
    sigemptyset(&set);
    sigaddset(&set, SIGPIPE);
    mask_error = pthread_sigmask(SIG_BLOCK, &set, &old);
    if (mask_error != 0) { if (error_out) *error_out = mask_error; return -1; }
    if (sigpending(&pending) == 0) had_pending = sigismember(&pending, SIGPIPE);
    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n > 0) off += (size_t)n;
        else if (n < 0 && errno == EINTR) continue;
        else { result = -1; saved_error = errno; break; }
    }
    if (result != 0 && saved_error == EPIPE && !had_pending)
        (void)sigtimedwait(&set, NULL, &zero);
    (void)pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (error_out) *error_out = saved_error;
    return result;
}

int flat_native_proc_write(FlatNativeCtx *ctx) {
    uint64_t id;
    FlatValue v[2];
    int n = 0, fd, rc, write_error = 0;
    const uint8_t *data;
    size_t len;
    char raw[FGIR_MAX_LINE];
    if (!ctx || !ctx->inner) return proc_fail(ctx, "proc.write.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 ||
        proc_value_id(&v[0], &id) != 0 || proc_value_bytes(ctx, &v[1], &data, &len) != 0) {
        if (n) proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.write.args");
    }
    if (proc_stream_acquire(ctx, id, 0, &fd) != 0) {
        proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.stream.not-open");
    }
    rc = proc_write_no_sigpipe(fd, data, len, &write_error);
    proc_stream_release(ctx, id, 0);
    proc_release_values(ctx, v, n);
    if (rc != 0) return proc_fail(ctx, write_error == EPIPE ? "proc.write.broken-pipe" : "proc.write.failed");
    proc_ok(ctx);
    return flat_value_set_number(ctx->out, (double)len);
}

int flat_native_proc_close_stream(FlatNativeCtx *ctx) {
    uint64_t id;
    FlatValue v[2];
    int n = 0, stream, fd;
    ProcConfig *p;
    char raw[FGIR_MAX_LINE];
    if (!ctx || !ctx->inner) return proc_fail(ctx, "proc.closeStream.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 ||
        proc_value_id(&v[0], &id) != 0 ||
        (stream = proc_stream_index(&v[1], ctx->pool, 1)) < 0) {
        if (n) proc_release_values(ctx, v, n);
        return proc_fail(ctx, "proc.closeStream.args");
    }
    proc_release_values(ctx, v, n);
    pthread_mutex_lock(&proc_registry_lock);
    p = proc_find(proc_registry_get(ctx, 0), id);
    if (!p) { pthread_mutex_unlock(&proc_registry_lock); return proc_fail(ctx, "proc.process.unknown"); }
    if (p->stream_fd[stream] < 0 || p->stream_closing[stream]) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.stream.not-open");
    }
    p->stream_closing[stream] = 1;
    while (p->stream_users[stream] != 0)
        pthread_cond_wait(&proc_registry_cond, &proc_registry_lock);
    fd = p->stream_fd[stream];
    p->stream_fd[stream] = -1;
    p->stream_closing[stream] = 0;
    pthread_mutex_unlock(&proc_registry_lock);
    if (close(fd) != 0) return proc_fail(ctx, "proc.closeStream.failed");
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}


static int proc_signal_from_value(FlatNativeCtx *ctx, const FlatValue *v, int *out) {
    double number;
    char *name = NULL;
    const char *n;
    if (!ctx || !v || !out) return -1;
    if (v->tag == VAL_NUMBER) {
        number = flat_number_as_f64(v);
        if (!(number >= 0.0) || number > 64.0 || number != (double)(int)number) return -1;
#ifdef NSIG
        if (number >= (double)NSIG) return -1;
#endif
        *out = (int)number;
        return 0;
    }
    if (proc_value_string(ctx, v, &name) != 0) return -1;
    n = name;
    if (strncmp(n, "SIG", 3) == 0) n += 3;
#define PROC_SIG_NAME(text, value) if (strcmp(n, text) == 0) { *out = value; free(name); return 0; }
    PROC_SIG_NAME("HUP", SIGHUP)
    PROC_SIG_NAME("INT", SIGINT)
    PROC_SIG_NAME("QUIT", SIGQUIT)
    PROC_SIG_NAME("ILL", SIGILL)
    PROC_SIG_NAME("ABRT", SIGABRT)
    PROC_SIG_NAME("FPE", SIGFPE)
    PROC_SIG_NAME("KILL", SIGKILL)
    PROC_SIG_NAME("SEGV", SIGSEGV)
    PROC_SIG_NAME("PIPE", SIGPIPE)
    PROC_SIG_NAME("ALRM", SIGALRM)
    PROC_SIG_NAME("TERM", SIGTERM)
#ifdef SIGUSR1
    PROC_SIG_NAME("USR1", SIGUSR1)
#endif
#ifdef SIGUSR2
    PROC_SIG_NAME("USR2", SIGUSR2)
#endif
#ifdef SIGCHLD
    PROC_SIG_NAME("CHLD", SIGCHLD)
#endif
#ifdef SIGCONT
    PROC_SIG_NAME("CONT", SIGCONT)
#endif
#ifdef SIGSTOP
    PROC_SIG_NAME("STOP", SIGSTOP)
#endif
#ifdef SIGTSTP
    PROC_SIG_NAME("TSTP", SIGTSTP)
#endif
#ifdef SIGTTIN
    PROC_SIG_NAME("TTIN", SIGTTIN)
#endif
#ifdef SIGTTOU
    PROC_SIG_NAME("TTOU", SIGTTOU)
#endif
#undef PROC_SIG_NAME
    free(name);
    return -1;
}

static int proc_send_signal(FlatNativeCtx *ctx, int fixed_signal) {
    uint64_t id;
    int sig = fixed_signal, done = 0, rc;
    ProcConfig *p;
    if (fixed_signal < 0) {
        FlatValue v[2];
        int n = 0;
        char raw[FGIR_MAX_LINE];
        if (!ctx || !ctx->inner) return proc_fail(ctx, "proc.signal.args");
        snprintf(raw, sizeof raw, "%s", ctx->inner);
        if (proc_parse_values(ctx, raw, v, 2, &n) != 0 || n != 2 ||
            proc_value_id(&v[0], &id) != 0 || proc_signal_from_value(ctx, &v[1], &sig) != 0) {
            if (n) proc_release_values(ctx, v, n);
            return proc_fail(ctx, "proc.signal.args");
        }
        proc_release_values(ctx, v, n);
    } else if (proc_parse_one_id(ctx, &id) != 0) {
        return proc_fail(ctx, "proc.signal.args");
    }

    pthread_mutex_lock(&proc_registry_lock);
    p = proc_find(proc_registry_get(ctx, 0), id);
    if (!p) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.unknown");
    }
    if (p->starting || !p->has_run) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.not-started");
    }
    if (p->wait_in_progress || proc_reap(p, 0, &done) != 0) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.signal.status-failed");
    }
    if (done || !p->running || p->os_pid <= 0) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.not-running");
    }
    rc = kill(p->os_pid, sig);
    pthread_mutex_unlock(&proc_registry_lock);
    if (rc != 0) return proc_fail(ctx, errno == ESRCH ? "proc.process.not-running" :
                                  errno == EPERM ? "proc.signal.permission" : "proc.signal.failed");
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_terminate(FlatNativeCtx *ctx) { return proc_send_signal(ctx, SIGTERM); }
int flat_native_proc_kill(FlatNativeCtx *ctx) { return proc_send_signal(ctx, SIGKILL); }
int flat_native_proc_signal(FlatNativeCtx *ctx) { return proc_send_signal(ctx, -1); }

static uint64_t proc_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static void proc_pause_10ms(void) {
    struct timespec pause = {0, 10000000};
    while (nanosleep(&pause, &pause) != 0 && errno == EINTR) {}
}

static int proc_close_common(FlatNativeCtx *ctx, int forced) {
    uint64_t id, timeout_ms = 5000, deadline = 0;
    ProcRegistry *r;
    ProcConfig **link, *p;
    FlatValue values[2];
    int n = 0, done = 0, join_thread = 0, signal_rc = 0;
    char raw[FGIR_MAX_LINE];

    if (!ctx || !ctx->inner) return proc_fail(ctx, forced ? "proc.forceClose.args" : "proc.close.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (proc_parse_values(ctx, raw, values, 2, &n) != 0 ||
        n < 1 || n > (forced ? 1 : 2) ||
        proc_value_id(&values[0], &id) != 0) {
        if (n) proc_release_values(ctx, values, n);
        return proc_fail(ctx, forced ? "proc.forceClose.args" : "proc.close.args");
    }
    if (!forced && n == 2) {
        double number;
        if (values[1].tag != VAL_NUMBER) {
            proc_release_values(ctx, values, n);
            return proc_fail(ctx, "proc.close.timeout.args");
        }
        number = flat_number_as_f64(&values[1]);
        if (!(number >= 0.0) || number > 86400000.0 || number != (double)(uint64_t)number) {
            proc_release_values(ctx, values, n);
            return proc_fail(ctx, "proc.close.timeout.range");
        }
        timeout_ms = (uint64_t)number;
    }
    proc_release_values(ctx, values, n);

    pthread_mutex_lock(&proc_registry_lock);
    r = proc_registry_get(ctx, 0);
    if (!r) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.unknown");
    }
    for (link = &r->processes; *link && (*link)->id != id; link = &(*link)->next) {}
    p = *link;
    if (!p || p->closing) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.unknown");
    }
    if (p->pipe_group_id) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.in-pipe-group");
    }
    if (p->starting || p->wait_in_progress || p->stream_users[0] ||
        p->stream_closing[0] ||
        (p->stream_consumer[1] == 1 && p->stream_users[1]) ||
        (p->stream_consumer[2] == 1 && p->stream_users[2]) ||
        p->stream_closing[1] || p->stream_closing[2]) {
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, "proc.process.active");
    }

    if (p->has_run) {
        if (proc_reap(p, 0, &done) != 0) {
            pthread_mutex_unlock(&proc_registry_lock);
            return proc_fail(ctx, "proc.close.status-failed");
        }
    } else {
        done = 1;
    }

    p->closing = 1;
    if (p->has_run && !done && p->running) {
        signal_rc = kill(p->os_pid, forced ? SIGKILL : SIGTERM);
        if (signal_rc != 0 && errno != ESRCH) {
            p->closing = 0;
            pthread_cond_broadcast(&proc_registry_cond);
            pthread_mutex_unlock(&proc_registry_lock);
            return proc_fail(ctx, forced ? "proc.forceClose.signal-failed" : "proc.close.signal-failed");
        }
    }
    if (!forced && !done) {
        uint64_t now = proc_monotonic_ms();
        if (!now) {
            p->closing = 0;
            pthread_cond_broadcast(&proc_registry_cond);
            pthread_mutex_unlock(&proc_registry_lock);
            return proc_fail(ctx, "proc.close.clock-failed");
        }
        deadline = now + timeout_ms;
        pthread_mutex_unlock(&proc_registry_lock);

        for (;;) {
            pthread_mutex_lock(&proc_registry_lock);
            if (p->exit_valid) done = 1;
            else if (proc_reap(p, 0, &done) != 0) {
                p->closing = 0;
                pthread_cond_broadcast(&proc_registry_cond);
                pthread_mutex_unlock(&proc_registry_lock);
                return proc_fail(ctx, "proc.close.wait-failed");
            }
            pthread_mutex_unlock(&proc_registry_lock);
            if (done) break;
            now = proc_monotonic_ms();
            if (!now || now >= deadline) {
                pthread_mutex_lock(&proc_registry_lock);
                p->closing = 0;
                pthread_cond_broadcast(&proc_registry_cond);
                pthread_mutex_unlock(&proc_registry_lock);
                return proc_fail(ctx, "proc.close.timeout");
            }
            proc_pause_10ms();
        }
        pthread_mutex_lock(&proc_registry_lock);
    } else if (forced && !done) {
        pthread_mutex_unlock(&proc_registry_lock);
        for (;;) {
            pthread_mutex_lock(&proc_registry_lock);
            if (p->exit_valid) done = 1;
            else if (proc_reap(p, 0, &done) != 0) {
                p->closing = 0;
                pthread_cond_broadcast(&proc_registry_cond);
                pthread_mutex_unlock(&proc_registry_lock);
                return proc_fail(ctx, "proc.forceClose.wait-failed");
            }
            pthread_mutex_unlock(&proc_registry_lock);
            if (done) break;
            proc_pause_10ms();
        }
        pthread_mutex_lock(&proc_registry_lock);
    }

    /* The child is now reaped (or was never started). Stop the monitor before
       releasing its ProcConfig and any parent-side stream descriptors. */
    p->event_stop = 1;
    pthread_cond_broadcast(&proc_registry_cond);
    join_thread = p->event_thread_started;
    pthread_mutex_unlock(&proc_registry_lock);

    if (join_thread && pthread_join(p->event_thread, NULL) != 0) {
        pthread_mutex_lock(&proc_registry_lock);
        p->closing = 0;
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, forced ? "proc.forceClose.event-join-failed" : "proc.close.event-join-failed");
    }

    pthread_mutex_lock(&proc_registry_lock);
    if (join_thread) p->event_thread_started = 0;
    for (link = &r->processes; *link && *link != p; link = &(*link)->next) {}
    if (*link != p || p->stream_users[0] || p->stream_users[1] || p->stream_users[2]) {
        p->closing = 0;
        pthread_cond_broadcast(&proc_registry_cond);
        pthread_mutex_unlock(&proc_registry_lock);
        return proc_fail(ctx, forced ? "proc.forceClose.active" : "proc.close.active");
    }
    *link = p->next;
    pthread_cond_broadcast(&proc_registry_cond);
    pthread_mutex_unlock(&proc_registry_lock);
    proc_config_free(p);
    proc_ok(ctx);
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_proc_close(FlatNativeCtx *ctx) { return proc_close_common(ctx, 0); }
int flat_native_proc_force_close(FlatNativeCtx *ctx) { return proc_close_common(ctx, 1); }

#else
void flat_native_proc_owner_destroy(void *owner) { (void)owner; }
int flat_native_proc_runtime_drain(void *runtime) { (void)runtime; return 0; }
int flat_native_proc_runtime_cancel(void *runtime) { (void)runtime; return 0; }
int flat_native_proc_runtime_poll(void *runtime) { (void)runtime; return 0; }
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
int flat_native_proc_run(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_wait(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_try_wait(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_has_run(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_is_running(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_exit_code(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_pid(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_pipe_to(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_add_pipe_to(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_run_pipe(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_wait_pipe(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_pipe_exit_code(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_close_pipe(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_force_close_pipe(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_read(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_write(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_close_stream(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_terminate(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_kill(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_signal(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_close(FlatNativeCtx *ctx) { (void)ctx; return -1; }
int flat_native_proc_force_close(FlatNativeCtx *ctx) { (void)ctx; return -1; }
#endif
