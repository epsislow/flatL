#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_runtime.h"
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"
#include "flat_uibash_event.h"
#include "flat_runtime_event.h"
#include "flat_uibash_input.h"
#include "flat_uibash_output.h"
#include "flat_uibash_redraw.h"
#include "flat_number.h"
#include "flat_task_native.h"
#include <stdlib.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

static atomic_int g_uibash_debug_state = ATOMIC_VAR_INIT(-1);

static int uibash_debug_enabled(void) {
    int state = atomic_load_explicit(&g_uibash_debug_state, memory_order_acquire);
    if (state < 0) {
        const char *env = getenv("FLAT_UIBASH_DEBUG");
        int expected = -1;
        int detected = (env != NULL && env[0] == '1' && env[1] == '\0') ? 1 : 0;
        atomic_compare_exchange_strong_explicit(&g_uibash_debug_state, &expected, detected,
                                                memory_order_release, memory_order_relaxed);
        state = atomic_load_explicit(&g_uibash_debug_state, memory_order_acquire);
    }
    return state == 1;
}

#define UIBASH_DBG(...) do { \
    if (uibash_debug_enabled()) { \
        fprintf(stderr, "[uibash-debug] " __VA_ARGS__); \
        fflush(stderr); \
    } \
} while (0)

static int uibash_fail(FlatNativeCtx *ctx, const char *reason) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx && reason) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", reason);
    return -1;
}

static FlatRuntime *uibash_runtime(FlatNativeCtx *ctx) {
    return ctx ? (FlatRuntime *)ctx->runtime_context : NULL;
}

static int uibash_parse_term_id(FlatNativeCtx *ctx, const char *expr, uint32_t *out_id) {
    FlatValue value;
    double number;

    if (!ctx || !expr || !out_id || flat_native_parse_expr(ctx, expr, &value) != 0 ||
        value.tag != VAL_NUMBER) {
        return -1;
    }
    number = flat_number_as_f64(&value);
    if (!(number >= 1.0) || number > (double)UINT32_MAX ||
        number != (double)(uint32_t)number) {
        return -1;
    }
    *out_id = (uint32_t)number;
    return 0;
}

static int uibash_prepare(FlatNativeCtx *ctx, FlatRuntime **out_runtime,
                          FlatUibashCore **out_core) {
    FlatRuntime *runtime = uibash_runtime(ctx);
    FlatUibashCore *core;

    if (!ctx || !ctx->out || !ctx->io_status || !runtime) {
        return uibash_fail(ctx, "uibash.runtime.context");
    }
    core = flat_runtime_uibash_core(runtime);
    if (!core) return uibash_fail(ctx, "uibash.runtime.core");
    *out_runtime = runtime;
    *out_core = core;
    return 0;
}


static int uibash_split_args(char *buf, char **parts, int max_parts, int *out_count) {
    int count = 0, depth = 0;
    char quote = 0, *p, *start = buf;
    if (!buf || !parts || max_parts <= 0 || !out_count) return -1;
    for (p = buf; *p; ++p) {
        if (quote) {
            if (*p == quote && (p == buf || p[-1] != '\\')) quote = 0;
            continue;
        }
        if (*p == '\'' || *p == '"') quote = *p;
        else if (*p == '(' || *p == '[' || *p == '{') depth++;
        else if ((*p == ')' || *p == ']' || *p == '}') && depth > 0) depth--;
        else if (*p == ',' && depth == 0) {
            *p = '\0';
            if (count >= max_parts) return -1;
            parts[count++] = flat_native_trim(start);
            start = p + 1;
        }
    }
    if (quote || depth != 0 || count >= max_parts) return -1;
    if (*flat_native_trim(start) || count) parts[count++] = flat_native_trim(start);
    *out_count = count;
    return 0;
}

static int uibash_parse_event(FlatNativeCtx *ctx, const char *expr,
                              char *out, size_t out_size) {
    FlatValue value;
    int rc;
    memset(&value, 0, sizeof value);
    if (flat_native_parse_rhs(ctx, expr, &value) != 0) return -1;
    rc = flat_value_get_cstr(&value, ctx->pool, out, out_size);
    flat_native_parse_rhs_release(ctx, &value);
    return rc;
}

