#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_util.h"
#include "flat_runtime.h"
#include "flat_uibash_core.h"
#include "flat_uibash_terminal.h"
#include "flat_uibash_event.h"
#include "flat_uibash_input.h"
#include "flat_number.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

int flat_native_uibash_create_term(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id = 0;
    char inner[FGIR_MAX_LINE];
    int rc;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    snprintf(inner, sizeof inner, "%s", ctx->inner ? ctx->inner : "");
    if (flat_native_trim(inner)[0] != '\0') return uibash_fail(ctx, "uibash.createTerm.args");

    /* Runtime-owned Core operations are serialized with the runtime scheduler. */
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_term_create(core, &term_id);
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

    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_terminal_release(core, term_id);
    if (rc < 0) {
        flat_runtime_scheduler_unlock(runtime);
        return uibash_fail(ctx, "uibash.destroyTerm.terminal_restore");
    }
    destroyed = flat_uibash_term_destroy(core, term_id) == 0;
    flat_runtime_scheduler_unlock(runtime);
    *ctx->io_status = FLAT_IO_OK;
    return flat_value_set_bool(ctx->out, destroyed);
}

static int uibash_term_transition(FlatNativeCtx *ctx, int entering) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    int rc;

    if (uibash_prepare(ctx, &runtime, &core) != 0) return -1;
    if (!ctx->inner || uibash_parse_term_id(ctx, ctx->inner, &term_id) != 0) {
        return uibash_fail(ctx, entering ? "uibash.enter.args" : "uibash.exit.args");
    }

    flat_runtime_scheduler_lock(runtime);
    if (entering) {
        rc = flat_uibash_terminal_acquire(core, term_id);
        if (rc == 0) {
            rc = flat_uibash_term_enter(core, term_id);
            if (rc != 0) (void)flat_uibash_terminal_release(core, term_id);
        }
    } else {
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

/* Pop one decoded key. Empty FIFO is represented by null, not an error. */
int flat_native_uibash_next_key(FlatNativeCtx *ctx) {
    FlatRuntime *runtime;
    FlatUibashCore *core;
    uint32_t term_id;
    FlatUibashKey key;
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
    return flat_value_set_number(ctx->out, (double)key.code);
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