int flat_native_uibash_on(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[FGIR_MAX_PARAMS + 4];
    char event_name[24], handler[FGIR_MAX_LABEL];
    FlatValue values[FGIR_MAX_PARAMS];
    FlatEventSubscriptionOptions options;
    uint32_t term_id;
    uint64_t subscription_id = 0;
    int count = 0, arg_count, parsed = 0, i, rc;
    memset(values, 0, sizeof values);
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->task_bridge || !ctx->task_bridge->spawn_for || !ctx->bc || !ctx->pool ||
        !ctx->coll || !ctx->file_tbl || !ctx->inner) return uibash_fail(ctx, "uibash.on.context");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, FGIR_MAX_PARAMS + 4, &count) != 0 ||
        count < 3 || count > FGIR_MAX_PARAMS + 3 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_event(ctx, parts[1], event_name, sizeof event_name) != 0 ||
        (strcmp(event_name, "key") != 0 && strcmp(event_name, "resize") != 0 &&
         strcmp(event_name, "eof") != 0 && strcmp(event_name, "draw") != 0) || strlen(parts[2]) >= sizeof handler) {
        return uibash_fail(ctx, "uibash.on.args");
    }
    snprintf(handler, sizeof handler, "%s", parts[2]);
    if (handler[0] != '#' || !handler[1] || strpbrk(handler, " \t\r\n"))
        return uibash_fail(ctx, "uibash.on.handler");
    /* The frame pump tracks one draw-handler completion watermark per session.
     * Other UIBASH events may have multiple subscribers. */
    if (strcmp(event_name, FLAT_UIBASH_EVENT_DRAW) == 0 &&
        flat_runtime_event_count_subscriptions(runtime, term_id,
            FLAT_UIBASH_EVENT_SOURCE_KIND, FLAT_UIBASH_EVENT_DRAW) != 0)
        return uibash_fail(ctx, "uibash.on.draw-already-registered");
    /* The event payload is a readiness marker (or draw generation). The
     * terminal ID is bound as the first user argument. */
    if (flat_native_parse_rhs(ctx, parts[0], &values[0]) != 0)
        return uibash_fail(ctx, "uibash.on.term");
    parsed = 1;
    arg_count = count - 3;
    if (arg_count + 1 >= FGIR_MAX_PARAMS) {
        flat_native_parse_rhs_release(ctx, &values[0]);
        return uibash_fail(ctx, "uibash.on.args");
    }
    for (i = 0; i < arg_count; ++i) {
        if (flat_native_parse_rhs(ctx, parts[i + 3], &values[i + 1]) != 0) {
            int j; for (j = 0; j < parsed; ++j) flat_native_parse_rhs_release(ctx, &values[j]);
            return uibash_fail(ctx, "uibash.on.value");
        }
        parsed++;
    }
    options.mode = FLAT_EVENT_DISPATCH_SERIAL;
    options.max_active = 1;
    options.queue_capacity = 1;
    /* State-like resize/EOF events keep the newest pending snapshot; key input
     * is already coalesced to one readiness edge by the session FIFO. */
    options.overflow = FLAT_EVENT_OVERFLOW_DROP_OLDEST;
    rc = ctx->task_bridge->spawn_for(ctx->task_bridge->user, ctx->task_bridge->task_id,
                                     ctx->bc, term_id, "uibash", "input", handler,
                                     values, (size_t)(arg_count + 1), ctx->coll, ctx->pool,
                                     ctx->file_tbl, &options, &subscription_id);
    for (i = 0; i < parsed; ++i) flat_native_parse_rhs_release(ctx, &values[i]);
    if (rc != 0 || !subscription_id) return uibash_fail(ctx, "uibash.on.subscribe");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_subscription_add(core, term_id, subscription_id);
    flat_runtime_scheduler_unlock(runtime);
    if (rc != 0) {
        if (ctx->task_bridge->cancel_for)
            (void)ctx->task_bridge->cancel_for(ctx->task_bridge->user,
                                               ctx->task_bridge->task_id, subscription_id);
        return uibash_fail(ctx, "uibash.on.session-closing");
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)subscription_id);
}

int flat_native_uibash_off(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint64_t subscription_id;
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->task_bridge || !ctx->task_bridge->cancel_for ||
        !ctx->task_bridge->event_wait || !ctx->inner)
        return uibash_fail(ctx, "uibash.off.args");
    {
        FlatValue value;
        double number;
        memset(&value, 0, sizeof value);
        if (flat_native_parse_rhs(ctx, ctx->inner, &value) != 0 || value.tag != VAL_NUMBER) {
            flat_native_parse_rhs_release(ctx, &value);
            return uibash_fail(ctx, "uibash.off.args");
        }
        number = flat_number_as_f64(&value);
        flat_native_parse_rhs_release(ctx, &value);
        if (!(number >= 1.0) || number > 9007199254740991.0 || number != (double)(uint64_t)number)
            return uibash_fail(ctx, "uibash.off.id");
        subscription_id = (uint64_t)number;
    }

    /* Stop accepting new events immediately, then cooperatively wait until any
     * already-dispatched handler has returned. stop_for() requires an idle
     * subscription and can fail in the normal race where wait() observes the
     * terminal stop just before the final key handler has settled. */
    UIBASH_DBG("off enter task=%llu sub=%llu\n",
               (unsigned long long)ctx->task_bridge->task_id,
               (unsigned long long)subscription_id);
    rc = ctx->task_bridge->cancel_for(ctx->task_bridge->user,
                                      ctx->task_bridge->task_id, subscription_id);
    UIBASH_DBG("off cancel rc=%d sub=%llu\n", rc,
               (unsigned long long)subscription_id);
    if (rc != 0) return uibash_fail(ctx, "uibash.off.subscription");
    rc = ctx->task_bridge->event_wait(ctx->task_bridge->user,
                                      ctx->task_bridge->task_id, subscription_id,
                                      FLAT_TASK_EVENT_WAIT_ALL, 0, 0, 0);
    UIBASH_DBG("off event_wait rc=%d sub=%llu\n", rc,
               (unsigned long long)subscription_id);
    if (rc == 1) {
        ctx->task_bridge->yield_requested = 1;
        ctx->task_bridge->retry_requested = 1;
        *ctx->io_status = FLAT_IO_OK;
        UIBASH_DBG("off yielding for active handlers sub=%llu\n",
                   (unsigned long long)subscription_id);
        return flat_value_set_bool(ctx->out, 0);
    }
    if (rc != 0) return uibash_fail(ctx, "uibash.off.handlers");

    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_subscription_remove(core, subscription_id);
    flat_runtime_scheduler_unlock(runtime);
    if (rc != 0) return uibash_fail(ctx, "uibash.off.ownership");
    UIBASH_DBG("off complete sub=%llu\n", (unsigned long long)subscription_id);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int uibash_parse_create_term_options(FlatNativeCtx *ctx, const char *expr,
                                             uint64_t *out_interval_ms) {
    FlatValue options;
    int count = 0, i, rc = -1;
    uint64_t interval_ms = 1000;

    memset(&options, 0, sizeof options);
    if (!expr || !*flat_native_trim((char *)expr)) {
        *out_interval_ms = interval_ms;
        return 0;
    }
    if (flat_native_parse_rhs(ctx, expr, &options) != 0 ||
        options.tag != VAL_OBJECT ||
        flat_obj_len(ctx->coll, options.u.coll_id, &count) != 0 || count > 1)
        goto done;
    for (i = 0; i < count; ++i) {
        const char *key = NULL;
        FlatValue value;
        double number;
        memset(&value, 0, sizeof value);
        if (flat_obj_entry_at(ctx->coll, options.u.coll_id, i, &key, &value) != 0 ||
            !key || strcmp(key, "redrawInterval") != 0 || value.tag != VAL_NUMBER)
            goto done;
        number = flat_number_as_f64(&value);
        if (!(number >= 0.0) || number != number ||
            number > 9007199254740991.0 || number != (double)(uint64_t)number)
            goto done;
        interval_ms = (uint64_t)number;
    }
    *out_interval_ms = interval_ms;
    rc = 0;
done:
    flat_native_parse_rhs_release(ctx, &options);
    return rc;
}

int flat_native_uibash_create_term(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id = 0;
    char inner[FGIR_MAX_LINE];
    uint64_t interval_ms = 1000;
    int rc;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    snprintf(inner, sizeof inner, "%s", ctx->inner ? ctx->inner : "");
    if (uibash_parse_create_term_options(ctx, inner, &interval_ms) != 0)
        return uibash_fail(ctx, "uibash.createTerm.args");

    /* Runtime-owned Core operations are serialized with the runtime scheduler. */
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_create(core, &term_id);
    if (rc == 0) rc = flat_uibash_redraw_set_interval(core, term_id, interval_ms);
    flat_runtime_scheduler_unlock(runtime);
    if (rc != 0) return uibash_fail(ctx, "uibash.createTerm.failed");

    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)term_id);
}

int flat_native_uibash_term_exists(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int exists;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0) {
        return uibash_fail(ctx, "uibash.termExists.args");
    }

    flat_runtime_scheduler_lock(runtime);
    exists = flat_uibash_term_exists(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, exists);
}

int flat_native_uibash_destroy_term(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int destroyed;
    int rc;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0) {
        return uibash_fail(ctx, "uibash.destroyTerm.args");
    }

    {
        uint64_t *subscriptions = NULL;
        size_t subscription_count = 0, i;
        int close_state;
        flat_runtime_scheduler_lock(runtime);
        if (!flat_uibash_term_exists(core, term_id)) {
            flat_runtime_scheduler_unlock(runtime);
            *ctx->io_status = FLAT_IO_OK;
            return flat_value_set_bool(ctx->out, 0);
        }
        rc = flat_uibash_terminal_release(core, term_id);
        close_state = rc < 0 ? -1 : flat_uibash_term_subscription_begin_close(
            core, term_id, &subscriptions, &subscription_count);
        flat_runtime_scheduler_unlock(runtime);
        if (close_state < 0) {
            free(subscriptions);
            return uibash_fail(ctx, "uibash.destroyTerm.terminal_restore");
        }
        if (subscription_count && (!ctx->task_bridge || !ctx->task_bridge->cancel_for ||
                                   !ctx->task_bridge->event_wait)) {
            free(subscriptions);
            return uibash_fail(ctx, "uibash.destroyTerm.task-bridge");
        }
        if (close_state == 0) {
            for (i = 0; i < subscription_count; ++i) {
                if (ctx->task_bridge->cancel_for(ctx->task_bridge->user,
                                                 ctx->task_bridge->task_id,
                                                 subscriptions[i]) != 0) {
                    free(subscriptions);
                    return uibash_fail(ctx, "uibash.destroyTerm.subscriptions");
                }
            }
        }
        for (i = 0; i < subscription_count; ++i) {
            rc = ctx->task_bridge->event_wait(ctx->task_bridge->user,
                                              ctx->task_bridge->task_id,
                                              subscriptions[i],
                                              FLAT_TASK_EVENT_WAIT_ALL, 0, 0, 0);
            if (rc == 1) {
                ctx->task_bridge->yield_requested = 1;
                ctx->task_bridge->retry_requested = 1;
                free(subscriptions);
                *ctx->io_status = FLAT_IO_OK;
                return flat_value_set_bool(ctx->out, 0);
            }
            if (rc != 0) {
                free(subscriptions);
                return uibash_fail(ctx, "uibash.destroyTerm.handlers");
            }
        }
        free(subscriptions);
        flat_runtime_scheduler_lock(runtime);
        destroyed = flat_uibash_term_destroy(core, term_id) == 0;
        flat_runtime_scheduler_unlock(runtime);
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, destroyed);
}

static int uibash_term_transition(FlatNativeCtx *ctx, int entering) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int rc;
    int entered = 0;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0) {
        return uibash_fail(ctx, entering ? "uibash.enter.args" : "uibash.exit.args");
    }

    flat_runtime_scheduler_lock(runtime);
    if (entering) {
        unsigned rows = 0, columns = 0;
        rc = flat_uibash_terminal_acquire(core, term_id);
        if (rc == 0) {
            /* Enter starts a fresh observation epoch and clears cached size. */
            rc = flat_uibash_term_enter(core, term_id);
            if (rc == 0) {
                entered = 1;
                /* Read dimensions only after enter(), otherwise its reset above
                 * would erase the size published by the backend. */
                rc = flat_uibash_terminal_get_size(core, term_id, &rows, &columns);
                if (rc > 0) {
                    rc = flat_uibash_term_set_size(core, term_id, rows, columns);
                } else if (rc == 0) {
                    /* The first scheduler poll will publish a late xterm size. */
                    rc = 0;
                }
            }
            if (rc != 0) {
                if (entered) (void)flat_uibash_term_exit(core, term_id);
                (void)flat_uibash_terminal_release(core, term_id);
            }
        }
    } else {
        /* Preserve buffered output on normal exit. flush() remains available
         * for interactive programs that need immediate output. */
        while (flat_uibash_output_pending(core, term_id) != 0) {
            size_t written = 0;
            if (flat_uibash_output_flush(core, term_id, &written) != 0 || written == 0) {
                flat_runtime_scheduler_unlock(runtime);
                return uibash_fail(ctx, "uibash.exit.output_flush");
            }
        }
        rc = flat_uibash_terminal_release(core, term_id);
        if (rc < 0) {
            flat_runtime_scheduler_unlock(runtime);
            return uibash_fail(ctx, "uibash.exit.terminal_restore");
        }
        if (rc == 1) rc = flat_uibash_term_exit(core, term_id);
        else rc = -1;
    }
    flat_runtime_scheduler_unlock(runtime);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc == 0);
}

int flat_native_uibash_enter(FlatNativeCtx *ctx) {
    return uibash_term_transition(ctx, 1);
}

int flat_native_uibash_exit(FlatNativeCtx *ctx) {
    return uibash_term_transition(ctx, 0);
}


/* Perform one nonblocking terminal poll and publish a coalesced UDE input edge.
 * Return flags: DATA=1, RESIZE=2, EOF=4. Backend errors are reported as native errors. */
/* wait() cooperatively parks the calling task and retries this native instruction
 * until stop() marks the session. The short scheduler sleep also allows the
 * existing runtime input pump and SERIAL key handlers to run; no thread or
 * independent event loop is introduced. */
int flat_native_uibash_wait(FlatNativeCtx *ctx) {
    static uint64_t wait_probe_count;
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int stopped;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0 ||
        !ctx->task_bridge || !ctx->task_bridge->sleep)
        return uibash_fail(ctx, "uibash.wait.args");
    flat_runtime_scheduler_lock(runtime);
    stopped = flat_uibash_term_is_stopped(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    ++wait_probe_count;
    if (uibash_debug_enabled() &&
        (wait_probe_count == 1 || (wait_probe_count % 100u) == 0u || stopped != 0)) {
        UIBASH_DBG("wait task=%llu term=%u stopped=%d probe=%llu\n",
                   (unsigned long long)ctx->task_bridge->task_id, (unsigned)term_id,
                   stopped, (unsigned long long)wait_probe_count);
    }
    if (stopped < 0) return uibash_fail(ctx, "uibash.wait.session");
    if (!stopped) {
        int rc = ctx->task_bridge->sleep(ctx->task_bridge->user,
                                         ctx->task_bridge->task_id, 10);
        if (rc < 0) return uibash_fail(ctx, "uibash.wait.sleep");
        ctx->task_bridge->retry_requested = 1;
        ctx->task_bridge->yield_requested = 1;
    }
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_stop(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int rc;
    int stopped_after;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.stop.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_stop(core, term_id);
    stopped_after = flat_uibash_term_is_stopped(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    UIBASH_DBG("stop task=%llu term=%u rc=%d stopped_after=%d\n",
               (unsigned long long)(ctx->task_bridge ? ctx->task_bridge->task_id : 0),
               (unsigned)term_id, rc, stopped_after);
    if (rc != 0) return uibash_fail(ctx, "uibash.stop.session");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_poll_input(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    unsigned terminal_events = 0;
    size_t bytes_read = 0;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0 ||
        !ctx->coll || !ctx->pool) return uibash_fail(ctx, "uibash.pollInput.args");
    if (flat_uibash_event_poll_input(runtime, core, term_id, ctx->coll, ctx->pool,
                                     ctx->file_tbl, &terminal_events, &bytes_read) != 0)
        return uibash_fail(ctx, "uibash.pollInput.failed");
    (void)bytes_read;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)terminal_events);
}

/* Public UIBASH key names. Numeric decoder values never escape the native API. */
static const char *uibash_key_name(uint32_t code) {
    switch (code) {
        case FLAT_UIBASH_KEY_ENTER: return "enter";
        case FLAT_UIBASH_KEY_TAB: return "tab";
        case FLAT_UIBASH_KEY_BACKSPACE: return "backsp";
        case FLAT_UIBASH_KEY_ESCAPE: return "esc";
        case FLAT_UIBASH_KEY_UP: return "arrowup";
        case FLAT_UIBASH_KEY_DOWN: return "arrowdown";
        case FLAT_UIBASH_KEY_LEFT: return "arrowleft";
        case FLAT_UIBASH_KEY_RIGHT: return "arrowright";
        case FLAT_UIBASH_KEY_HOME: return "home";
        case FLAT_UIBASH_KEY_END: return "end";
        case FLAT_UIBASH_KEY_DELETE: return "delete";
        case FLAT_UIBASH_KEY_CTRL: return "ctrl";
        case FLAT_UIBASH_KEY_ALT: return "alt";
        case FLAT_UIBASH_KEY_F1: return "f1";
        case FLAT_UIBASH_KEY_F2: return "f2";
        case FLAT_UIBASH_KEY_F3: return "f3";
        case FLAT_UIBASH_KEY_F4: return "f4";
        case FLAT_UIBASH_KEY_F5: return "f5";
        case FLAT_UIBASH_KEY_F6: return "f6";
        case FLAT_UIBASH_KEY_F7: return "f7";
        case FLAT_UIBASH_KEY_F8: return "f8";
        case FLAT_UIBASH_KEY_F9: return "f9";
        case FLAT_UIBASH_KEY_F10: return "f10";
        case FLAT_UIBASH_KEY_F11: return "f11";
        case FLAT_UIBASH_KEY_F12: return "f12";
        default: return NULL;
    }
}

/* Pop one decoded key. Empty FIFO is represented by null, not an error. */
int flat_native_uibash_next_key(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    FlatUibashKey key;
    const char *name;
    char character[2];
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.nextKey.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_input_next(core, term_id, &key);
    flat_runtime_scheduler_unlock(runtime);
    if (rc < 0) return uibash_fail(ctx, "uibash.nextKey.session");
    *ctx->io_status = FLAT_IO_OK;
    if (rc == 0) return flat_value_set_null(ctx->out);
    name = uibash_key_name(key.code);
    if (name) return flat_value_set_str_inline(ctx->out, name, strlen(name));
    if (key.code <= 0x7fu) {
        character[0] = (char)key.code;
        character[1] = '\0';
        return flat_value_set_str_inline(ctx->out, character, 1);
    }
    return uibash_fail(ctx, "uibash.nextKey.unsupportedKey");
}

/* Atomically acknowledge the current input edge. True means the handler must
 * continue draining; false means the FIFO was empty and the edge was cleared. */
int flat_native_uibash_input_finish(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.inputFinish.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_input_notification_finish(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    if (rc < 0) return uibash_fail(ctx, "uibash.inputFinish.state");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc != 0);
}

int flat_native_uibash_get_size(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id, list_id;
    unsigned rows = 0, columns = 0;
    FlatValue items[2];
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || !ctx->coll || !ctx->pool ||
        uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.getSize.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_get_size(core, term_id, &rows, &columns);
    flat_runtime_scheduler_unlock(runtime);
    if (rc < 0) return uibash_fail(ctx, "uibash.getSize.session");
    *ctx->io_status = FLAT_IO_OK;
    if (rc == 0) return flat_value_set_null(ctx->out);
    if (flat_value_set_number(&items[0], (double)rows) != 0 ||
        flat_value_set_number(&items[1], (double)columns) != 0 ||
        flat_list_build(ctx->coll, ctx->pool, items, 2, &list_id) != 0)
        return uibash_fail(ctx, "uibash.getSize.memory");
    return flat_value_set_list(ctx->out, list_id);
}

int flat_native_uibash_is_eof(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.isEof.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_is_eof(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    if (rc < 0) return uibash_fail(ctx, "uibash.isEof.session");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, rc != 0);
}

static int uibash_parse_text(FlatNativeCtx *ctx, const char *expr,
                             char *out, size_t out_size) {
    FlatValue value;
    int rc;
    memset(&value, 0, sizeof value);
    if (!ctx || !expr || !out || out_size == 0 ||
        flat_native_parse_rhs(ctx, expr, &value) != 0) return -1;
    if (value.tag != VAL_STR_INLINE && value.tag != VAL_STR_REF) {
        flat_native_parse_rhs_release(ctx, &value);
        return -1;
    }
    rc = flat_value_get_cstr(&value, ctx->pool, out, out_size);
    flat_native_parse_rhs_release(ctx, &value);
    return rc;
}

static int uibash_parse_bool(FlatNativeCtx *ctx, const char *expr, int *out_value) {
    FlatValue value;
    if (!ctx || !expr || !out_value) return -1;
    memset(&value, 0, sizeof value);
    if (flat_native_parse_rhs(ctx, expr, &value) != 0) return -1;
    if (value.tag != VAL_BOOL) {
        flat_native_parse_rhs_release(ctx, &value);
        return -1;
    }
    *out_value = value.u.boolean != 0;
    flat_native_parse_rhs_release(ctx, &value);
    return 0;
}

static int uibash_output_append_checked(FlatNativeCtx *ctx, FlatRuntime *runtime,
                                        FlatUibashCore *core, uint32_t term_id,
                                        const void *bytes, size_t length) {
    uint32_t active_term = 0;
    int active, rc;
    flat_runtime_scheduler_lock(runtime);
    active = flat_uibash_terminal_active(core, &active_term);
    if (active != 1 || active_term != term_id ||
        !flat_uibash_term_exists(core, term_id)) {
        flat_runtime_scheduler_unlock(runtime);
        return uibash_fail(ctx, "uibash.output.terminal-not-active");
    }
    rc = flat_uibash_output_append(core, term_id, bytes, length);
    if (rc == 0 && length != 0)
        rc = flat_uibash_redraw_invalidate(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    if (rc == -2) return uibash_fail(ctx, "uibash.output.buffer-limit");
    if (rc != 0) return uibash_fail(ctx, "uibash.output.append");
    return 0;
}

static int uibash_validate_position(FlatUibashCore *core, uint32_t term_id,
                                    uint32_t x, uint32_t y) {
    unsigned rows = 0, columns = 0;
    int rc = flat_uibash_terminal_get_size(core, term_id, &rows, &columns);
    if (rc != 1) return -1;
    return (x >= 1 && x <= columns && y >= 1 && y <= rows) ? 0 : -1;
}

int flat_native_uibash_write(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[3], text[FGIR_MAX_LINE];
    uint32_t term_id;
    int count;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.write.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 3, &count) != 0 || count != 2 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_text(ctx, parts[1], text, sizeof text) != 0)
        return uibash_fail(ctx, "uibash.write.args");
    if (uibash_output_append_checked(ctx, runtime, core, term_id, text, strlen(text)) != 0)
        return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_write_at(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[5], text[FGIR_MAX_LINE], output[FGIR_MAX_LINE + 32];
    uint32_t term_id, x, y;
    int count, prefix_length;
    size_t text_length;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.writeAt.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 5, &count) != 0 || count != 4 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_term_id(ctx, parts[1], &x) != 0 ||
        uibash_parse_term_id(ctx, parts[2], &y) != 0 ||
        uibash_parse_text(ctx, parts[3], text, sizeof text) != 0)
        return uibash_fail(ctx, "uibash.writeAt.args");
    if (uibash_validate_position(core, term_id, x, y) != 0)
        return uibash_fail(ctx, "uibash.writeAt.position");
    prefix_length = snprintf(output, sizeof output, "\033[%u;%uH", (unsigned)y, (unsigned)x);
    text_length = strlen(text);
    if (prefix_length < 0 || (size_t)prefix_length + text_length >= sizeof output)
        return uibash_fail(ctx, "uibash.writeAt.length");
    memcpy(output + prefix_length, text, text_length);
    if (uibash_output_append_checked(ctx, runtime, core, term_id, output,
                                     (size_t)prefix_length + text_length) != 0)
        return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_move_cursor(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[4], sequence[32];
    uint32_t term_id, x, y;
    int count, length;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.moveCursor.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 4, &count) != 0 || count != 3 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_term_id(ctx, parts[1], &x) != 0 ||
        uibash_parse_term_id(ctx, parts[2], &y) != 0)
        return uibash_fail(ctx, "uibash.moveCursor.args");
    if (uibash_validate_position(core, term_id, x, y) != 0)
        return uibash_fail(ctx, "uibash.moveCursor.position");
    length = snprintf(sequence, sizeof sequence, "\033[%u;%uH", (unsigned)y, (unsigned)x);
    if (length < 0 || (size_t)length >= sizeof sequence ||
        uibash_output_append_checked(ctx, runtime, core, term_id, sequence, (size_t)length) != 0)
        return uibash_fail(ctx, "uibash.moveCursor.output");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int uibash_parse_signed_offset(FlatNativeCtx *ctx, const char *expr, int32_t *out_value) {
    FlatValue value;
    double number;
    if (!ctx || !expr || !out_value || flat_native_parse_expr(ctx, expr, &value) != 0 ||
        value.tag != VAL_NUMBER) return -1;
    number = flat_number_as_f64(&value);
    if (number < (double)INT32_MIN || number > (double)INT32_MAX ||
        number != (double)(int32_t)number) return -1;
    *out_value = (int32_t)number;
    return 0;
}

int flat_native_uibash_move_cursor_by(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[4], sequence[64];
    uint32_t term_id;
    int32_t dx, dy;
    int count, length = 0, n;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.moveCursorBy.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 4, &count) != 0 || count != 3 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_signed_offset(ctx, parts[1], &dx) != 0 ||
        uibash_parse_signed_offset(ctx, parts[2], &dy) != 0)
        return uibash_fail(ctx, "uibash.moveCursorBy.args");
    if (dy < 0) n = snprintf(sequence + length, sizeof sequence - (size_t)length,
                             "\033[%uA", (unsigned)(-(int64_t)dy));
    else if (dy > 0) n = snprintf(sequence + length, sizeof sequence - (size_t)length,
                                  "\033[%uB", (unsigned)dy);
    else n = 0;
    if (n < 0 || (size_t)n >= sizeof sequence - (size_t)length)
        return uibash_fail(ctx, "uibash.moveCursorBy.length");
    length += n;
    if (dx < 0) n = snprintf(sequence + length, sizeof sequence - (size_t)length,
                             "\033[%uD", (unsigned)(-(int64_t)dx));
    else if (dx > 0) n = snprintf(sequence + length, sizeof sequence - (size_t)length,
                                  "\033[%uC", (unsigned)dx);
    else n = 0;
    if (n < 0 || (size_t)n >= sizeof sequence - (size_t)length)
        return uibash_fail(ctx, "uibash.moveCursorBy.length");
    length += n;
    if (uibash_output_append_checked(ctx, runtime, core, term_id,
                                     sequence, (size_t)length) != 0)
        return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_clear_line(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[2], sequence[40];
    uint32_t term_id, y;
    unsigned rows = 0, columns = 0;
    int count, length, size_rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.clearLine.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 2, &count) != 0 || count != 2 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_term_id(ctx, parts[1], &y) != 0)
        return uibash_fail(ctx, "uibash.clearLine.args");
    size_rc = flat_uibash_terminal_get_size(core, term_id, &rows, &columns);
    if (size_rc != 1 || y > rows || columns == 0)
        return uibash_fail(ctx, "uibash.clearLine.position");
    length = snprintf(sequence, sizeof sequence, "\033[%u;1H\033[2K", (unsigned)y);
    if (length < 0 || (size_t)length >= sizeof sequence ||
        uibash_output_append_checked(ctx, runtime, core, term_id, sequence, (size_t)length) != 0)
        return uibash_fail(ctx, "uibash.clearLine.output");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_clear_screen(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    static const char sequence[] = "\033[2J\033[H";
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.clearScreen.args");
    if (uibash_output_append_checked(ctx, runtime, core, term_id, sequence,
                                     sizeof sequence - 1u) != 0) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_cursor(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[3];
    uint32_t term_id;
    int count, visible;
    const char *sequence;
    size_t length;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner) return uibash_fail(ctx, "uibash.cursor.args");
    snprintf(raw, sizeof raw, "%s", ctx->inner);
    if (uibash_split_args(raw, parts, 3, &count) != 0 || count != 2 ||
        uibash_parse_term_id(ctx, parts[0], &term_id) != 0 ||
        uibash_parse_bool(ctx, parts[1], &visible) != 0)
        return uibash_fail(ctx, "uibash.cursor.args");
    sequence = visible ? "\033[?25h" : "\033[?25l";
    length = 6;
    if (uibash_output_append_checked(ctx, runtime, core, term_id, sequence, length) != 0)
        return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

int flat_native_uibash_flush(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    size_t written = 0;
    int rc;
    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0)
        return uibash_fail(ctx, "uibash.flush.args");
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_output_flush(core, term_id, &written);
    flat_runtime_scheduler_unlock(runtime);
    if (rc != 0) return uibash_fail(ctx, "uibash.flush.failed");
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_number(ctx->out, (double)written);
}

/* UIBASH-v44: terminal SGR colors and text styles. */
static int uibash_color_code(FlatNativeCtx *ctx, const char *expr, int background,
                             char *out, size_t out_size) {
    FlatValue v, item;
    double n;
    int len = 0, i, rgb[3];
    char name[32];
    static const char *names[] = {"black","red","green","yellow","blue","magenta","cyan","white",
                                  "brightblack","brightred","brightgreen","brightyellow","brightblue","brightmagenta","brightcyan","brightwhite"};
    memset(&v, 0, sizeof v);
    if (flat_native_parse_expr(ctx, expr, &v) != 0) return -1;
    if (v.tag == VAL_STR_INLINE || v.tag == VAL_STR_REF) {
        if (flat_value_get_cstr(&v, ctx->pool, name, sizeof name) != 0) goto fail;
        for (i = 0; i < 16; ++i) if (strcmp(name, names[i]) == 0) break;
        if (i == 16) goto fail;
        if (i < 8) len = snprintf(out, out_size, "\033[%dm", (background ? 40 : 30) + i);
        else len = snprintf(out, out_size, "\033[%dm", (background ? 100 : 90) + i - 8);
    } else if (v.tag == VAL_NUMBER) {
        n = flat_number_as_f64(&v);
        if (n < 0 || n > 255 || n != (double)(int)n) goto fail;
        len = snprintf(out, out_size, "\033[%d;5;%dm", background ? 48 : 38, (int)n);
    } else if (v.tag == VAL_LIST) {
        if (flat_list_len(ctx->coll, v.u.coll_id, &len) != 0 || len != 3) goto fail;
        for (i = 0; i < 3; ++i) {
            if (flat_list_get(ctx->coll, v.u.coll_id, i, &item) != 0 || item.tag != VAL_NUMBER) goto fail;
            n = flat_number_as_f64(&item);
            if (n < 0 || n > 255 || n != (double)(int)n) goto fail;
            rgb[i] = (int)n;
        }
        len = snprintf(out, out_size, "\033[%d;2;%d;%d;%dm", background ? 48 : 38, rgb[0], rgb[1], rgb[2]);
    } else goto fail;
    flat_value_release(ctx->coll, ctx->pool, &v);
    return len >= 0 && (size_t)len < out_size ? len : -1;
fail:
    flat_value_release(ctx->coll, ctx->pool, &v);
    return -1;
}

static int uibash_style_code(const char *style, int enable) {
    static const char *names[] = {"bold","dim","italic","underline","blink","reverse","hidden","strikethrough"};
    static const int on[] = {1,2,3,4,5,7,8,9};
    static const int off[] = {22,22,23,24,25,27,28,29};
    int i;
    for (i = 0; i < 8; ++i) if (strcmp(style, names[i]) == 0) return enable ? on[i] : off[i];
    return -1;
}

static int uibash_emit_sgr(FlatNativeCtx *ctx, FlatRuntime *runtime, FlatUibashCore *core,
                           uint32_t term_id, const char *seq, size_t n) {
    if (uibash_output_append_checked(ctx, runtime, core, term_id, seq, n) != 0) return -1;
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, 1);
}

static int uibash_color_native(FlatNativeCtx *ctx, int mode) {
    FlatRuntime *runtime; FlatUibashCore *core;
    char raw[FGIR_MAX_LINE], *parts[3], seq[96]; uint32_t term; int count, n;
    static const char *reset[] = {"\033[39m","\033[49m","\033[39;49m"};
    if (uibash_prepare(ctx,&runtime,&core)!=0 || !ctx->inner) return uibash_fail(ctx,"uibash.color.args");
    snprintf(raw,sizeof raw,"%s",ctx->inner);
    if (mode < 3) {
        if (uibash_split_args(raw,parts,3,&count)!=0 || count!=2 || uibash_parse_term_id(ctx,parts[0],&term)!=0 ||
            (n=uibash_color_code(ctx,parts[1],mode==1,seq,sizeof seq))<0) return uibash_fail(ctx,"uibash.color.value");
    } else {
        if (uibash_parse_term_id(ctx,raw,&term)!=0) return uibash_fail(ctx,"uibash.color.args");
        n=(int)strlen(reset[mode-3]); memcpy(seq,reset[mode-3],(size_t)n);
    }
    return uibash_emit_sgr(ctx,runtime,core,term,seq,(size_t)n);
}
int flat_native_uibash_set_fg(FlatNativeCtx *c){return uibash_color_native(c,0);}
int flat_native_uibash_set_bg(FlatNativeCtx *c){return uibash_color_native(c,1);}
int flat_native_uibash_reset_fg(FlatNativeCtx *c){return uibash_color_native(c,3);}
int flat_native_uibash_reset_bg(FlatNativeCtx *c){return uibash_color_native(c,4);}
int flat_native_uibash_reset_colors(FlatNativeCtx *c){return uibash_color_native(c,5);}

static int uibash_style_native(FlatNativeCtx *ctx, int mode) {
    FlatRuntime *runtime; FlatUibashCore *core; char raw[FGIR_MAX_LINE], *parts[2], seq[256];
    uint32_t term; int count, n=0, i, len, code, rc; FlatValue v, item; char style[32];
    if (uibash_prepare(ctx,&runtime,&core)!=0 || !ctx->inner) return uibash_fail(ctx,"uibash.style.args");
    snprintf(raw,sizeof raw,"%s",ctx->inner);
    if (mode==2) {
        if (uibash_parse_term_id(ctx,raw,&term)!=0) return uibash_fail(ctx,"uibash.style.args");
        return uibash_emit_sgr(ctx,runtime,core,term,"\033[22;23;24;25;27;28;29m",23);
    }
    if (uibash_split_args(raw,parts,2,&count)!=0 || count!=2 || uibash_parse_term_id(ctx,parts[0],&term)!=0 ||
        flat_native_parse_expr(ctx,parts[1],&v)!=0) return uibash_fail(ctx,"uibash.style.args");
    len=1;
    if (v.tag==VAL_LIST) { if(flat_list_len(ctx->coll,v.u.coll_id,&len)!=0 || len<1 || len>8) goto bad; }
    else if(v.tag!=VAL_STR_INLINE && v.tag!=VAL_STR_REF) goto bad;
    for(i=0;i<len;i++) {
        if(v.tag==VAL_LIST) { if(flat_list_get(ctx->coll,v.u.coll_id,i,&item)!=0 || flat_value_get_cstr(&item,ctx->pool,style,sizeof style)!=0) goto bad; }
        else if(flat_value_get_cstr(&v,ctx->pool,style,sizeof style)!=0) goto bad;
        code=uibash_style_code(style,mode==0); if(code<0) goto bad;
        rc=snprintf(seq+n,sizeof seq-(size_t)n,"%s%d",i?";":"\033[",code);
        if (rc < 0 || (size_t)rc >= sizeof seq - (size_t)n) goto bad;
        n += rc;
    }
    if (n + 1 >= (int)sizeof seq) goto bad;
    seq[n++] = 'm';
    flat_value_release(ctx->coll,ctx->pool,&v);
    return uibash_emit_sgr(ctx,runtime,core,term,seq,(size_t)n);
bad:
    flat_value_release(ctx->coll,ctx->pool,&v);
    return uibash_fail(ctx,"uibash.style.value");
}
int flat_native_uibash_set_style(FlatNativeCtx *c){return uibash_style_native(c,0);}
int flat_native_uibash_unset_style(FlatNativeCtx *c){return uibash_style_native(c,1);}
int flat_native_uibash_reset_style(FlatNativeCtx *c){return uibash_style_native(c,2);}

int flat_native_uibash_set_colors(FlatNativeCtx *ctx) {
    FlatRuntime *runtime; FlatUibashCore *core; char raw[FGIR_MAX_LINE], *parts[3], fg[96], bg[96], seq[196];
    uint32_t term; int count,n1,n2;
    if(uibash_prepare(ctx,&runtime,&core)!=0 || !ctx->inner) return uibash_fail(ctx,"uibash.setColors.args");
    snprintf(raw,sizeof raw,"%s",ctx->inner);
    if(uibash_split_args(raw,parts,3,&count)!=0 || count!=3 || uibash_parse_term_id(ctx,parts[0],&term)!=0 ||
       (n1=uibash_color_code(ctx,parts[1],0,fg,sizeof fg))<0 || (n2=uibash_color_code(ctx,parts[2],1,bg,sizeof bg))<0)
       return uibash_fail(ctx,"uibash.setColors.value");
    memcpy(seq,fg,(size_t)n1); memcpy(seq+n1,bg,(size_t)n2);
    return uibash_emit_sgr(ctx,runtime,core,term,seq,(size_t)(n1+n2));
}
