#include "vm.h"
#include "flat_vm_internal.h"
#include "flat_task_native.h"
#include "flat_locale.h"
#include "fgir.h"
#include "flat_func.h"
#include "flat_func_tag.h"
#include "flat_date.h"
#include "flat_env.h"
#include "flat_host_config.h"
#include "flat_path.h"
#include "flat_file.h"
#include "flat_io_ctx.h"
#include "flat_native_plugin.h"
#include "flat.h"
#include "flat_mem_stats.h"
#include "flat_native.h"
#include "flat_native_tag.h"
#include "flat_native_util.h"
#include "flat_str.h"
#include "flat_number.h"
#include "flat_value.h"
#include "flat_csv_runtime.h"
#if FLAT_WITH_DBSL
#include "flat_dbsl_runtime.h"
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
#include "flat_dbmar_backend.h"
#endif
#if FLAT_WITH_DBMAR
#include "flat_dbmar_runtime.h"
#endif
#if FLAT_WITH_DBLM
#include "flat_dblm_runtime.h"
#endif
#include "flat_clock_runtime.h"
#include "flat_rng.h"
#if FLAT_WITH_DOM
#include "flat_dom_runtime.h"
#endif
#include "flat_native_mods.h"
#if FLAT_WITH_HTTP
#include "flat_http_runtime.h"
#endif
#if FLAT_WITH_FFI
#include "flat_ffi_runtime.h"
#endif
#include "flat_vcx.h"
#include "flat_executor.h"
#include "flat_list_typed.h"
#include "flat_slot_type.h"
#include "flat_obj_path.h"
#include "flat_runtime_limits.h"
#include "flat_schema.h"

#ifdef FLAT_WASM_BUILD
#include "flat_wasm_io.h"
#endif

#include "flat_port.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VM_MAX_CALL FLAT_EXEC_INSTR_STACK_MAX
#define VM_MAX_FOREACH 8

/* vm_jump_panic_any trace: fixed prefix + reason (≤64) + handler + loc. */
#define VM_PANIC_TRACE_BUFLEN (56u + 64u + (FLAT_PANIC_LOC_MAX + 8u) + FLAT_PANIC_LOC_MAX + 8u)

static int vm_block_index(const FlatBytecode *bc, uint32_t ip);
static int vm_ip_for_block_id(const FlatBytecode *bc, uint32_t block_id, uint32_t *out_ip);
static void vm_native_decls_at_ip(const FlatBytecode *bc, uint32_t ip,
                                    const FlatOptionalNativeDecl **decls_out, int *count_out);

typedef FlatVcxVar NamedVar;

typedef struct {
    uint32_t return_ip;
    uint32_t func_instr_ctx; /* OP_CALL_FUNCTION: instr VCX id; 0 otherwise */
    uint8_t continuation_kind;
    uint64_t continuation_token;
} CallFrame;

#define LOOP_KIND_FOREACH 0
#define LOOP_KIND_FOR 1
#define LOOP_KIND_WHILE 2
#define LOOP_KIND_DOWHILE 3
#define LOOP_KIND_PLAIN 4

typedef struct {
    uint32_t resume_ip;
    uint32_t loop_block_ip;
    int item_count;
    int index;
    char item_var[FLAT_VAR_NAME_MAX + 1];
    uint32_t list_id;
    int loop_kind;
    int list_retained;
    char loop_cond[FGIR_MAX_LINE];
    int loop_cond_is_var;
} ForeachFrame;

typedef struct {
    const FlatBytecode *bc;
    struct FlatRuntime *runtime_context;
    FlatNativeRuntimeContext native_runtime;
    FlatTaskNativeBridge task_bridge;
    FlatStringPool *pool;
    FlatCollectionPool *coll;
    NamedVar *vars;
    uint32_t var_slots_max;
    int var_count;
    FlatMemLiveStats live;
    FlatMemAllocatorStats *memory_stats;
    CallFrame calls[VM_MAX_CALL];
    int call_sp;
    ForeachFrame loops[VM_MAX_FOREACH];
    int loop_sp;
    char panic_reason[64];
    char caught_panic_reason[64];
    char caught_panic_loc[FLAT_PANIC_LOC_MAX];
    FlatExternalError external_error;
    int unhandled_panic;
    FlatFileTable files;
    FlatIOContext *io_ctx;
    int via_jump;
    uint64_t step_count;
    uint64_t jump_count;
    uint32_t *jump_block_entry_count;
    /* Instruction continuation and guard scratch belong to the VM state. */
    uint32_t ip;
    size_t entry_index;
    char (*guard_names)[64];
    FlatValue *guard_vals;
    uint8_t *guard_has_ty;
    FlatSlotType *guard_slot_ty;
    FlatVcxRuntime *vcx;
    FlatExecutorContext executor;
    FlatRngState rng;
    FlatDateRunState date;
    FlatEnvContext env;
    FlatPathContext path;
    FlatCsvRuntime *csv;
#if FLAT_WITH_DBSL
    FlatDbslRuntime dbsl;
#endif
#if FLAT_WITH_DBMAR
    FlatDbmarRuntime dbmar;
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
    FlatDbmarBackend dbmar_backend;
#endif
#if FLAT_WITH_DBLM
    FlatDblmRuntime dblm;
#endif
    FlatClockRuntime clock;
#if FLAT_WITH_FFI
    FlatFfiRuntime ffi;
#endif
    int resources_active;
#if FLAT_WITH_HTTP
    FlatHttpRuntime http;
#endif
#if FLAT_WITH_DOM
    struct FlatDomRuntime *dom;
#endif
} VmState;

/* Complete a native-requested bytecode continuation. */
static int vm_complete_call_continuation(VmState *st, const CallFrame *frame) {
    if (!st || !frame) return -1;
    switch (frame->continuation_kind) {
    case FLAT_TASK_NATIVE_CONTINUATION_NONE:
        return 0;
    case FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE:
        return (!st->task_bridge.sync_oc_complete ||
                st->task_bridge.sync_oc_complete(st->task_bridge.user,
                    st->task_bridge.task_id, frame->continuation_token) != 0) ? -1 : 0;
    default:
        return -1;
    }
}

static void vm_write_stderr(const char *s) {
    size_t n;

    if (!s || !*s) {
        return;
    }
    n = strlen(s);
#ifdef FLAT_WASM_BUILD
    flat_wasm_io_write_stderr(s, n);
#else
    fwrite(s, 1, n, stderr);
#endif
}

static void vm_panic_reason_store(VmState *st, const char *reason) {
    char tmp[64];
    const char *r;

    if (!st) {
        return;
    }
    r = reason && reason[0] != '\0' ? reason : "panic";
    snprintf(tmp, sizeof tmp, "%s", r);
    snprintf(st->panic_reason, sizeof st->panic_reason, "%s", tmp);
}

static const char *vm_effective_panic_reason(const VmState *st) {
    if (!st) {
        return "";
    }
    if (st->panic_reason[0] != '\0') {
        return st->panic_reason;
    }
    if (st->caught_panic_reason[0] != '\0') {
        return st->caught_panic_reason;
    }
    return "";
}

static void vm_format_unhandled_panic(char *out, size_t out_sz, const char *reason, const char *loc) {
    const char *r = reason && reason[0] != '\0' ? reason : "panic";

    if (!out || out_sz == 0) {
        return;
    }
    if (loc && loc[0] != '\0') {
        snprintf(out, out_sz, "unhandled PANIC: %s at %s", r, loc);
    } else {
        snprintf(out, out_sz, "unhandled PANIC: %s", r);
    }
}

static void vm_record_run_message(const FlatVmOptions *opts, const VmState *st, FlatTermination term,
                                  int exit_code) {
    if (!opts || !opts->out_panic_msg || opts->out_panic_msg_sz == 0) {
        return;
    }
    opts->out_panic_msg[0] = '\0';
    if (exit_code == 0) {
        return;
    }
    if (st && (st->panic_reason[0] != '\0' || st->caught_panic_reason[0] != '\0')) {
        const char *reason = vm_effective_panic_reason(st);
        if (st->unhandled_panic) {
            size_t used;
            vm_format_unhandled_panic(opts->out_panic_msg, opts->out_panic_msg_sz, reason,
                                      st->caught_panic_loc);
            used = strlen(opts->out_panic_msg);
            if (st->external_error.message && used < opts->out_panic_msg_sz) {
                int n;
                if (st->external_error.has_code2)
                    n = snprintf(opts->out_panic_msg + used, opts->out_panic_msg_sz - used,
                                 "\n[%s code %lld] %s", st->external_error.source,
                                 (long long)st->external_error.code2, st->external_error.message);
                else if (st->external_error.has_code)
                    n = snprintf(opts->out_panic_msg + used, opts->out_panic_msg_sz - used,
                                 "\n[%s code %lld] %s", st->external_error.source,
                                 (long long)st->external_error.code, st->external_error.message);
                else
                    n = snprintf(opts->out_panic_msg + used, opts->out_panic_msg_sz - used,
                                 "\n[%s] %s", st->external_error.source,
                                 st->external_error.message);
                (void)n;
            }
        } else {
            snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "%s", reason);
        }
        return;
    }
    if (term == FLAT_TERM_FAIL) {
        snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "logical FAIL");
    } else if (term == FLAT_TERM_PANIC) {
        snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "unhandled PANIC");
    } else if (term == FLAT_TERM_ERROR) {
        snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "VM error");
    }
}

static void vm_teardown(VmState *st, int rc);

static int vm_finish(VmState *st, char *guard_names, FlatValue *guard_vals, int exit_code,
                     FlatTermination term, const FlatVmOptions *opts) {
    if (opts && opts->out_termination) {
        *opts->out_termination = (int)term;
    }
    vm_record_run_message(opts, st, term, exit_code);
    (void)guard_names;
    (void)guard_vals;
    vm_teardown(st, exit_code);
    return exit_code;
}

static FlatTermination vm_term_for_exit1(const VmState *st) {
    return st->unhandled_panic ? FLAT_TERM_PANIC : FLAT_TERM_ERROR;
}

static uint64_t vm_effective_max_jumps(const FlatVmOptions *opts) {
    if (opts && opts->no_jump_limit) {
        return UINT64_MAX;
    }
    if (opts && opts->max_jumps > 0) {
        return opts->max_jumps;
    }
    return (uint64_t)FLAT_VM_DEFAULT_MAX_JUMPS;
}

/* Initialize all VM-owned runtime resources once for the persistent FlatVm. */
static int vm_ip_for_block_label(const FlatBytecode *bc, const char *label, uint32_t *out_ip);

static int vm_state_initialize(VmState *st, const FlatBytecode *bc,
                               const FlatVmOptions *opts, const char *entry_label) {
    size_t scratch_n;

    memset(st, 0, sizeof *st);
    st->runtime_context = opts ? opts->runtime_context : NULL;
    st->native_runtime.manifest = bc->optional_natives;
    st->native_runtime.manifest_count = bc->optional_native_count;
    flat_native_runtime_init();
    flat_rng_seed_auto(&st->rng);
    flat_date_run_begin(&st->date);
    if (opts && opts->host_config) {
        if (flat_env_context_clone(&st->env, &opts->host_config->env) != 0) goto fail;
        st->path = opts->host_config->path;
        if (st->path.sep != '/' && st->path.sep != '\\') goto fail;
    } else {
        if (flat_env_context_init(&st->env) != 0) goto fail;
        flat_path_context_init(&st->path);
    }
    st->bc = bc;
    st->var_slots_max = bc->var_slots;
    scratch_n = st->var_slots_max > 0 ? st->var_slots_max : 1u;
    st->pool = flat_pool_create();
    st->coll = flat_coll_create();
    st->memory_stats = opts ? opts->memory_stats : NULL;
    flat_pool_set_allocator_stats(st->pool, st->memory_stats);
    flat_coll_set_allocator_stats(st->coll, st->memory_stats);
    flat_mem_stats_init(&st->live);
    st->vcx = flat_vcx_runtime_create(scratch_n);
    st->csv = flat_csv_runtime_create();
#if FLAT_WITH_DOM
    st->dom = flat_dom_runtime_create();
#endif
    if (!st->vcx || !st->csv || !st->pool || !st->coll
#if FLAT_WITH_DOM
        || !st->dom
#endif
    ) goto fail;
    flat_vcx_runtime_attach_vm(st->vcx,
                               (FlatVcxVmBind){.vars = (FlatVcxVar **)&st->vars,
                                               .var_count = &st->var_count,
                                               .var_slots_max = &st->var_slots_max});
    flat_executor_context_reset(&st->executor);
    flat_executor_context_bind_vm(&st->executor, &(FlatExecutorVmBind){
        .vcx = st->vcx,
        .coll = st->coll,
        .pool = st->pool,
        .files = &st->files,
        .live = &st->live,
        .bc = bc,
    });
    if (!st->vars) goto fail;
    flat_coll_set_live_stats(st->coll, &st->live);
    flat_coll_apply_runtime_limits(st->coll, &bc->runtime_limits, bc->runtime_limits_mask);
    flat_pool_apply_runtime_limits(st->pool, &bc->runtime_limits, bc->runtime_limits_mask);
    fprintf(stderr, "[RLIMITDBG] VM bc_mask=0x%02x raw_list=%d resolved_list=%d coll_list=%d\n",
            (unsigned)bc->runtime_limits_mask, (int)bc->runtime_limits.list_max_elements,
            (int)flat_runtime_limit_resolve(bc->runtime_limits.list_max_elements),
            (int)flat_coll_limit_list_elems(st->coll));
    flat_file_table_init(&st->files);
    st->io_ctx = flat_io_ctx_create(&st->files);
    if (!st->io_ctx) goto fail;
    flat_io_ctx_set_vcx(st->io_ctx, st->vcx);
    st->guard_names = calloc(scratch_n, 64);
    st->guard_vals = calloc(scratch_n, sizeof *st->guard_vals);
    st->guard_has_ty = calloc(scratch_n, sizeof *st->guard_has_ty);
    st->guard_slot_ty = calloc(scratch_n, sizeof *st->guard_slot_ty);
    if (!st->guard_names || !st->guard_vals || !st->guard_has_ty || !st->guard_slot_ty) goto fail;
    st->jump_block_entry_count = calloc(bc->block_count, sizeof(uint32_t));
    if (!st->jump_block_entry_count) goto fail;

    if (entry_label && entry_label[0]) {
        if (vm_ip_for_block_label(bc, entry_label, &st->ip) != 0) goto fail;
        for (st->entry_index = 0; st->entry_index < bc->block_count; st->entry_index++) {
            if (bc->blocks[st->entry_index].offset == st->ip) break;
        }
        if (st->entry_index >= bc->block_count) goto fail;
    } else {
        for (st->entry_index = 0; st->entry_index < bc->block_count; st->entry_index++) {
            if (bc->blocks[st->entry_index].block_id == FLAT_FB_BLOCK_ID_MAIN) break;
        }
        if (st->entry_index >= bc->block_count) st->entry_index = 0;
        st->ip = bc->blocks[st->entry_index].offset;
    }
    st->resources_active = 1;
    return 0;

fail:
    vm_teardown(st, 1);
    return -1;
}

static uint32_t flat_label_hash(const char *label) {
    uint32_t h = 5381u;
    const unsigned char *p;
    for (p = (const unsigned char *)label; *p; p++) {
        h = h * 33u + *p;
    }
    return h;
}

static void vm_note_caught_panic(VmState *st, const char *reason, const char *loc) {
    if (!st) {
        return;
    }
    if (!reason || reason[0] == '\0') {
        reason = "panic";
    }
    snprintf(st->caught_panic_reason, sizeof st->caught_panic_reason, "%s", reason);
    st->caught_panic_loc[0] = '\0';
    if (loc && loc[0] != '\0') {
        snprintf(st->caught_panic_loc, sizeof st->caught_panic_loc, "%s", loc);
    }
}

static void vm_clear_caught_panic(VmState *st) {
    if (st) {
        st->caught_panic_reason[0] = '\0';
        st->caught_panic_loc[0] = '\0';
    }
}

static int vm_ip_for_block_label(const FlatBytecode *bc, const char *label, uint32_t *out_ip);

static void vm_log_unhandled_panic_stderr(const VmState *st, const char *reason, const char *loc) {
    char body[192];
    char line[1400];
    size_t used;

    vm_format_unhandled_panic(body, sizeof body, reason, loc);
    snprintf(line, sizeof line, "flvm: %s", body);
    used = strlen(line);
    if (st && st->external_error.message && used < sizeof(line)) {
        if (st->external_error.has_code2)
            snprintf(line + used, sizeof(line) - used, "\n[%s code %lld] %s", st->external_error.source,
                     (long long)st->external_error.code2, st->external_error.message);
        else if (st->external_error.has_code)
            snprintf(line + used, sizeof(line) - used, "\n[%s code %lld] %s", st->external_error.source,
                     (long long)st->external_error.code, st->external_error.message);
        else
            snprintf(line + used, sizeof(line) - used, "\n[%s] %s", st->external_error.source,
                     st->external_error.message);
    }
    strncat(line, "\n", sizeof(line) - strlen(line) - 1);
    vm_write_stderr(line);
}

#define VM_UNMAPPED_GUARD_EXPR_MAX 64u

static void vm_format_unmapped_guard_expr(const char *expr, char *out, size_t out_sz) {
    size_t len;

    if (!out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    if (!expr || !expr[0]) {
        return;
    }
    len = strlen(expr);
    if (len <= VM_UNMAPPED_GUARD_EXPR_MAX) {
        snprintf(out, out_sz, "%s", expr);
        return;
    }
    snprintf(out, out_sz, "%.61s...", expr);
}

static const char *vm_guard_expr_at_ip(const FlatBytecode *bc, uint32_t fault_ip) {
    const uint8_t *payload;
    uint8_t payload_size;

    if (!bc || fault_ip + 2u > bc->code_size || bc->data[fault_ip] != OP_GUARD) {
        return NULL;
    }
    payload_size = bc->data[fault_ip + 1];
    if (payload_size <= 4u || (size_t)fault_ip + 2u + payload_size > bc->code_size) {
        return NULL;
    }
    payload = &bc->data[fault_ip + 2];
    return (const char *)(payload + 4);
}

static void vm_log_unmapped_guard_stderr(const FlatBytecode *bc, uint32_t fault_ip,
                                         const char *expr) {
    char line[320];
    char loc[FLAT_PANIC_LOC_MAX];
    char expr_snip[VM_UNMAPPED_GUARD_EXPR_MAX + 4];
    const char *use_expr;

    loc[0] = '\0';
    expr_snip[0] = '\0';
    if (bc) {
        (void)flat_fb_panic_loc_at_ip(bc, fault_ip, loc, sizeof loc);
    }
    use_expr = expr;
    if (!use_expr || !use_expr[0]) {
        use_expr = vm_guard_expr_at_ip(bc, fault_ip);
    }
    vm_format_unmapped_guard_expr(use_expr, expr_snip, sizeof expr_snip);
    if (expr_snip[0] != '\0' && loc[0] != '\0') {
        snprintf(line, sizeof line, "flvm: unmapped guard: %s at %s\n", expr_snip, loc);
    } else if (expr_snip[0] != '\0') {
        snprintf(line, sizeof line, "flvm: unmapped guard: %s\n", expr_snip);
    } else if (loc[0] != '\0') {
        snprintf(line, sizeof line, "flvm: unmapped guard at %s\n", loc);
    } else {
        snprintf(line, sizeof line, "flvm: unmapped guard\n");
    }
    vm_write_stderr(line);
}

static int vm_panic_any_for_loc(const FlatBytecode *bc, const char *loc, uint32_t *target) {
    char owner[FLAT_PANIC_LOC_MAX];
    char handler[FLAT_PANIC_LOC_MAX + 16];
    const char *dot;
    size_t n;

    if (!bc || !loc || !loc[0] || !target) return -1;
    dot = strrchr(loc, '.');
    if (!dot || dot == loc) return -1;
    n = (size_t)(dot - loc);
    if (n >= sizeof owner) return -1;
    memcpy(owner, loc, n);
    owner[n] = '\0';
    snprintf(handler, sizeof handler, "#panic.%s.any", owner);
    return vm_ip_for_block_label(bc, handler, target);
}

static int vm_jump_panic_any(VmState *st, const FlatBytecode *bc, uint32_t *ip, const char *reason,
                             int trace) {
    size_t i;
    uint32_t want = flat_label_hash("#panic.any");
    char exec_panic[64];
    uint32_t instr_stack[VM_MAX_CALL];
    int ci;
    char loc[FLAT_PANIC_LOC_MAX];
    char handler[FLAT_PANIC_LOC_MAX + 8];
    uint32_t fault_ip;
    uint32_t target = 0;

    if (!ip) {
        return 1;
    }
    fault_ip = *ip;

    if (st && st->vcx && bc) {
        flat_executor_context_bind_vm(&st->executor, &(FlatExecutorVmBind){
            .vcx = st->vcx,
            .coll = st->coll,
            .pool = st->pool,
            .files = &st->files,
            .live = &st->live,
            .bc = bc,
        });
        exec_panic[0] = '\0';
        for (ci = 0; ci < st->call_sp && ci < VM_MAX_CALL; ci++) {
            instr_stack[ci] = st->calls[ci].func_instr_ctx;
        }
        flat_executor_panic_drain_calls(&st->executor, bc, instr_stack, st->call_sp, exec_panic, sizeof exec_panic);
        while (st->call_sp > 0 && st->calls[st->call_sp - 1].func_instr_ctx != 0u) {
            st->call_sp--;
        }
    }

    loc[0] = '\0';
    if (bc) {
        flat_fb_panic_loc_at_ip(bc, fault_ip, loc, sizeof loc);
    }
    vm_note_caught_panic(st, reason, loc);

    if (loc[0] != '\0' && bc) {
        snprintf(handler, sizeof handler, "#panic.%s", loc);
        if (vm_ip_for_block_label(bc, handler, &target) == 0) {
            if (trace) {
                char tbuf[VM_PANIC_TRACE_BUFLEN];
                snprintf(tbuf, sizeof tbuf, "[trace] panic reason=%s handler=%s loc=%s\n", reason,
                         handler, loc);
                vm_write_stderr(tbuf);
            }
            *ip = target;
            return 0;
        }
        /* A line-label inside a panic handler may use the same short alias
         * convention as nested #or handlers: #panic.<alias>. */
        if (strncmp(loc, "#panic.", 7) == 0) {
            const char *last = strrchr(loc, '.');
            if (last && last[1]) {
                snprintf(handler, sizeof handler, "#panic.%s", last + 1);
                if (vm_ip_for_block_label(bc, handler, &target) == 0) {
                    if (trace) {
                        char tbuf[VM_PANIC_TRACE_BUFLEN];
                        snprintf(tbuf, sizeof tbuf, "[trace] panic reason=%s handler=%s loc=%s\n",
                                 reason, handler, loc);
                        vm_write_stderr(tbuf);
                    }
                    *ip = target;
                    return 0;
                }
            }
        }
    }

    /* Resolve block-scoped .any handlers from the faulting block outward
     * through the active CALL stack. The nearest owning block wins. */
    if (loc[0] != '\0' && bc) {
        if (vm_panic_any_for_loc(bc, loc, &target) == 0) {
            snprintf(handler, sizeof handler, "#panic.%.*s.any",
                     (int)(strrchr(loc, '.') - loc), loc);
            if (trace) {
                char tbuf[VM_PANIC_TRACE_BUFLEN];
                snprintf(tbuf, sizeof tbuf, "[trace] panic reason=%s handler=%s loc=%s\n",
                         reason, handler, loc);
                vm_write_stderr(tbuf);
            }
            *ip = target;
            return 0;
        }
    }
    if (st && bc) {
        for (ci = st->call_sp - 1; ci >= 0; ci--) {
            char caller_loc[FLAT_PANIC_LOC_MAX];
            uint32_t call_ip = st->calls[ci].return_ip ? st->calls[ci].return_ip - 1u : 0u;
            caller_loc[0] = '\0';
            if (call_ip && flat_fb_panic_loc_at_ip(bc, call_ip, caller_loc,
                                                   sizeof caller_loc) == 0 && caller_loc[0] &&
                vm_panic_any_for_loc(bc, caller_loc, &target) == 0) {
                const char *last = strrchr(caller_loc, '.');
                snprintf(handler, sizeof handler, "#panic.%.*s.any",
                         last ? (int)(last - caller_loc) : (int)strlen(caller_loc), caller_loc);
                if (trace) {
                    char tbuf[VM_PANIC_TRACE_BUFLEN];
                    snprintf(tbuf, sizeof tbuf, "[trace] panic reason=%s handler=%s loc=%s\n",
                             reason, handler, loc);
                    vm_write_stderr(tbuf);
                }
                *ip = target;
                return 0;
            }
        }
    }

    if (trace) {
        {
            char tbuf[VM_PANIC_TRACE_BUFLEN];
            snprintf(tbuf, sizeof tbuf, "[trace] panic reason=%s handler=#panic.any loc=%s\n",
                     reason, loc[0] ? loc : "");
            vm_write_stderr(tbuf);
        }
    }
    for (i = 0; i < bc->block_count; i++) {
        if (bc->blocks[i].block_id == want) {
            *ip = bc->blocks[i].offset;
            return 0;
        }
    }
    vm_log_unhandled_panic_stderr(st, reason, loc);
    if (st) {
        st->unhandled_panic = 1;
        vm_panic_reason_store(st, reason);
    }
    return 1;
}

static const char *io_status_reason(FlatIoStatus st) {
    switch (st) {
    case FLAT_IO_PANIC_EOF:
        return "io.eof";
    case FLAT_IO_PANIC_CANCEL:
        return "io.user_cancel";
    case FLAT_IO_PANIC_PARSE:
        return "io.parse";
    case FLAT_IO_PANIC_CTX:
        return "io.context";
    default:
        return "io.error";
    }
}

static int vm_handle_io_status(VmState *st, const FlatBytecode *bc, uint32_t *ip, FlatIoStatus ios,
                               int trace) {
    if (ios == FLAT_IO_OK || ios == FLAT_IO_ERR) {
        return 0;
    }
    if (ios == FLAT_IO_PANIC_CTX && st && st->io_ctx) {
        snprintf(st->panic_reason, sizeof st->panic_reason, "%s",
                 flat_io_ctx_panic_reason(st->io_ctx));
        flat_io_ctx_reset_terminals(st->io_ctx);
    } else {
        snprintf(st->panic_reason, sizeof st->panic_reason, "%s", io_status_reason(ios));
    }
    return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
}

/* 0 = continue; 1 = unhandled panic; 2 = logical FAIL (~ without #or). */
static int vm_line_mod_outcome(VmState *st, const FlatBytecode *bc, uint32_t *ip, uint16_t native_id,
                               uint8_t mod, uint32_t or_target, int invoke_rc, FlatIoStatus ios,
                               const char *panic_detail, int trace) {
    int soft_fail = (invoke_rc != 0 || ios == FLAT_IO_ERR);

    if (!soft_fail && ios == FLAT_IO_OK) {
        return 0;
    }
    if (!soft_fail && ios != FLAT_IO_OK) {
        if (mod == FLAT_LINE_MOD_Q) {
            return 0;
        }
        if (mod == FLAT_LINE_MOD_TILDE) {
            if (or_target == 0) {
                return 2;
            }
            *ip = or_target;
            return 0;
        }
        if (vm_handle_io_status(st, bc, ip, ios, trace) != 0) {
            return 1;
        }
        return 0;
    }

    if (mod == FLAT_LINE_MOD_Q) {
        return 0;
    }
    if (mod == FLAT_LINE_MOD_TILDE) {
        if (or_target == 0) {
            return 2;
        }
        *ip = or_target;
        return 0;
    }
    if (panic_detail && panic_detail[0] != '\0') {
        snprintf(st->panic_reason, sizeof st->panic_reason, "%s", panic_detail);
    } else {
        snprintf(st->panic_reason, sizeof st->panic_reason, "%s", flat_native_name(native_id));
    }
    if (trace) {
        fprintf(stderr, "[trace] panic reason=%s (native fail)\n", st->panic_reason);
    }
    if (vm_jump_panic_any(st, bc, ip, st->panic_reason, trace) != 0) {
        return 1;
    }
    return 0;
}

static int find_var(VmState *st, const char *name) {
    int i;
    for (i = 0; i < st->var_count; i++) {
        if (strcmp(st->vars[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static uint32_t vm_number_to_u32(double d) {
    if (d != d || d < 0.0 || d > (double)UINT32_MAX || floor(d) != d) {
        return 0u;
    }
    return (uint32_t)d;
}

static uint32_t vm_resolve_call_instr_ctx(VmState *st) {
    int i;

    if (!st) {
        return 0u;
    }
    {
        uint32_t stack_id = flat_executor_instr_stack_peek(&st->executor);
        uint32_t frame_id = 0u;
        int push_sp = 0;

        for (i = st->call_sp - 1; i >= 0; i--) {
            if (st->calls[i].func_instr_ctx != 0u) {
                frame_id = st->calls[i].func_instr_ctx;
                break;
            }
        }
        if (st->executor.instr_stack_sp > 0) {
            push_sp = st->executor.instr_push_call_sp[st->executor.instr_stack_sp - 1];
        }
        if (stack_id >= 1u && frame_id >= 1u && stack_id != frame_id) {
            if (push_sp >= st->executor.last_call_function_sp) {
                return stack_id;
            }
            return frame_id;
        }
        if (frame_id >= 1u) {
            return frame_id;
        }
        if (stack_id >= 1u) {
            return stack_id;
        }
    }
    {
        int vi = find_var(st, FLAT_FUNC_RESERVED_INSTR_VAR);
        if (vi >= 0 && st->vars[vi].val.tag == VAL_NUMBER) {
            uint32_t id = vm_number_to_u32(flat_number_as_f64(&st->vars[vi].val));
            if (id >= 1u) {
                return id;
            }
        }
    }
    if (st->vcx) {
        FlatValue v;
        char panic[32];

        if (flat_vcx_get_var(st->vcx, 1u, FLAT_FUNC_RESERVED_INSTR_VAR, &v,
                             st->coll, st->pool, &st->files,
                             panic, sizeof panic) == 0 &&
            v.tag == VAL_NUMBER) {
            uint32_t id = vm_number_to_u32(flat_number_as_f64(&v));
            flat_value_release(st->coll, st->pool, &v);
            if (id >= 1u) {
                return id;
            }
        }
    }
    return 0u;
}

static int var_name_forbidden(const char *name) {
    return strcmp(name, "null") == 0 || strcmp(name, "true") == 0 || strcmp(name, "false") == 0;
}

static void var_names_table(VmState *st, char (*names)[64]) {
    int i;
    for (i = 0; i < st->var_count; i++) {
        snprintf(names[i], 64, "%s", st->vars[i].name);
    }
}

static void vm_file_release_if_handle(VmState *st, const FlatValue *v) {
    uint32_t id;
    if (st && v && flat_value_get_file_handle(v, &st->files, &id)) {
        flat_file_release(&st->files, id);
    }
}

static void vm_file_retain_if_handle(VmState *st, const FlatValue *v) {
    uint32_t id;
    if (st && v && flat_value_get_file_handle(v, &st->files, &id)) {
        flat_file_retain(&st->files, id);
    }
}

static int flat_value_same_storage(const FlatValue *a, const FlatValue *b) {
    if (!a || !b || a->tag != b->tag) {
        return 0;
    }
    switch (a->tag) {
    case VAL_STR_REF:
        return a->u.ref_id == b->u.ref_id;
    case VAL_LIST:
        return a->u.coll_id == b->u.coll_id;
    case VAL_OBJECT:
        return a->u.coll_id == b->u.coll_id;
    case VAL_NUMBER:
        return flat_number_equals(a, b);
    case VAL_FILE:
        return a->u.file_id == b->u.file_id;
    default:
        return 0;
    }
}

static int slot_types_compatible_for_retype(const FlatVcxVar *slot, const FlatSlotType *lhs_ty,
                                            int lhs_has_ty, int lhs_dynamic,
                                            const char *lhs_dynamic_expr) {
    if (!slot || !slot->has_slot_type || !lhs_has_ty || !lhs_ty) {
        return 1;
    }
    if (slot->slot_dynamic != (uint8_t)(lhs_dynamic ? 1 : 0)) {
        return flat_slot_type_equals(&slot->slot_type, lhs_ty);
    }
    if (slot->slot_dynamic && lhs_dynamic && lhs_dynamic_expr &&
        strcmp(slot->slot_dynamic_expr, lhs_dynamic_expr) != 0) {
        return flat_slot_type_equals(&slot->slot_type, lhs_ty);
    }
    return flat_slot_type_equals(&slot->slot_type, lhs_ty);
}

static int set_var_value(VmState *st, const char *name, const FlatValue *val,
                         const FlatSlotType *lhs_ty, int lhs_has_ty, int lhs_dynamic,
                         const char *lhs_dynamic_expr, int bind_const) {
    FlatSlotType contract;
    FlatValue staged;
    const FlatValue *use;
    int has_contract = 0;
    char chk[64];
    int i = find_var(st, name);
    if (i >= 0) {
        if (st->vars[i].slot_const) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "type.const.assign");
            return -1;
        }
        if (st->vars[i].slot_frozen) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "type.freeze.assign");
            return -1;
        }
        if (bind_const) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "type.const.assign");
            return -1;
        }
        if (st->vars[i].has_slot_type && lhs_has_ty && lhs_ty &&
            !slot_types_compatible_for_retype(&st->vars[i], lhs_ty, lhs_has_ty, lhs_dynamic,
                                              lhs_dynamic_expr)) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "type.assign.retype");
            return -1;
        }
        if (lhs_has_ty && lhs_ty) {
            contract = *lhs_ty;
            has_contract = 1;
        } else if (st->vars[i].has_slot_type) {
            contract = st->vars[i].slot_type;
            has_contract = 1;
        }
        {
            const FlatSchemaCatalog *sc = st->bc ? &st->bc->schemas : NULL;
            staged = *val;
            if (has_contract &&
                flat_slot_type_check_value(&contract, val, st->pool, st->coll, sc, &staged, chk,
                                           sizeof chk) != 0) {
                snprintf(st->panic_reason, sizeof st->panic_reason, "%s", chk);
                return -1;
            }
            use = &staged;
        }
        if (flat_value_same_storage(&st->vars[i].val, use)) {
            if (lhs_has_ty && lhs_ty && !st->vars[i].has_slot_type) {
                st->vars[i].slot_type = *lhs_ty;
                st->vars[i].has_slot_type = 1;
                st->vars[i].slot_dynamic = lhs_dynamic ? 1u : 0u;
                if (lhs_dynamic && lhs_dynamic_expr) {
                    snprintf(st->vars[i].slot_dynamic_expr, sizeof st->vars[i].slot_dynamic_expr,
                             "%s", lhs_dynamic_expr);
                }
            }
            return 0;
        }
        vm_file_release_if_handle(st, &st->vars[i].val);
        flat_value_retain(st->coll, st->pool, use);
        vm_file_retain_if_handle(st, use);
        flat_value_live_replace(&st->live, &st->vars[i].val, use);
        flat_value_release(st->coll, st->pool, &st->vars[i].val);
        st->vars[i].val = *use;
        if (lhs_has_ty && lhs_ty) {
            st->vars[i].slot_type = *lhs_ty;
            st->vars[i].has_slot_type = 1;
            st->vars[i].slot_dynamic = lhs_dynamic ? 1u : 0u;
            if (lhs_dynamic && lhs_dynamic_expr) {
                snprintf(st->vars[i].slot_dynamic_expr, sizeof st->vars[i].slot_dynamic_expr, "%s",
                         lhs_dynamic_expr);
            } else {
                st->vars[i].slot_dynamic_expr[0] = '\0';
            }
        }
        if (st->io_ctx) {
            flat_io_ctx_var_updated(st->io_ctx, i, use);
        }
        if (strcmp(name, FLAT_FUNC_RESERVED_INSTR_VAR) == 0 && use->tag == VAL_NUMBER) {
            uint32_t iid = vm_number_to_u32(flat_number_as_f64(use));
            if (iid >= 1u) {
                flat_executor_instr_stack_push(&st->executor, iid, st->call_sp);
            }
        }
        return 0;
    }
    if ((uint32_t)st->var_count >= st->var_slots_max) {
        if (!st->vcx ||
            flat_vcx_prepare_active_new_bind(st->vcx, st->panic_reason, sizeof st->panic_reason) !=
                0) {
            if (st->panic_reason[0] == '\0') {
                snprintf(st->panic_reason, sizeof st->panic_reason, "vm.var.slots");
            }
            return -1;
        }
    }
    if (var_name_forbidden(name)) {
        snprintf(st->panic_reason, sizeof st->panic_reason, "vm.var.forbidden");
        return -1;
    }
    if (lhs_has_ty && lhs_ty) {
        contract = *lhs_ty;
        has_contract = 1;
    }
    {
        const FlatSchemaCatalog *sc = st->bc ? &st->bc->schemas : NULL;
        staged = *val;
        if (has_contract &&
            flat_slot_type_check_value(&contract, val, st->pool, st->coll, sc, &staged, chk,
                                       sizeof chk) != 0) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "%s", chk);
            return -1;
        }
        use = &staged;
    }
    flat_value_retain(st->coll, st->pool, use);
    vm_file_retain_if_handle(st, use);
    flat_value_live_bind(&st->live, use);
    snprintf(st->vars[st->var_count].name, sizeof st->vars[st->var_count].name, "%s", name);
    st->vars[st->var_count].val = *use;
    if (lhs_has_ty && lhs_ty) {
        st->vars[st->var_count].slot_type = *lhs_ty;
        st->vars[st->var_count].has_slot_type = 1;
        st->vars[st->var_count].slot_dynamic = lhs_dynamic ? 1u : 0u;
        if (lhs_dynamic && lhs_dynamic_expr) {
            snprintf(st->vars[st->var_count].slot_dynamic_expr,
                     sizeof st->vars[st->var_count].slot_dynamic_expr, "%s", lhs_dynamic_expr);
        } else {
            st->vars[st->var_count].slot_dynamic_expr[0] = '\0';
        }
    } else {
        flat_slot_type_clear(&st->vars[st->var_count].slot_type);
        st->vars[st->var_count].has_slot_type = 0;
        st->vars[st->var_count].slot_dynamic = 0;
        st->vars[st->var_count].slot_dynamic_expr[0] = '\0';
    }
    if (bind_const) {
        st->vars[st->var_count].slot_const = 1;
    }
    if (st->io_ctx) {
        flat_io_ctx_var_updated(st->io_ctx, st->var_count, use);
    }
    st->var_count++;
    if (strcmp(name, FLAT_FUNC_RESERVED_INSTR_VAR) == 0 && use->tag == VAL_NUMBER) {
        uint32_t iid = vm_number_to_u32(flat_number_as_f64(use));
        if (iid >= 1u) {
            flat_executor_instr_stack_push(&st->executor, iid, st->call_sp);
        }
    }
    if (st->vcx) {
        flat_vcx_runtime_sync_bind_var_count(st->vcx);
    }
    return 0;
}

static int apply_panic_string_bind(VmState *st, const char *bind_name, const char *value) {
    FlatValue v;

    if (!st || !bind_name || !bind_name[0]) {
        return -1;
    }
    memset(&v, 0, sizeof v);
    if (!value || value[0] == '\0') {
        if (flat_value_set_str_inline(&v, "", 0) != 0) {
            return -1;
        }
    } else {
        size_t len = strlen(value);
        if (len > FLAT_INLINE_STR_MAX) {
            uint32_t id = 0u;
            if (flat_pool_alloc_copy(st->pool, value, len, &id) != 0) {
                return -1;
            }
            flat_value_set_str_ref(&v, id);
        } else if (flat_value_set_str_inline(&v, value, len) != 0) {
            return -1;
        }
    }
    return set_var_value(st, bind_name, &v, NULL, 0, 0, NULL, 0);
}

static int apply_panic_reason(VmState *st, const char *bind_name) {
    return apply_panic_string_bind(st, bind_name, st->caught_panic_reason);
}

static int apply_panic_loc(VmState *st, const char *bind_name) {
    return apply_panic_string_bind(st, bind_name, st->caught_panic_loc);
}

static int apply_free(VmState *st, const char *varname) {
    FlatValue nullv;
    int i = find_var(st, varname);
    if (i < 0) {
        return 0;
    }
    vm_file_release_if_handle(st, &st->vars[i].val);
    flat_value_release(st->coll, st->pool, &st->vars[i].val);
    flat_value_set_null(&nullv);
    flat_value_live_replace(&st->live, &st->vars[i].val, &nullv);
    flat_value_set_null(&st->vars[i].val);
    flat_slot_type_clear(&st->vars[i].slot_type);
    st->vars[i].has_slot_type = 0;
    st->vars[i].slot_dynamic = 0;
    st->vars[i].slot_dynamic_expr[0] = '\0';
    st->vars[i].slot_frozen = 0;
    st->vars[i].slot_const = 0;
    if (st->io_ctx) {
        flat_io_ctx_var_updated(st->io_ctx, i, &nullv);
    }
    return 0;
}

static int apply_freeze(VmState *st, const char *varname) {
    int i = find_var(st, varname);
    if (i < 0) {
        return 0;
    }
    st->vars[i].slot_frozen = 1;
    return 0;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    if (*s == '\0') {
        return s;
    }
    char *e = s + strlen(s) - 1;
    while (e > s && isspace((unsigned char)*e)) {
        *e-- = '\0';
    }
    return s;
}

static void vm_native_attach_inner(FlatNativeCtx *ctx, char *inner_buf, const char *inner_src) {
    char *operands;
    char *tag_expr;
    int has_tag;

    snprintf(inner_buf, 4096, "%s", inner_src ? inner_src : "");
    flat_native_split_operands_tag(inner_buf, &operands, &tag_expr, &has_tag);
    ctx->inner = operands;
    ctx->tag_expr = has_tag ? tag_expr : NULL;
}

static int rhs_is_native_call(const char *rhs) {
    return flat_native_is_call_line(rhs);
}

static int decode_assign_payload(const uint8_t *payload, uint8_t payload_size, uint8_t *mod_out,
                                 const char **line_out, uint32_t *or_out) {
    const char *line;
    size_t line_len;

    if (!payload || payload_size < 2 || !mod_out || !line_out || !or_out) {
        return -1;
    }
    *mod_out = payload[0];
    line = (const char *)(payload + 1);
    line_len = strlen(line) + 1;
    *line_out = line;
    *or_out = 0;
    if (*mod_out == FLAT_LINE_MOD_TILDE && payload_size >= 1 + line_len + 4) {
        memcpy(or_out, payload + 1 + line_len, 4);
    }
    return 0;
}

static int apply_list_path_delete(VmState *st, const FlatBytecode *bc, uint32_t *ip,
                                  const char *path_expr, int trace) {
    char line[384];
    char path_buf[384];
    char root_bind[192];
    FlatValue new_root;
    FlatPathErr perr = FLAT_PATH_OK;
    FlatValue *vals = NULL;
    char (*names)[64] = NULL;
    size_t scratch_n;
    int i;
    int rc = 0;
    int root_vi;

    scratch_n = st->var_slots_max > 0 ? st->var_slots_max : 1u;
    vals = calloc(scratch_n, sizeof *vals);
    names = calloc(scratch_n, 64);
    if (!vals || !names) {
        free(vals);
        free(names);
        return -1;
    }
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
    }
    snprintf(line, sizeof line, "%s", path_expr);
    if (flat_assign_path_build_expr(line, path_buf, sizeof path_buf, root_bind, sizeof root_bind) != 0) {
        rc = 0;
        goto delete_done;
    }
    st->panic_reason[0] = '\0';
    root_vi = find_var(st, root_bind);
    if (root_vi < 0) {
        rc = 0;
        goto delete_done;
    }
    if (st->vars[root_vi].slot_const) {
        snprintf(st->panic_reason, sizeof st->panic_reason, "type.const.assign");
        rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        goto delete_done;
    }
    if (st->vars[root_vi].slot_frozen) {
        snprintf(st->panic_reason, sizeof st->panic_reason, "type.freeze.assign");
        rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        goto delete_done;
    }
    if (flat_path_delete2(st->coll, st->pool, vals, st->var_count, names, path_buf, &new_root,
                          &perr) != 0) {
        if (st->panic_reason[0] == '\0') {
            char pbuf[64];
            snprintf(st->panic_reason, sizeof st->panic_reason, "%s",
                     flat_path_reason(perr, "assign", pbuf, sizeof pbuf));
        }
        rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        goto delete_done;
    }
    flat_value_retain(st->coll, st->pool, &new_root);
    flat_value_live_replace(&st->live, &st->vars[root_vi].val, &new_root);
    flat_value_release(st->coll, st->pool, &st->vars[root_vi].val);
    st->vars[root_vi].val = new_root;
    if (st->io_ctx) {
        flat_io_ctx_var_updated(st->io_ctx, root_vi, &new_root);
    }
    rc = 0;
delete_done:
    free(vals);
    free(names);
    return rc;
}

static int apply_assign(VmState *st, const FlatBytecode *bc, uint32_t *ip,
                        const uint8_t *payload, uint8_t payload_size, int trace) {
    char buf[4096];
    char *lhs;
    char *rhs;
    char slot_name[FLAT_VAR_NAME_MAX + 1];
    char lhs_dyn_expr[FLAT_VAR_NAME_MAX + 1];
    FlatSlotType lhs_ty;
    int lhs_has_ty = 0;
    int lhs_dynamic = 0;
    FlatValue v;
    FlatIoStatus ios;
    FlatValue *vals = NULL;
    char (*names)[64] = NULL;
    FlatSlotType *slot_types = NULL;
    uint8_t *has_types = NULL;
    uint8_t *frozen_flags = NULL;
    uint8_t *const_flags = NULL;
    size_t scratch_n;
    int i;
    int rc = 0;
    uint8_t mod = FLAT_LINE_MOD_NONE;
    const char *line = NULL;
    uint32_t or_target = 0;
    uint16_t native_id = 0;
    int bind_const = 0;

    if (decode_assign_payload(payload, payload_size, &mod, &line, &or_target) != 0) {
        return -1;
    }

    scratch_n = st->var_slots_max > 0 ? st->var_slots_max : 1u;
    vals = calloc(scratch_n, sizeof *vals);
    names = calloc(scratch_n, 64);
    slot_types = calloc(scratch_n, sizeof *slot_types);
    has_types = calloc(scratch_n, sizeof *has_types);
    frozen_flags = calloc(scratch_n, sizeof *frozen_flags);
    const_flags = calloc(scratch_n, sizeof *const_flags);
    if (!vals || !names || !slot_types || !has_types || !frozen_flags || !const_flags) {
        free(vals);
        free(names);
        free(slot_types);
        free(has_types);
        free(frozen_flags);
        free(const_flags);
        return -1;
    }

    snprintf(buf, sizeof buf, "%s", line);
    {
        FlatAssignSplitForm form;

        bind_const = 0;
        if (flat_assign_strip_const_prefix(buf, &bind_const) != 0) {
            rc = 0;
            goto done;
        }
        if (flat_assign_split_line(buf, &lhs, &rhs, &form) != 0) {
            rc = 0;
            goto done;
        }
        (void)form;
    }
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
        slot_types[i] = st->vars[i].slot_type;
        has_types[i] = (uint8_t)st->vars[i].has_slot_type;
        frozen_flags[i] = st->vars[i].slot_frozen;
        const_flags[i] = st->vars[i].slot_const;
    }
    if (flat_assign_lhs_has_path(lhs)) {
        char path_expr[384];
        char root_bind[192];
        char root_name[FLAT_VAR_NAME_MAX + 1];
        FlatSlotType root_ty;
        int root_has_ty = 0;
        FlatValue new_root;
        FlatPathErr perr = FLAT_PATH_OK;
        FlatPathTypedCtx ptc;
        int root_vi;

        if (flat_assign_path_build_expr(lhs, path_expr, sizeof path_expr, root_bind,
                                        sizeof root_bind) != 0) {
            rc = 0;
            goto done;
        }
        lhs_dyn_expr[0] = '\0';
        st->panic_reason[0] = '\0';
        if (flat_bind_resolve_lhs_runtime(root_bind, root_name, sizeof root_name, &root_ty,
                                          &root_has_ty, &lhs_dynamic, vals, st->var_count, names,
                                          st->pool, st->coll, bc ? &bc->schemas : NULL, st->vcx,
                                          st->panic_reason, sizeof st->panic_reason) != 0) {
            rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            goto done;
        }
        if (lhs_dynamic) {
            FlatSlotType raw;
            int has_raw;

            if (flat_bind_parse_lhs_catalog(root_bind, root_name, sizeof root_name, &raw, &has_raw,
                                            bc ? &bc->schemas : NULL) == 0 && has_raw) {
                snprintf(lhs_dyn_expr, sizeof lhs_dyn_expr, "%s", raw.dynamic_expr);
            }
        }
        root_vi = find_var(st, root_name);
        if (root_vi < 0) {
            FlatValue seed;

            if (!root_has_ty) {
                rc = 0;
                goto done;
            }
            memset(&seed, 0, sizeof seed);
            if (flat_value_parse_assign_rhs_typed(
                    "{}", &seed, st->pool, st->coll, vals, st->var_count, names,
                    bc ? &bc->schemas : NULL, NULL, NULL, st->panic_reason,
                    sizeof st->panic_reason) != 0) {
                if (st->panic_reason[0] == '\0') {
                    snprintf(st->panic_reason, sizeof st->panic_reason, "object.full");
                }
                rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
                goto done;
            }
            if (set_var_value(st, root_name, &seed, &root_ty, 1, lhs_dynamic,
                              lhs_dynamic ? lhs_dyn_expr : NULL, bind_const) != 0) {
                rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
                goto done;
            }
            root_vi = find_var(st, root_name);
            vals[root_vi] = st->vars[root_vi].val;
            slot_types[root_vi] = st->vars[root_vi].slot_type;
            has_types[root_vi] = (uint8_t)st->vars[root_vi].has_slot_type;
            snprintf(names[root_vi], 64, "%s", root_name);
        }
        if (rhs_is_native_call(rhs)) {
            rc = 0;
            goto done;
        }
        st->panic_reason[0] = '\0';
        if (flat_value_parse_assign_rhs_typed(rhs, &v, st->pool, st->coll, vals, st->var_count,
                                            names, bc ? &bc->schemas : NULL, NULL, NULL,
                                            st->panic_reason, sizeof st->panic_reason) != 0) {
            if (st->panic_reason[0] == '\0') {
                snprintf(st->panic_reason, sizeof st->panic_reason, "assign.alloc");
            }
            rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            goto done;
        }
        if (root_vi >= 0) {
            if (st->vars[root_vi].slot_const) {
                snprintf(st->panic_reason, sizeof st->panic_reason, "type.const.assign");
                rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
                goto done;
            }
            if (st->vars[root_vi].slot_frozen) {
                snprintf(st->panic_reason, sizeof st->panic_reason, "type.freeze.assign");
                rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
                goto done;
            }
        }
        memset(&ptc, 0, sizeof ptc);
        ptc.schemas = bc ? &bc->schemas : NULL;
        ptc.var_slot_types = slot_types;
        ptc.var_has_slot_type = has_types;
        ptc.type_panic = st->panic_reason;
        ptc.type_panic_sz = sizeof st->panic_reason;
        st->panic_reason[0] = '\0';
        if (flat_path_set2(st->coll, st->pool, vals, st->var_count, names, path_expr, &v,
                           &new_root, &perr, &ptc) != 0) {
            if (st->panic_reason[0] == '\0') {
                char pbuf[64];
                snprintf(st->panic_reason, sizeof st->panic_reason, "%s",
                         flat_path_reason(perr, "assign", pbuf, sizeof pbuf));
            }
            rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            goto done;
        }
        {
            flat_value_retain(st->coll, st->pool, &new_root);
            flat_value_live_replace(&st->live, &st->vars[root_vi].val, &new_root);
            flat_value_release(st->coll, st->pool, &st->vars[root_vi].val);
            st->vars[root_vi].val = new_root;
            if (st->io_ctx) {
                flat_io_ctx_var_updated(st->io_ctx, root_vi, &new_root);
            }
        }
        rc = 0;
        goto done;
    }
    lhs_dyn_expr[0] = '\0';
    st->panic_reason[0] = '\0';
    if (flat_bind_resolve_lhs_runtime(lhs, slot_name, sizeof slot_name, &lhs_ty, &lhs_has_ty,
                                      &lhs_dynamic, vals, st->var_count, names, st->pool, st->coll,
                                      bc ? &bc->schemas : NULL, st->vcx, st->panic_reason,
                                      sizeof st->panic_reason) != 0) {
        rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        goto done;
    }
    if (lhs_dynamic) {
        FlatSlotType raw;
        int has_raw;

        if (flat_bind_parse_lhs_catalog(lhs, slot_name, sizeof slot_name, &raw, &has_raw,
                                        bc ? &bc->schemas : NULL) == 0 && has_raw) {
            snprintf(lhs_dyn_expr, sizeof lhs_dyn_expr, "%s", raw.dynamic_expr);
        }
    }
    if (var_name_forbidden(slot_name)) {
        rc = 0;
        goto done;
    }
    if (rhs_is_native_call(rhs)) {
        const FlatOptionalNativeDecl *ndecl = NULL;
        int ndecl_count = 0;
        char inner[4096];
        char inner_part[4096];
        int invoke_rc;
        FlatNativeCtx ctx;

        memset(&ctx, 0, sizeof ctx);
        vm_native_decls_at_ip(bc, *ip, &ndecl, &ndecl_count);
        ios = FLAT_IO_ERR;
        if (ndecl && ndecl_count > 0) {
            invoke_rc =
                flat_native_split_call_manifest(rhs, ndecl, ndecl_count, &native_id, inner,
                                                sizeof inner) != 0
                    ? -1
                    : 0;
        } else {
            invoke_rc =
                flat_native_split_call(rhs, &native_id, inner, sizeof inner) != 0 ? -1 : 0;
        }
        if (invoke_rc == 0) {
            ctx.pool = st->pool;
            ctx.coll = st->coll;
            ctx.vars = vals;
            ctx.var_count = st->var_count;
            ctx.var_names = names;
            vm_native_attach_inner(&ctx, inner_part, inner);
            ctx.out = &v;
            ctx.io_status = &ios;
            ctx.mem_live = &st->live;
            ctx.vars_max = st->var_slots_max;
            ctx.bc = st->bc;
            ctx.io_ctx = st->io_ctx;
            ctx.file_tbl = &st->files;
            ctx.vcx = st->vcx;
            ctx.executor = &st->executor;
            ctx.call_instr_id = vm_resolve_call_instr_ctx(st);
            ctx.rng = &st->rng;
            ctx.date = &st->date;
            ctx.env = &st->env;
            ctx.path = &st->path;
            ctx.native_runtime = &st->native_runtime;
            ctx.task_bridge = &st->task_bridge;
            ctx.runtime_context = st->runtime_context;
#if FLAT_WITH_DBSL
            ctx.dbsl = &st->dbsl;
#else
            ctx.dbsl = NULL;
#endif
#if FLAT_WITH_DBMAR
            ctx.dbmar = &st->dbmar;
#else
            ctx.dbmar = NULL;
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
            ctx.dbmar_backend = &st->dbmar_backend;
#else
            ctx.dbmar_backend = NULL;
#endif
#if FLAT_WITH_DBLM
            ctx.dblm = &st->dblm;
#else
            ctx.dblm = NULL;
#endif
            ctx.external_error = &st->external_error;
#if FLAT_WITH_FFI
            ctx.ffi = &st->ffi;
#endif
            st->executor.call_instr_id = ctx.call_instr_id;
            ctx.csv = st->csv;
            ctx.clock = &st->clock;
#if FLAT_WITH_HTTP
            ctx.http = &st->http;
#else
            ctx.http = NULL;
#endif
#if FLAT_WITH_DOM
            ctx.dom = st->dom;
#else
            ctx.dom = NULL;
#endif
            ctx.var_slot_types = slot_types;
            ctx.var_has_slot_type = has_types;
            ctx.var_slot_frozen = frozen_flags;
            ctx.var_slot_const = const_flags;
            vm_native_decls_at_ip(bc, *ip, &ctx.doc_decls, &ctx.doc_decl_count);
            if (flat_native_tag_reject_untagged_native(&ctx, native_id) != 0) {
                ios = FLAT_IO_ERR;
                invoke_rc = -1;
            } else {
                invoke_rc = flat_native_invoke(native_id, &ctx);
            }
        }
        rc = vm_line_mod_outcome(st, bc, ip, native_id, mod, or_target, invoke_rc, ios,
                                 ctx.panic_detail, trace);
        if (rc != 0) {
            goto done;
        }
        /* A retryable native expression has not completed. Keep the OP_ASSIGN
         * instruction intact and do not bind its provisional result. */
        if (invoke_rc == 0 && ctx.task_bridge && ctx.task_bridge->retry_requested) {
            rc = FLAT_VM_STATE_TASK_WAITING;
            goto done;
        }
        if (invoke_rc == 0 && ios == FLAT_IO_OK) {
            if (set_var_value(st, slot_name, &v, lhs_has_ty ? &lhs_ty : NULL, lhs_has_ty,
                              lhs_dynamic, lhs_dynamic ? lhs_dyn_expr : NULL, bind_const) != 0) {
                rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            } else {
                rc = 0;
            }
        } else {
            rc = 0;
        }
        goto done;
    }
    {
        FlatSlotType lit_ty;
        int has_lit = 0;

        st->panic_reason[0] = '\0';
        if (flat_value_parse_assign_rhs_typed(rhs, &v, st->pool, st->coll, vals, st->var_count,
                                            names, bc ? &bc->schemas : NULL, &lit_ty, &has_lit,
                                            st->panic_reason, sizeof st->panic_reason) != 0) {
            /* Overflow / alloc failure must not continue as a silent no-op bind. */
            if (st->panic_reason[0] == '\0') {
                snprintf(st->panic_reason, sizeof st->panic_reason, "assign.alloc");
            }
            rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            goto done;
        }
        if (has_lit && lhs_has_ty &&
            flat_slot_type_literal_suffix_compatible(&lhs_ty, &lit_ty, st->panic_reason,
                                                     sizeof st->panic_reason) != 0) {
            rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            goto done;
        }
    }
    if (set_var_value(st, slot_name, &v, lhs_has_ty ? &lhs_ty : NULL, lhs_has_ty, lhs_dynamic,
                      lhs_dynamic ? lhs_dyn_expr : NULL, bind_const) != 0) {
        rc = vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
    } else {
        rc = 0;
    }
done:
    free(vals);
    free(names);
    free(slot_types);
    free(has_types);
    free(frozen_flags);
    free(const_flags);
    return rc;
}

static void set_var_from_number(VmState *st, const char *name, double n) {
    FlatValue v;
    if (flat_value_set_number(&v, n) == 0) {
        set_var_value(st, name, &v, NULL, 0, 0, NULL, 0);
    }
}

static int for_limit_from_double(double d, int *out_iters) {
    if (isnan(d) || isinf(d)) {
        return -2;
    }
    if (d < 0.0) {
        return -3;
    }
    if (d == 0.0) {
        *out_iters = 0;
        return 0;
    }
    if (d >= (double)INT_MAX) {
        return -1;
    }
    *out_iters = (int)floor(d);
    return 0;
}

static int eval_for_ntimes(VmState *st, const char *token, int *out_iters) {
    char buf[64];
    char *end = NULL;
    double d;
    int vi;

    snprintf(buf, sizeof buf, "%s", token);
    trim(buf);
    d = flat_strtod(buf, &end);
    if (end != buf && *end == '\0') {
        int fl = for_limit_from_double(d, out_iters);
        if (fl == -3) {
            return -3;
        }
        if (fl != 0) {
            return -2;
        }
        return 0;
    }
    vi = find_var(st, buf);
    if (vi < 0) {
        return -2;
    }
    if (st->vars[vi].val.tag != VAL_NUMBER) {
        return -2;
    }
    {
        int fl = for_limit_from_double(flat_number_as_f64(&st->vars[vi].val), out_iters);
        if (fl == -3) {
            return -3;
        }
        if (fl != 0) {
            return -2;
        }
    }
    return 0;
}

static int vm_resolve_loop_block_ip(VmState *st, const FlatBytecode *bc, const char *third_tok,
                                    uint32_t *out_ip);
static int vm_loop_line_third_block(const char *line, char *out_tok, size_t out_sz);

/* Returns: 1 = loop pushed; 2 = routed to #panic.any (ip updated); 0 = unhandled panic. */
static int setup_for(VmState *st, const FlatBytecode *bc, uint32_t *ip, const char *line,
                     uint32_t resume_ip, uint32_t block_off, int trace) {
    char limit_tok[64] = "";
    char item[64] = "";
    char block_tok[FGIR_MAX_LABEL] = "";
    const char *lp = strchr(line, '(');
    const char *rp = strrchr(line, ')');
    ForeachFrame *fr;
    int iters = 0;
    int ev;
    uint32_t loop_ip = block_off;
    int br;

    if (lp && rp && rp > lp) {
        char inner[256];
        char *ipp;
        char *tok;
        int part = 0;
        snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
        ipp = inner;
        while ((tok = flat_str_next(&ipp, ',')) != NULL) {
            if (part == 0) {
                snprintf(limit_tok, sizeof limit_tok, "%s", trim(tok));
            } else if (part == 1) {
                snprintf(item, sizeof item, "%s", trim(tok));
            }
            part++;
        }
    }
    if (vm_loop_line_third_block(line, block_tok, sizeof block_tok) == 0) {
        br = vm_resolve_loop_block_ip(st, bc, block_tok, &loop_ip);
        if (br != 0) {
            if (vm_jump_panic_any(st, bc, ip, "for.loop.block", trace) == 0) {
                return 2;
            }
            return 0;
        }
    }
    ev = eval_for_ntimes(st, limit_tok, &iters);
    if (ev != 0) {
        const char *preason = (ev == -3) ? "for.ntimes.negative" : "for.ntimes_type";
        if (vm_jump_panic_any(st, bc, ip, preason, trace) == 0) {
            return 2;
        }
        return 0;
    }
    if (st->loop_sp >= VM_MAX_FOREACH) {
        return 0;
    }
    fr = &st->loops[st->loop_sp++];
    fr->resume_ip = resume_ip;
    fr->loop_block_ip = loop_ip;
    snprintf(fr->item_var, sizeof fr->item_var, "%s", item);
    fr->loop_kind = LOOP_KIND_FOR;
    fr->list_id = 0;
    fr->item_count = iters;
    fr->index = 0;
    fr->list_retained = 0;
    if (fr->item_count > 0) {
        set_var_from_number(st, fr->item_var, 0.0);
    } else {
        st->loop_sp--;
    }
    return 1;
}

static void foreach_frame_end(VmState *st, ForeachFrame *fr) {
    if (fr->list_retained) {
        FlatValue lv;
        flat_value_set_list(&lv, fr->list_id);
        flat_value_release(st->coll, st->pool, &lv);
        fr->list_retained = 0;
    }
}

/* 1 = guard true, 0 = false, -1 = error (panic_out set). */
static int loop_cond_expr(VmState *st, const ForeachFrame *fr, char *expr, size_t expr_sz) {
    int vi;

    if (!fr->loop_cond_is_var) {
        snprintf(expr, expr_sz, "%s", fr->loop_cond);
        return 0;
    }
    vi = find_var(st, fr->loop_cond);
    if (vi < 0) {
        return -1;
    }
    if (st->vars[vi].val.tag == VAL_STR_INLINE) {
        snprintf(expr, expr_sz, "%s", st->vars[vi].val.u.ins.bytes);
        return 0;
    }
    if (st->vars[vi].val.tag == VAL_STR_REF) {
        size_t len = 0;
        const uint8_t *bp = flat_pool_read(st->pool, st->vars[vi].val.u.ref_id, &len);
        if (!bp || len >= expr_sz) {
            return -1;
        }
        memcpy(expr, bp, len);
        expr[len] = '\0';
        return 0;
    }
    return -1;
}

static int loop_eval_guard_frame(VmState *st, const ForeachFrame *fr, char *panic_out,
                                 size_t panic_sz) {
    char expr[FGIR_MAX_LINE];
    char (*names)[64];
    FlatValue *vals;
    uint8_t *has_ty;
    FlatSlotType *slot_ty;
    int gi;
    int grc;

    if (loop_cond_expr(st, fr, expr, sizeof expr) != 0) {
        if (panic_out && panic_sz > 0) {
            snprintf(panic_out, panic_sz, "while.cond.type");
        }
        return -1;
    }
    if (expr[0] == '\0') {
        if (panic_out && panic_sz > 0) {
            snprintf(panic_out, panic_sz, "guard.eval.expr");
        }
        return -1;
    }
    names = calloc((size_t)st->var_count, 64);
    vals = calloc((size_t)st->var_count, sizeof(FlatValue));
    has_ty = calloc((size_t)st->var_count, sizeof *has_ty);
    slot_ty = calloc((size_t)st->var_count, sizeof *slot_ty);
    if ((!names || !vals || !has_ty || !slot_ty) && st->var_count > 0) {
        free(names);
        free(vals);
        free(has_ty);
        free(slot_ty);
        if (panic_out && panic_sz > 0) {
            snprintf(panic_out, panic_sz, "memory.alloc");
        }
        return -1;
    }
    var_names_table(st, names);
    for (gi = 0; gi < st->var_count; gi++) {
        vals[gi] = st->vars[gi].val;
        if (st->vars[gi].has_slot_type) {
            has_ty[gi] = 1;
            slot_ty[gi] = st->vars[gi].slot_type;
        } else {
            flat_slot_type_clear(&slot_ty[gi]);
        }
    }
    grc = flat_value_eval_guard(expr, vals, st->var_count, names, st->pool, st->coll, has_ty,
                                slot_ty, panic_out, panic_sz, NULL);
    free(names);
    free(vals);
    free(has_ty);
    free(slot_ty);
    if (grc < 0) {
        if (panic_out && panic_sz > 0 && panic_out[0] == '\0') {
            snprintf(panic_out, panic_sz, "type.compare.incompatible");
        }
        return -1;
    }
    return grc ? 1 : 0;
}

/* Returns: 1 = frame pushed or 0 iterations; 2 = routed to #panic.any; 0 = unhandled panic. */
static int setup_cond_loop(VmState *st, const FlatBytecode *bc, uint32_t *ip, uint32_t resume_ip,
                           const uint8_t *payload, size_t payload_size, int trace, int loop_kind) {
    uint32_t loop_ip = 0;
    int cond_is_var = 0;
    const char *cond = "";
    ForeachFrame *fr;

    if (payload_size < 6) {
        return 0;
    }
    memcpy(&loop_ip, payload, 4);
    cond_is_var = payload[4] ? 1 : 0;
    cond = (const char *)(payload + 5);
    if (cond[0] == '\0' || loop_ip == 0) {
        if (vm_jump_panic_any(st, bc, ip, "while.loop.block", trace) == 0) {
            return 2;
        }
        return 0;
    }
    if (loop_kind == LOOP_KIND_WHILE) {
        ForeachFrame scratch;
        char panic[64];

        memset(&scratch, 0, sizeof scratch);
        snprintf(scratch.loop_cond, sizeof scratch.loop_cond, "%s", cond);
        scratch.loop_cond_is_var = cond_is_var;
        panic[0] = '\0';
        {
            int ev = loop_eval_guard_frame(st, &scratch, panic, sizeof panic);
            if (ev < 0) {
                if (vm_jump_panic_any(st, bc, ip, panic[0] ? panic : "while.cond.type", trace) ==
                    0) {
                    return 2;
                }
                return 0;
            }
            if (ev == 0) {
                return 1;
            }
        }
    }
    if (st->loop_sp >= VM_MAX_FOREACH) {
        return 0;
    }
    fr = &st->loops[st->loop_sp++];
    fr->resume_ip = resume_ip;
    fr->loop_block_ip = loop_ip;
    fr->loop_kind = loop_kind;
    fr->item_count = 0;
    fr->index = 0;
    fr->list_id = 0;
    fr->list_retained = 0;
    fr->item_var[0] = '\0';
    snprintf(fr->loop_cond, sizeof fr->loop_cond, "%s", cond);
    fr->loop_cond_is_var = cond_is_var;
    return 1;
}

static int setup_plain_loop(VmState *st, const FlatBytecode *bc, uint32_t *ip, uint32_t resume_ip,
                            const uint8_t *payload, size_t payload_size, int trace) {
    uint32_t loop_ip = 0;
    ForeachFrame *fr;

    if (payload_size < 4) {
        return 0;
    }
    memcpy(&loop_ip, payload, 4);
    if (loop_ip == 0) {
        if (vm_jump_panic_any(st, bc, ip, "loop.block", trace) == 0) {
            return 2;
        }
        return 0;
    }
    if (st->loop_sp >= VM_MAX_FOREACH) {
        return 0;
    }
    fr = &st->loops[st->loop_sp++];
    fr->resume_ip = resume_ip;
    fr->loop_block_ip = loop_ip;
    fr->loop_kind = LOOP_KIND_PLAIN;
    fr->item_count = 0;
    fr->index = 0;
    fr->list_id = 0;
    fr->list_retained = 0;
    fr->item_var[0] = '\0';
    fr->loop_cond[0] = '\0';
    fr->loop_cond_is_var = 0;
    return 1;
}

/* Returns: 1 = frame pushed (maybe 0 items); 2 = routed to #panic.any; 0 = unhandled panic. */
static int setup_foreach(VmState *st, const FlatBytecode *bc, uint32_t *ip, const char *line,
                          uint32_t resume_ip, uint32_t block_off, int trace) {
    char coll_expr[512] = "";
    char item[64] = "";
    char block_tok[FGIR_MAX_LABEL] = "";
    const char *lp = strchr(line, '(');
    const char *rp = strrchr(line, ')');
    ForeachFrame *fr;
    FlatValue cv;
    FlatValue *vals = NULL;
    char (*names)[64] = NULL;
    int i;
    uint32_t loop_ip = block_off;
    int br;

    if (lp && rp && rp > lp) {
        char inner[768];
        char *coll_t;
        char *item_t;
        char *block_t;
        snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
        if (flat_str_split_three(inner, &coll_t, &item_t, &block_t) == 0) {
            snprintf(coll_expr, sizeof coll_expr, "%s", trim(coll_t));
            snprintf(item, sizeof item, "%s", trim(item_t));
        }
    }
    if (vm_loop_line_third_block(line, block_tok, sizeof block_tok) == 0) {
        br = vm_resolve_loop_block_ip(st, bc, block_tok, &loop_ip);
        if (br != 0) {
            if (vm_jump_panic_any(st, bc, ip, "foreach.loop.block", trace) == 0) {
                return 2;
            }
            return 0;
        }
    }
    if (st->loop_sp >= VM_MAX_FOREACH) {
        return 0;
    }
    vals = calloc((size_t)st->var_count, sizeof(FlatValue));
    names = calloc((size_t)st->var_count, 64);
    if (!vals || !names) {
        free(vals);
        free(names);
        return 0;
    }
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
    }
    if (flat_value_parse_assign_rhs(coll_expr, &cv, st->pool, st->coll, vals, st->var_count,
                                    names) != 0 ||
        cv.tag != VAL_LIST) {
        free(vals);
        free(names);
        if (vm_jump_panic_any(st, bc, ip, "foreach.collection", trace) == 0) {
            return 2;
        }
        return 0;
    }
    free(vals);
    free(names);

    fr = &st->loops[st->loop_sp++];
    fr->resume_ip = resume_ip;
    fr->loop_block_ip = loop_ip;
    snprintf(fr->item_var, sizeof fr->item_var, "%s", item);
    fr->loop_kind = LOOP_KIND_FOREACH;
    fr->list_id = cv.u.coll_id;
    fr->list_retained = 0;
    fr->item_count = 0;
    if (flat_list_len(st->coll, fr->list_id, &fr->item_count) != 0) {
        fr->item_count = 0;
    }
    if (fr->item_count > 0) {
        FlatValue lv;
        flat_value_set_list(&lv, fr->list_id);
        flat_value_retain(st->coll, st->pool, &lv);
        fr->list_retained = 1;
    }
    fr->index = 0;
    if (fr->item_count > 0) {
        FlatValue el;
        if (flat_list_get(st->coll, fr->list_id, 0, &el) == 0) {
            set_var_value(st, fr->item_var, &el, NULL, 0, 0, NULL, 0);
        }
    } else {
        foreach_frame_end(st, fr);
        st->loop_sp--;
    }
    return 1;
}

static void vm_teardown(VmState *st, int rc) {
    (void)rc;
    free(st->guard_names);
    st->guard_names = NULL;
    free(st->guard_vals);
    st->guard_vals = NULL;
    free(st->guard_has_ty);
    st->guard_has_ty = NULL;
    free(st->guard_slot_ty);
    st->guard_slot_ty = NULL;
    flat_external_error_clear(&st->external_error);
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
    if (!st->runtime_context) flat_native_proc_owner_destroy((void *)st->pool);
#endif
#if FLAT_WITH_FFI
    flat_ffi_runtime_destroy(&st->ffi);
#endif
    flat_executor_instr_stack_clear(&st->executor);
    flat_executor_context_reset(&st->executor);
    if (st->csv) {
        flat_csv_runtime_destroy(st->csv);
        st->csv = NULL;
    }
#if FLAT_WITH_DBSL
    flat_dbsl_runtime_destroy(&st->dbsl);
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
    if (st->dbmar_backend.ops && st->dbmar_backend.ops->destroy)
        st->dbmar_backend.ops->destroy(st->dbmar_backend.state);
#endif
#if FLAT_WITH_DBMAR
    flat_dbmar_runtime_destroy(&st->dbmar);
#endif
#if FLAT_WITH_DBLM
    flat_dblm_runtime_destroy(&st->dblm);
#endif
#if FLAT_WITH_HTTP
    flat_http_runtime_destroy(&st->http);
#endif
#if FLAT_WITH_DOM
    flat_dom_runtime_destroy(st->dom);
    st->dom = NULL;
#endif
    if (st->vcx) {
        flat_vcx_runtime_destroy(st->vcx, st->coll, st->pool, &st->files);
        st->vcx = NULL;
        st->vars = NULL;
        st->var_count = 0;
    }
    flat_io_ctx_destroy(st->io_ctx);
    st->io_ctx = NULL;
    flat_file_table_close_all(&st->files);
    free(st->jump_block_entry_count);
    st->jump_block_entry_count = NULL;
    flat_coll_destroy(st->coll);
    flat_pool_destroy(st->pool);
    flat_env_context_destroy(&st->env);
    st->resources_active = 0;
}

static const char *opcode_name(uint8_t opcode) {
    switch ((OpCode)opcode) {
    case OP_ASSIGN:
        return "ASSIGN";
    case OP_GUARD:
        return "GUARD";
    case OP_CALL:
        return "CALL";
    case OP_CALL_BLOCK:
        return "CALL_BLOCK";
    case OP_RETURN:
        return "RETURN";
    case OP_NEXT:
        return "NEXT";
    case OP_FOREACH:
        return "FOREACH";
    case OP_FOR:
        return "FOR";
    case OP_WHILE:
        return "WHILE";
    case OP_DOWHILE:
        return "DOWHILE";
    case OP_LOOP:
        return "LOOP";
    case OP_LIST_PATH_DELETE:
        return "LIST_PATH_DELETE";
    case OP_OK:
        return "OK";
    case OP_FAIL:
        return "FAIL";
    case OP_PANIC:
        return "PANIC";
    case OP_IO:
        return "IO";
    case OP_NATIVE:
        return "NATIVE";
    case OP_FREE:
        return "FREE";
    case OP_PANIC_RESET:
        return "PANIC_RESET";
    case OP_PANIC_REASON:
        return "PANIC_REASON";
    case OP_PANIC_LOC:
        return "PANIC_LOC";
    case OP_JUMP:
        return "JUMP";
    case OP_CALL_FUNCTION:
        return "CALL_FUNCTION";
    default:
        return "?";
    }
}

static int vm_get_var_copy(VmState *st, const char *name, FlatValue *out) {
    int i = find_var(st, name);
    if (i < 0) {
        return -1;
    }
    *out = st->vars[i].val;
    flat_value_retain(st->coll, st->pool, out);
    return 0;
}

static int vm_apply_call_function(VmState *st, const FlatBytecode *bc, const uint8_t *payload,
                                    uint8_t psz, uint32_t *ip, int trace) {
    uint16_t fi;
    uint8_t argc;
    uint8_t is_global;
    const char *formal;
    const char *callee_rets[FGIR_MAX_FUNC_RETURNS];
    size_t pos = 0;
    const FlatFbFunctionEntry *fn;
    uint32_t calle_id;
    uint32_t instr_id;
    uint32_t exec_ip;
    char panic[64];
    FlatValue nv;
    int i;
    uint8_t return_slot_count = 0;

    (void)trace;
    if (!st->vcx || !bc->functions || bc->function_count == 0) {
        return -1;
    }
    if (psz < 4) {
        return -1;
    }
    fi = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
    argc = payload[2];
    is_global = payload[3];
    pos = 4;
    if (fi == FLAT_FUNC_CALL_FI_DYNAMIC) {
        const char *fname;
        const char *tag_expr;
        char spec[256];
        char canon[256];
        FlatValue tv;
        int call_has_tag = 1;

        if (pos >= psz) {
            return -1;
        }
        fname = (const char *)(payload + pos);
        pos += strlen(fname) + 1;
        if (pos >= psz) {
            return -1;
        }
        tag_expr = (const char *)(payload + pos);
        pos += strlen(tag_expr) + 1;
        spec[0] = '\0';
        memset(&tv, 0, sizeof tv);
        if (tag_expr[0] != '\0') {
            char tbuf[512];
            size_t scratch_n = st->var_slots_max > 0 ? st->var_slots_max : 1u;
            FlatValue *vals = calloc(scratch_n, sizeof *vals);
            char (*names)[64] = calloc(scratch_n, 64);
            int vi;
            int eval_ok = 0;

            if (!vals || !names) {
                free(vals);
                free(names);
                return -1;
            }
            var_names_table(st, names);
            for (vi = 0; vi < st->var_count; vi++) {
                vals[vi] = st->vars[vi].val;
            }
            snprintf(tbuf, sizeof tbuf, "%s", tag_expr);
            flat_native_trim(tbuf);
            if (flat_value_parse_assign_rhs(tbuf, &tv, st->pool, st->coll, vals, st->var_count,
                                            names) == 0) {
                eval_ok = 1;
            }
            free(vals);
            free(names);
            if (!eval_ok) {
                snprintf(st->panic_reason, sizeof st->panic_reason, "%s", "type.tag.arg");
                return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            }
            if (tv.tag != VAL_STR_INLINE && tv.tag != VAL_STR_REF) {
                snprintf(st->panic_reason, sizeof st->panic_reason, "%s", "type.tag.arg");
                flat_value_release(st->coll, st->pool, &tv);
                return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            }
            if (tv.tag == VAL_STR_INLINE) {
                memcpy(spec, tv.u.ins.bytes, tv.u.ins.len);
                spec[tv.u.ins.len] = '\0';
            } else {
                size_t len = 0;
                const uint8_t *p = flat_pool_read(st->pool, tv.u.ref_id, &len);
                if (!p || len >= sizeof spec) {
                    flat_value_release(st->coll, st->pool, &tv);
                    return -1;
                }
                memcpy(spec, p, len);
                spec[len] = '\0';
            }
            flat_value_release(st->coll, st->pool, &tv);
        }
        if (spec[0] == '\0') {
            call_has_tag = 1;
            canon[0] = '\0';
        } else if (flat_func_tag_canonical_from_runtime_string(spec, canon, sizeof canon) != 0) {
            snprintf(st->panic_reason, sizeof st->panic_reason, "%s", "type.tag.not_accepted");
            return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        }
        fi = flat_fb_resolve_function_index(bc, fname, argc, call_has_tag, canon, st->panic_reason,
                                            sizeof st->panic_reason);
        if (fi == UINT16_MAX || fi >= bc->function_count) {
            return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
        }
    }
    if (fi >= bc->function_count) {
        return -1;
    }
    fn = &bc->functions[fi];
    if (argc != fn->param_count) {
        return -1;
    }
    for (i = 0; i < (int)argc; i++) {
        if (fn->param_has_type[i] && fn->param_type_spec[i][0] != '\0') {
            char tmp[24];
            FlatValue argv;
            FlatSlotType contract;
            FlatValue checked;
            char chk[64];

            snprintf(tmp, sizeof tmp, "__fl_tmp_%d", i);
            if (vm_get_var_copy(st, tmp, &argv) != 0) {
                return -1;
            }
            flat_slot_type_clear(&contract);
            if (flat_slot_type_parse_spec(fn->param_type_spec[i], &contract, &bc->schemas, panic,
                                          sizeof panic) != 0) {
                flat_value_release(st->coll, st->pool, &argv);
                return -1;
            }
            checked = argv;
            if (flat_slot_type_check_value(&contract, &argv, st->pool, st->coll, &bc->schemas,
                                           &checked, chk, sizeof chk) != 0) {
                flat_value_release(st->coll, st->pool, &argv);
                snprintf(st->panic_reason, sizeof st->panic_reason, "%s",
                         chk[0] ? chk : "type.call.arg");
                return vm_jump_panic_any(st, bc, ip, st->panic_reason, trace);
            }
            flat_value_release(st->coll, st->pool, &argv);
        }
    }
    return_slot_count = fn->return_count;
    if (return_slot_count == 0) {
        return_slot_count = 1;
    }
    for (i = 0; i < (int)return_slot_count; i++) {
        if (pos >= psz) {
            return -1;
        }
        callee_rets[i] = (const char *)(payload + pos);
        if (callee_rets[i][0] == '\0') {
            return -1;
        }
        pos += strlen(callee_rets[i]) + 1;
    }
    (void)is_global;

    calle_id = flat_vcx_current_id(st->vcx);
    if (flat_vcx_create(st->vcx, FLAT_FUNC_INSTR_VCX_FIXED + (uint32_t)argc, &instr_id, panic,
                        sizeof panic) != 0) {
        return -1;
    }
    flat_value_set_number(&nv, (double)fn->impl_block_id);
    if (flat_vcx_set_named_var(st->vcx, instr_id, "targetBlock", &nv, st->coll, st->pool,
                                  &st->files, &st->live, panic, sizeof panic) != 0) {
        flat_value_release(st->coll, st->pool, &nv);
        return -1;
    }
    flat_value_release(st->coll, st->pool, &nv);
    flat_value_set_number(&nv, (double)calle_id);
    if (flat_vcx_set_named_var(st->vcx, instr_id, "calleVcx", &nv, st->coll, st->pool, &st->files,
                                  &st->live, panic, sizeof panic) != 0) {
        flat_value_release(st->coll, st->pool, &nv);
        return -1;
    }
    flat_value_release(st->coll, st->pool, &nv);
    if (return_slot_count > 1) {
        int ri;
        for (ri = 0; ri < (int)return_slot_count; ri++) {
            char slot[24];
            snprintf(slot, sizeof slot, "calleReturn_%d", ri);
            flat_value_set_str_inline(&nv, callee_rets[ri], strlen(callee_rets[ri]));
            if (flat_vcx_set_named_var(st->vcx, instr_id, slot, &nv, st->coll, st->pool, &st->files,
                                          &st->live, panic, sizeof panic) != 0) {
                return -1;
            }
        }
    } else {
        flat_value_set_str_inline(&nv, fn->return_name, strlen(fn->return_name));
        if (flat_vcx_set_named_var(st->vcx, instr_id, "returnVar", &nv, st->coll, st->pool,
                                      &st->files, &st->live, panic, sizeof panic) != 0) {
            return -1;
        }
        flat_value_set_str_inline(&nv, callee_rets[0], strlen(callee_rets[0]));
        if (flat_vcx_set_named_var(st->vcx, instr_id, "calleReturnVar", &nv, st->coll, st->pool,
                                      &st->files, &st->live, panic, sizeof panic) != 0) {
            return -1;
        }
    }
    flat_value_set_number(&nv, (double)fn->func_vcx_slots);
    if (flat_vcx_set_named_var(st->vcx, instr_id, "funcVcxSlots", &nv, st->coll, st->pool,
                                  &st->files, &st->live, panic, sizeof panic) != 0) {
        flat_value_release(st->coll, st->pool, &nv);
        return -1;
    }
    flat_value_release(st->coll, st->pool, &nv);
    flat_value_set_number(&nv, (double)fi);
    if (flat_vcx_set_named_var(st->vcx, instr_id, "__fl_funcIndex", &nv, st->coll, st->pool,
                                  &st->files, &st->live, panic, sizeof panic) != 0) {
        flat_value_release(st->coll, st->pool, &nv);
        return -1;
    }
    flat_value_release(st->coll, st->pool, &nv);

    {
        FlatValue items[FGIR_MAX_FUNC_PARAMS * 2];
        FlatValue listv;
        uint32_t list_id;
        int nformal = fn->param_count;
        formal = (const char *)(payload + pos);
        for (i = 0; i < nformal; i++) {
            flat_value_set_str_inline(&items[i], formal, strlen(formal));
            formal += strlen(formal) + 1;
        }
        if (flat_list_build(st->coll, st->pool, items, nformal, &list_id) != 0) {
            return -1;
        }
        flat_value_set_list(&listv, list_id);
        if (flat_vcx_set_named_var(st->vcx, instr_id, "funcParamNames", &listv, st->coll, st->pool,
                                      &st->files, &st->live, panic, sizeof panic) != 0) {
            return -1;
        }
        for (i = 0; i < nformal; i++) {
            char pin[24];
            snprintf(pin, sizeof pin, "param_in_%d", i);
            flat_value_set_str_inline(&items[i], pin, strlen(pin));
        }
        if (flat_list_build(st->coll, st->pool, items, nformal, &list_id) != 0) {
            return -1;
        }
        flat_value_set_list(&listv, list_id);
        if (flat_vcx_set_named_var(st->vcx, instr_id, "paramSrcNames", &listv, st->coll, st->pool,
                                      &st->files, &st->live, panic, sizeof panic) != 0) {
            return -1;
        }
    }

    for (i = 0; i < (int)argc; i++) {
        char tmp[24];
        char pin[24];
        FlatValue argv;
        snprintf(tmp, sizeof tmp, "__fl_tmp_%d", i);
        snprintf(pin, sizeof pin, "param_in_%d", i);
        if (vm_get_var_copy(st, tmp, &argv) != 0) {
            return -1;
        }
        if (flat_vcx_set_named_var(st->vcx, instr_id, pin, &argv, st->coll, st->pool, &st->files,
                                      &st->live, panic, sizeof panic) != 0) {
            flat_value_release(st->coll, st->pool, &argv);
            return -1;
        }
        flat_value_release(st->coll, st->pool, &argv);
    }

    if (vm_ip_for_block_id(bc, fn->executor_block_id, &exec_ip) != 0) {
        return -1;
    }
    if (st->call_sp >= VM_MAX_CALL) {
        return -1;
    }
    st->calls[st->call_sp].return_ip = *ip + 2u + psz;
    st->calls[st->call_sp].func_instr_ctx = instr_id;
    st->calls[st->call_sp].continuation_kind = FLAT_TASK_NATIVE_CONTINUATION_NONE;
    st->calls[st->call_sp].continuation_token = 0;
    st->call_sp++;
    st->executor.last_call_function_sp = st->call_sp;
    *ip = exec_ip;
    return 0;
}

static void trace_vars_dump(const VmState *st) {
    int i;
    fprintf(stderr, "[trace-vars] %d var(s):\n", st->var_count);
    for (i = 0; i < st->var_count; i++) {
        fprintf(stderr, "  %s = ", st->vars[i].name);
        flat_value_fprint(stderr, &st->vars[i].val, st->pool, st->coll);
        fputc('\n', stderr);
    }
}

static void vm_native_decls_at_ip(const FlatBytecode *bc, uint32_t ip,
                                  const FlatOptionalNativeDecl **decls_out, int *count_out) {
    int bi;

    *decls_out = bc->optional_natives;
    *count_out = bc->optional_native_count;
    bi = vm_block_index(bc, ip);
    if (bi >= 0 && bc->native_units && bc->block_native_unit &&
        (size_t)bi < bc->block_count) {
        int ui = (int)bc->block_native_unit[bi];
        if (ui >= 0 && ui < bc->native_unit_count) {
            *decls_out = bc->native_units[ui].decls;
            *count_out = bc->native_units[ui].decl_count;
        }
    }
}

static int vm_block_index(const FlatBytecode *bc, uint32_t ip) {
    size_t i;

    if (!bc || !bc->blocks) {
        return -1;
    }
    for (i = 0; i < bc->block_count; i++) {
        uint32_t start = bc->blocks[i].offset;
        uint32_t end = (i + 1 < bc->block_count) ? bc->blocks[i + 1].offset : (uint32_t)bc->size;
        if (ip >= start && ip < end) {
            return (int)i;
        }
    }
    return -1;
}

static int vm_number_to_u32_block_id(double d, uint32_t *out) {
    if (!out || d != d || d < 0.0 || d > (double)UINT32_MAX) {
        return -1;
    }
    if (floor(d) != d) {
        return -1;
    }
    *out = (uint32_t)d;
    return 0;
}

static int vm_ip_for_block_id(const FlatBytecode *bc, uint32_t block_id, uint32_t *out_ip) {
    size_t i;

    if (!bc || !bc->blocks || !out_ip) {
        return -1;
    }
    for (i = 0; i < bc->block_count; i++) {
        if (bc->blocks[i].block_id == block_id) {
            *out_ip = bc->blocks[i].offset;
            return 0;
        }
    }
    return -1;
}

static void vm_strip_block_quotes(char *t) {
    size_t n;

    if (!t || !t[0]) {
        return;
    }
    if (t[0] == '\'' || t[0] == '"') {
        n = strlen(t);
        if (n >= 2 && t[n - 1] == t[0]) {
            t[n - 1] = '\0';
            memmove(t, t + 1, n - 1);
        }
    }
}

static int vm_ip_for_block_label(const FlatBytecode *bc, const char *label, uint32_t *out_ip) {
    size_t i;
    char norm[FGIR_MAX_LABEL];

    if (!bc || !label || !out_ip) {
        return -1;
    }
    snprintf(norm, sizeof norm, "%s", label);
    while (norm[0] == ' ' || norm[0] == '\t') {
        memmove(norm, norm + 1, strlen(norm));
    }
    if (norm[0] != '#') {
        size_t n = strlen(norm);
        if (n + 1 >= sizeof norm) {
            return -1;
        }
        memmove(norm + 1, norm, n + 1);
        norm[0] = '#';
    }
    if (bc->block_labels) {
        for (i = 0; i < bc->block_count; i++) {
            if (strcmp(bc->block_labels[i], norm) == 0) {
                *out_ip = bc->blocks[i].offset;
                return 0;
            }
        }
    }
    {
        uint32_t want = flat_label_hash(norm);
        for (i = 0; i < bc->block_count; i++) {
            if (bc->blocks[i].block_id == want) {
                *out_ip = bc->blocks[i].offset;
                return 0;
            }
        }
    }
    return -1;
}

/* -2 = bad arg; -3 = bad block id number; 0 = ok */
static int vm_resolve_loop_block_ip(VmState *st, const FlatBytecode *bc, const char *third_tok,
                                    uint32_t *out_ip) {
    char tokbuf[FGIR_MAX_LABEL];
    char label[FGIR_MAX_LABEL];
    FlatValue v;
    char (*names)[64] = NULL;
    FlatValue *vals = NULL;
    int i;
    int rc = -1;

    if (!st || !bc || !third_tok || !out_ip) {
        return -1;
    }
    snprintf(tokbuf, sizeof tokbuf, "%s", third_tok);
    vm_strip_block_quotes(tokbuf);
    if (tokbuf[0] == '#') {
        if (vm_ip_for_block_label(bc, tokbuf, out_ip) == 0) {
            return 0;
        }
        return -1;
    }
    names = calloc(st->var_slots_max > 0 ? st->var_slots_max : 1u, 64);
    vals = calloc(st->var_slots_max > 0 ? st->var_slots_max : 1u, sizeof *vals);
    if (!names || !vals) {
        goto done;
    }
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
    }
    if (flat_value_parse_assign_rhs(tokbuf, &v, st->pool, st->coll, vals, st->var_count, names) !=
        0) {
        rc = -2;
        goto done;
    }
    if (v.tag == VAL_NUMBER) {
        uint32_t bid = 0;
        if (vm_number_to_u32_block_id(flat_number_as_f64(&v), &bid) != 0) {
            rc = -3;
            goto done;
        }
        if (vm_ip_for_block_id(bc, bid, out_ip) == 0) {
            rc = 0;
        }
        goto done;
    }
    if (flat_value_get_cstr(&v, st->pool, label, sizeof label) != 0) {
        rc = -2;
        goto done;
    }
    vm_strip_block_quotes(label);
    if (vm_ip_for_block_label(bc, label, out_ip) == 0) {
        rc = 0;
    }
done:
    free(vals);
    free(names);
    return rc;
}

static int vm_loop_line_third_block(const char *line, char *out_tok, size_t out_sz) {
    const char *lp;
    const char *rp;
    char inner[768];
    char *a;
    char *b;
    char *c;

    if (!line || !out_tok || out_sz == 0) {
        return -1;
    }
    out_tok[0] = '\0';
    lp = strchr(line, '(');
    rp = strrchr(line, ')');
    if (!lp || !rp || rp <= lp) {
        return -1;
    }
    snprintf(inner, sizeof inner, "%.*s", (int)(rp - lp - 1), lp + 1);
    if (flat_str_split_three(inner, &a, &b, &c) != 0) {
        return -1;
    }
    (void)a;
    (void)b;
    snprintf(out_tok, out_sz, "%s", trim(c));
    return 0;
}

static int vm_eval_block_id_expr(VmState *st, const char *expr, uint32_t *out_id) {
    FlatValue v;
    char (*names)[64] = NULL;
    FlatValue *vals = NULL;
    int i;
    int rc = -1;

    if (!st || !expr || !out_id) {
        return -1;
    }
    names = calloc(st->var_slots_max > 0 ? st->var_slots_max : 1u, 64);
    vals = calloc(st->var_slots_max > 0 ? st->var_slots_max : 1u, sizeof *vals);
    if (!names || !vals) {
        goto done;
    }
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
    }
    if (flat_value_parse_assign_rhs(expr, &v, st->pool, st->coll, vals, st->var_count, names) != 0) {
        goto done;
    }
    if (v.tag != VAL_NUMBER) {
        rc = -2;
        goto done;
    }
    if (vm_number_to_u32_block_id(flat_number_as_f64(&v), out_id) != 0) {
        rc = -3;
        goto done;
    }
    rc = 0;
done:
    free(vals);
    free(names);
    return rc;
}

static void vm_fill_native_expr_ctx(VmState *st, const FlatBytecode *bc, uint32_t ip,
                                    FlatNativeCtx *ctx, FlatValue *vals, char (*names)[64],
                                    FlatSlotType *slot_types, uint8_t *has_types,
                                    uint8_t *frozen_flags, uint8_t *const_flags) {
    int i;

    memset(ctx, 0, sizeof *ctx);
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
        slot_types[i] = st->vars[i].slot_type;
        has_types[i] = (uint8_t)st->vars[i].has_slot_type;
        frozen_flags[i] = st->vars[i].slot_frozen;
        const_flags[i] = st->vars[i].slot_const;
    }
    ctx->pool = st->pool;
    ctx->coll = st->coll;
    ctx->vars = vals;
    ctx->var_count = st->var_count;
    ctx->var_names = names;
    ctx->mem_live = &st->live;
    ctx->vars_max = st->var_slots_max;
    ctx->bc = st->bc;
    ctx->io_ctx = st->io_ctx;
    ctx->file_tbl = &st->files;
    ctx->vcx = st->vcx;
    ctx->executor = &st->executor;
    ctx->call_instr_id = vm_resolve_call_instr_ctx(st);
    ctx->rng = &st->rng;
    ctx->date = &st->date;
    ctx->env = &st->env;
    ctx->path = &st->path;
    ctx->native_runtime = &st->native_runtime;
    ctx->task_bridge = &st->task_bridge;
    ctx->runtime_context = st->runtime_context;
#if FLAT_WITH_DBSL
    ctx->dbsl = &st->dbsl;
#else
    ctx->dbsl = NULL;
#endif
#if FLAT_WITH_DBMAR
    ctx->dbmar = &st->dbmar;
#else
    ctx->dbmar = NULL;
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
    ctx->dbmar_backend = &st->dbmar_backend;
#else
    ctx->dbmar_backend = NULL;
#endif
#if FLAT_WITH_DBLM
    ctx->dblm = &st->dblm;
#else
    ctx->dblm = NULL;
#endif
    ctx->external_error = &st->external_error;
    ctx->csv = st->csv;
    ctx->clock = &st->clock;
#if FLAT_WITH_HTTP
    ctx->http = &st->http;
#else
    ctx->http = NULL;
#endif
#if FLAT_WITH_DOM
    ctx->dom = st->dom;
#else
    ctx->dom = NULL;
#endif
    ctx->var_slot_types = slot_types;
    ctx->var_has_slot_type = has_types;
    ctx->var_slot_frozen = frozen_flags;
    ctx->var_slot_const = const_flags;
    ctx->panic_detail[0] = '\0';
    vm_native_decls_at_ip(bc, ip, &ctx->doc_decls, &ctx->doc_decl_count);
}

static int run_native_call(VmState *st, const FlatBytecode *bc, uint32_t *ip, uint16_t native_id,
                           const char *inner, const char *bind, uint8_t mod, uint32_t or_target,
                           int trace) {
    FlatValue result;
    FlatIoStatus ios;
    FlatNativeCtx ctx;

    memset(&result, 0, sizeof result);
    FlatValue *vals = NULL;
    char (*names)[64] = NULL;
    FlatSlotType *slot_types = NULL;
    uint8_t *has_types = NULL;
    uint8_t *frozen_flags = NULL;
    uint8_t *const_flags = NULL;
    size_t scratch_n;
    int i;
    int rc = 0;
    char inner_work[4096];

    scratch_n = st->var_slots_max > 0 ? st->var_slots_max : 1u;
    vals = calloc(scratch_n, sizeof *vals);
    names = calloc(scratch_n, 64);
    slot_types = calloc(scratch_n, sizeof *slot_types);
    has_types = calloc(scratch_n, sizeof *has_types);
    frozen_flags = calloc(scratch_n, sizeof *frozen_flags);
    const_flags = calloc(scratch_n, sizeof *const_flags);
    if (!vals || !names || !slot_types || !has_types || !frozen_flags || !const_flags) {
        free(vals);
        free(names);
        free(slot_types);
        free(has_types);
        free(frozen_flags);
        free(const_flags);
        return 0;
    }

    memset(&ctx, 0, sizeof ctx);
    var_names_table(st, names);
    for (i = 0; i < st->var_count; i++) {
        vals[i] = st->vars[i].val;
        slot_types[i] = st->vars[i].slot_type;
        has_types[i] = (uint8_t)st->vars[i].has_slot_type;
        frozen_flags[i] = st->vars[i].slot_frozen;
        const_flags[i] = st->vars[i].slot_const;
    }
    ctx.pool = st->pool;
    ctx.coll = st->coll;
    ctx.vars = vals;
    ctx.var_count = st->var_count;
    ctx.var_names = names;
    vm_native_attach_inner(&ctx, inner_work, inner);
    ctx.out = &result;
    ctx.io_status = &ios;
    ctx.mem_live = &st->live;
    ctx.vars_max = st->var_slots_max;
    ctx.bc = st->bc;
    ctx.io_ctx = st->io_ctx;
    ctx.file_tbl = &st->files;
    ctx.vcx = st->vcx;
    ctx.executor = &st->executor;
    ctx.call_instr_id = vm_resolve_call_instr_ctx(st);
    ctx.rng = &st->rng;
    ctx.date = &st->date;
    ctx.env = &st->env;
    ctx.path = &st->path;
    ctx.native_runtime = &st->native_runtime;
    ctx.task_bridge = &st->task_bridge;
    ctx.runtime_context = st->runtime_context;
#if FLAT_WITH_DBSL
    ctx.dbsl = &st->dbsl;
#else
    ctx.dbsl = NULL;
#endif
#if FLAT_WITH_DBMAR
    ctx.dbmar = &st->dbmar;
#else
    ctx.dbmar = NULL;
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
    ctx.dbmar_backend = &st->dbmar_backend;
#else
    ctx.dbmar_backend = NULL;
#endif
#if FLAT_WITH_DBLM
    ctx.dblm = &st->dblm;
#else
    ctx.dblm = NULL;
#endif
    ctx.external_error = &st->external_error;
#if FLAT_WITH_FFI
    ctx.ffi = &st->ffi;
#endif
    st->executor.call_instr_id = ctx.call_instr_id;
    ctx.csv = st->csv;
    ctx.clock = &st->clock;
#if FLAT_WITH_HTTP
    ctx.http = &st->http;
#else
    ctx.http = NULL;
#endif
#if FLAT_WITH_DOM
    ctx.dom = st->dom;
#else
    ctx.dom = NULL;
#endif
    ctx.var_slot_types = slot_types;
    ctx.var_has_slot_type = has_types;
    ctx.var_slot_frozen = frozen_flags;
    ctx.var_slot_const = const_flags;
    ctx.panic_detail[0] = '\0';
    vm_native_decls_at_ip(bc, *ip, &ctx.doc_decls, &ctx.doc_decl_count);
    ios = FLAT_IO_OK;
    if (flat_native_tag_reject_untagged_native(&ctx, native_id) != 0) {
        ios = FLAT_IO_ERR;
        rc = vm_line_mod_outcome(st, bc, ip, native_id, mod, or_target, -1, ios, ctx.panic_detail,
                                 trace);
        goto done;
    }
    {
        int invoke_rc = flat_native_invoke(native_id, &ctx);
        rc = vm_line_mod_outcome(st, bc, ip, native_id, mod, or_target, invoke_rc, ios,
                                 ctx.panic_detail, trace);
        if (rc != 0) {
            goto done;
        }
        /* A retryable native has not completed its operation. Do not bind its
         * provisional output; the same OP_NATIVE will be invoked after wakeup. */
        if (invoke_rc == 0 && ctx.task_bridge && ctx.task_bridge->retry_requested) {
            rc = 0;
            goto done;
        }
        if (invoke_rc == 0 && ios == FLAT_IO_OK && bind && bind[0] != '\0') {
            set_var_value(st, bind, &result, NULL, 0, 0, NULL, 0);
        }
        rc = 0;
    }
done:
    free(vals);
    free(names);
    free(slot_types);
    free(has_types);
    free(frozen_flags);
    free(const_flags);
    return rc;
}

static int apply_io_legacy(VmState *st, const FlatBytecode *bc, uint32_t *ip, const char *payload,
                           int trace) {
    const char *line = payload;
    const char *bind = line + strlen(line) + 1;
    uint16_t id;
    char inner[4096];

    if (flat_native_split_call(line, &id, inner, sizeof inner) != 0) {
        return 0;
    }
    return run_native_call(st, bc, ip, id, inner, bind, FLAT_LINE_MOD_NONE, 0, trace);
}

static int apply_native(VmState *st, const FlatBytecode *bc, uint32_t *ip, const uint8_t *payload,
                        uint8_t payload_size, int trace) {
    uint16_t id;
    const char *inner;
    const char *bind;
    size_t base_end;
    uint8_t mod = FLAT_LINE_MOD_NONE;
    uint32_t or_target = 0;

    if (payload_size < 3) {
        return 0;
    }
    id = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
    inner = (const char *)(payload + 2);
    bind = inner + strlen(inner) + 1;
    if ((size_t)(bind - (const char *)payload) + strlen(bind) + 1 > payload_size) {
        return 0;
    }
    base_end = (size_t)(bind - (const char *)payload) + strlen(bind) + 1;
    if (payload_size >= base_end + 1) {
        mod = payload[base_end];
        if (payload_size >= base_end + 5) {
            memcpy(&or_target, payload + base_end + 1, 4);
        }
    }
    return run_native_call(st, bc, ip, id, inner, bind, mod, or_target, trace);
}

int flat_vm_run(const FlatBytecode *bc) {
    return flat_vm_run_opts(bc, NULL);
}

static int vm_state_execute(VmState *st_ptr, const FlatVmOptions *opts,
                            uint64_t instruction_budget) {
#define st (*st_ptr)
#define ip (st.ip)
#define entry_index (st.entry_index)
#define guard_names (st.guard_names)
#define guard_vals (st.guard_vals)
#define guard_has_ty (st.guard_has_ty)
#define guard_slot_ty (st.guard_slot_ty)
    const FlatBytecode *bc = st.bc;
    int trace = opts && opts->trace;
    int trace_vars = opts && opts->trace_vars;
    uint64_t instructions_this_step = 0;

    if (opts && opts->out_termination) {
        *opts->out_termination = (int)FLAT_TERM_UNKNOWN;
    }

    for (;;) {
        uint8_t opcode;
        uint8_t payload_size;
        const uint8_t *payload;

        /* Yield only at the top of the dispatch loop. The previous opcode has
         * completed and updated st.ip, so resume never repeats its side effects. */
        if (instruction_budget > 0 && instructions_this_step >= instruction_budget) {
            return FLAT_VM_STATE_YIELDED;
        }

        if (opts && opts->max_steps > 0) {
            st.step_count++;
            if (st.step_count > opts->max_steps) {
                if (vm_jump_panic_any(&st, bc, &ip, "vm.step_limit", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC,
                                     opts);
                }
                continue;
            }
        }

        if ((size_t)ip + 2 > bc->code_size) {
            return vm_finish(&st, (char *)guard_names, guard_vals, 0, FLAT_TERM_COMPLETE, opts);
        }
        opcode = bc->data[ip];
        payload_size = bc->data[ip + 1];
        if ((size_t)ip + 2 + payload_size > bc->code_size) {
            return vm_finish(&st, (char *)guard_names, guard_vals, 1, vm_term_for_exit1(&st),
                             opts);
        }
        payload = &bc->data[ip + 2];
        flat_pool_reap_idle(st.pool);
        flat_coll_reap_idle(st.coll, st.pool);

        if (trace || trace_vars) {
            fprintf(stderr, "[trace] ip=%u op=%s(0x%02x) len=%u", ip, opcode_name(opcode), opcode,
                    (unsigned)payload_size);
            if (opcode == OP_ASSIGN) {
                const char *pt = (const char *)payload;
                if (payload_size > 1) {
                    pt++;
                }
                fprintf(stderr, " %s", pt);
            } else if (opcode == OP_IO) {
                fprintf(stderr, " %s", (const char *)payload);
            } else if (opcode == OP_NATIVE && payload_size >= 2) {
                uint16_t nid = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
                fprintf(stderr, " %s", flat_native_name(nid));
            } else if (opcode == OP_GUARD && payload_size > 4) {
                fprintf(stderr, " %s", (const char *)(payload + 4));
            }
            fputc('\n', stderr);
        }
        if (trace_vars) {
            trace_vars_dump(&st);
        }

        instructions_this_step++;
        switch (opcode) {
        case OP_OK:
            return vm_finish(&st, (char *)guard_names, guard_vals, 0, FLAT_TERM_OK, opts);
        case OP_FAIL:
            return vm_finish(&st, (char *)guard_names, guard_vals, 2, FLAT_TERM_FAIL, opts);
        case OP_NEXT:
            /* Loop continuation wins over call return: a for/foreach body may live
             * inside an OP_CALL block (call #worker with for in the body). */
            if (st.loop_sp > 0) {
                ForeachFrame *fr = &st.loops[st.loop_sp - 1];
                if (fr->loop_kind == LOOP_KIND_PLAIN) {
                    ip = fr->loop_block_ip;
                    continue;
                }
                if (fr->loop_kind == LOOP_KIND_WHILE || fr->loop_kind == LOOP_KIND_DOWHILE) {
                    char panic[64];
                    int ev;

                    panic[0] = '\0';
                    ev = loop_eval_guard_frame(&st, fr, panic, sizeof panic);
                    if (ev < 0) {
                        if (vm_jump_panic_any(&st, bc, &ip, panic[0] ? panic : "while.cond.type",
                                              trace) != 0) {
                            return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                             FLAT_TERM_PANIC, opts);
                        }
                        continue;
                    }
                    if (ev > 0) {
                        ip = fr->loop_block_ip;
                        continue;
                    }
                    foreach_frame_end(&st, fr);
                    st.loop_sp--;
                    ip = fr->resume_ip;
                    continue;
                }
                fr->index++;
                if (fr->index < fr->item_count) {
                    if (fr->loop_kind == LOOP_KIND_FOR) {
                        set_var_from_number(&st, fr->item_var, (double)fr->index);
                    } else {
                        FlatValue el;
                        if (flat_list_get(st.coll, fr->list_id, fr->index, &el) == 0) {
                            set_var_value(&st, fr->item_var, &el, NULL, 0, 0, NULL, 0);
                        }
                    }
                    ip = fr->loop_block_ip;
                    continue;
                }
                foreach_frame_end(&st, fr);
                st.loop_sp--;
                ip = fr->resume_ip;
                continue;
            }
            if (st.call_sp > 0) {
                CallFrame frame = st.calls[--st.call_sp];
                if (vm_complete_call_continuation(&st, &frame) != 0) {
                    if (vm_jump_panic_any(&st, bc, &ip, "native.continuation.complete", trace) != 0)
                        return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                         FLAT_TERM_PANIC, opts);
                    continue;
                }
                ip = frame.return_ip;
                continue;
            }
            return vm_finish(&st, (char *)guard_names, guard_vals, 0, FLAT_TERM_COMPLETE, opts);
        case OP_RETURN:
            if (st.call_sp > 0) {
                CallFrame frame = st.calls[--st.call_sp];
                if (vm_complete_call_continuation(&st, &frame) != 0) {
                    if (vm_jump_panic_any(&st, bc, &ip, "native.continuation.complete", trace) != 0)
                        return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                         FLAT_TERM_PANIC, opts);
                    continue;
                }
                ip = frame.return_ip;
                continue;
            }
            if (st.loop_sp > 0) {
                ForeachFrame *fr = &st.loops[st.loop_sp - 1];
                foreach_frame_end(&st, fr);
                st.loop_sp--;
                ip = fr->resume_ip;
                continue;
            }
            return vm_finish(&st, (char *)guard_names, guard_vals, 0, FLAT_TERM_COMPLETE, opts);
        case OP_ASSIGN: {
            uint32_t ip_before = ip;
            st.task_bridge.call_block_requested = 0;
            st.task_bridge.call_block_id = 0;
            st.task_bridge.call_block_token = 0;
            int ar = apply_assign(&st, bc, &ip, payload, payload_size, trace);
            if (ar == FLAT_VM_STATE_TASK_WAITING) {
                st.task_bridge.retry_requested = 0;
                st.task_bridge.yield_requested = 0;
                return FLAT_VM_STATE_TASK_WAITING;
            }
            if (ar == 2) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 2, FLAT_TERM_FAIL, opts);
            }
            if (ar != 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, vm_term_for_exit1(&st),
                                 opts);
            }
            if (st.task_bridge.call_block_requested) {
                uint32_t target = 0;
                if (!st.task_bridge.sync_oc_complete ||
                    vm_ip_for_block_id(bc, st.task_bridge.call_block_id, &target) != 0 ||
                    st.call_sp >= VM_MAX_CALL) {
                    if (vm_jump_panic_any(&st, bc, &ip, "sync.oc.block.invalid", trace) != 0)
                        return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                         FLAT_TERM_PANIC, opts);
                    continue;
                }
                st.calls[st.call_sp].return_ip = ip_before + 2u + payload_size;
                st.calls[st.call_sp].func_instr_ctx = 0u;
                st.calls[st.call_sp].continuation_kind =
                    FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE;
                st.calls[st.call_sp].continuation_token = st.task_bridge.call_block_token;
                st.call_sp++;
                st.task_bridge.call_block_requested = 0;
                st.task_bridge.call_block_id = 0;
                st.task_bridge.call_block_token = 0;
                ip = target;
                continue;
            }
            if (ip == ip_before) {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_LIST_PATH_DELETE: {
            const char *path = (const char *)payload;

            if (apply_list_path_delete(&st, bc, &ip, path, trace) != 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, vm_term_for_exit1(&st),
                                 opts);
            }
            ip += 2u + payload_size;
            continue;
        }
        case OP_FREE: {
            apply_free(&st, (const char *)payload);
            ip += 2u + payload_size;
            continue;
        }
        case OP_FREEZE: {
            apply_freeze(&st, (const char *)payload);
            ip += 2u + payload_size;
            continue;
        }
        case OP_PANIC_RESET: {
            vm_clear_caught_panic(&st);
            ip += 2u + payload_size;
            continue;
        }
        case OP_PANIC_REASON: {
            if (apply_panic_reason(&st, (const char *)payload) != 0) {
                if (vm_jump_panic_any(&st, bc, &ip, st.panic_reason, trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            ip += 2u + payload_size;
            continue;
        }
        case OP_PANIC_LOC: {
            if (apply_panic_loc(&st, (const char *)payload) != 0) {
                if (vm_jump_panic_any(&st, bc, &ip, st.panic_reason, trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            ip += 2u + payload_size;
            continue;
        }
        case OP_IO: {
            uint32_t ip_before = ip;
            if (apply_io_legacy(&st, bc, &ip, (const char *)payload, trace) != 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, vm_term_for_exit1(&st),
                                 opts);
            }
            if (ip == ip_before) {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_NATIVE: {
            uint32_t ip_before = ip;
            st.task_bridge.call_block_requested = 0;
            st.task_bridge.call_block_id = 0;
            st.task_bridge.call_block_token = 0;
            int nr = apply_native(&st, bc, &ip, payload, payload_size, trace);
            if (nr == 2) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 2, FLAT_TERM_FAIL, opts);
            }
            if (nr != 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, vm_term_for_exit1(&st),
                                 opts);
            }
            if (st.task_bridge.retry_requested) {
                /* A contended native lock has not completed. Keep IP on this
                 * instruction so it is retried after the scheduler wakes us. */
                st.task_bridge.retry_requested = 0;
                st.task_bridge.yield_requested = 0;
                return FLAT_VM_STATE_TASK_WAITING;
            }
            if (st.task_bridge.call_block_requested) {
                uint32_t target = 0;
                if (!st.task_bridge.sync_oc_complete ||
                    vm_ip_for_block_id(bc, st.task_bridge.call_block_id, &target) != 0 ||
                    st.call_sp >= VM_MAX_CALL) {
                    if (vm_jump_panic_any(&st, bc, &ip, "sync.oc.block.invalid", trace) != 0)
                        return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                         FLAT_TERM_PANIC, opts);
                    continue;
                }
                st.calls[st.call_sp].return_ip = ip_before + 2u + payload_size;
                st.calls[st.call_sp].func_instr_ctx = 0u;
                st.calls[st.call_sp].continuation_kind =
                    FLAT_TASK_NATIVE_CONTINUATION_SYNC_ONCE;
                st.calls[st.call_sp].continuation_token = st.task_bridge.call_block_token;
                st.call_sp++;
                st.task_bridge.call_block_requested = 0;
                st.task_bridge.call_block_id = 0;
                st.task_bridge.call_block_token = 0;
                ip = target;
                continue;
            }
            if (ip == ip_before) {
                ip += 2u + payload_size;
            }
            if (st.task_bridge.yield_requested) {
                st.task_bridge.yield_requested = 0;
                return FLAT_VM_STATE_TASK_WAITING;
            }
            continue;
        }
        case OP_GUARD: {
            uint32_t bt = 0;
            const char *expr;
            int gi;
            var_names_table(&st, guard_names);
            memcpy(&bt, payload, 4);
            expr = (const char *)(payload + 4);
            for (gi = 0; gi < st.var_count; gi++) {
                guard_vals[gi] = st.vars[gi].val;
            }
            {
                char guard_panic[64];
                int grc;
                int gvi;

                for (gvi = 0; gvi < st.var_count; gvi++) {
                    guard_has_ty[gvi] = st.vars[gvi].has_slot_type;
                    if (st.vars[gvi].has_slot_type) {
                        guard_slot_ty[gvi] = st.vars[gvi].slot_type;
                    } else {
                        flat_slot_type_clear(&guard_slot_ty[gvi]);
                    }
                }
                FlatNativeCtx guard_native_ctx;
                FlatIoStatus guard_native_ios = FLAT_IO_ERR;
                FlatValue *guard_native_vals = NULL;
                char (*guard_native_names)[64] = NULL;
                FlatSlotType *guard_native_slot_ty = NULL;
                uint8_t *guard_native_has_ty = NULL;
                uint8_t *guard_native_frozen = NULL;
                uint8_t *guard_native_const = NULL;
                size_t guard_scratch_n =
                    st.var_slots_max > 0 ? st.var_slots_max : 1u;

                guard_native_vals = calloc(guard_scratch_n, sizeof *guard_native_vals);
                guard_native_names = calloc(guard_scratch_n, 64);
                guard_native_slot_ty = calloc(guard_scratch_n, sizeof *guard_native_slot_ty);
                guard_native_has_ty = calloc(guard_scratch_n, sizeof *guard_native_has_ty);
                guard_native_frozen = calloc(guard_scratch_n, sizeof *guard_native_frozen);
                guard_native_const = calloc(guard_scratch_n, sizeof *guard_native_const);
                if ((!guard_native_vals || !guard_native_names || !guard_native_slot_ty ||
                     !guard_native_has_ty || !guard_native_frozen || !guard_native_const) &&
                    guard_scratch_n > 0) {
                    free(guard_native_vals);
                    free(guard_native_names);
                    free(guard_native_slot_ty);
                    free(guard_native_has_ty);
                    free(guard_native_frozen);
                    free(guard_native_const);
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_ERROR, opts);
                }
                vm_fill_native_expr_ctx(&st, bc, ip, &guard_native_ctx, guard_native_vals,
                                        guard_native_names, guard_native_slot_ty,
                                        guard_native_has_ty, guard_native_frozen,
                                        guard_native_const);
                guard_native_ctx.io_status = &guard_native_ios;
                grc = flat_value_eval_guard(expr, guard_vals, st.var_count, guard_names, st.pool,
                                            st.coll, guard_has_ty, guard_slot_ty, guard_panic,
                                            sizeof guard_panic, &guard_native_ctx);
                free(guard_native_vals);
                free(guard_native_names);
                free(guard_native_slot_ty);
                free(guard_native_has_ty);
                free(guard_native_frozen);
                free(guard_native_const);
                if (grc < 0) {
                    return vm_jump_panic_any(&st, bc, &ip,
                                           guard_panic[0] ? guard_panic : "type.compare.incompatible",
                                           trace);
                }
                if (!grc) {
                    if (bt == 0) {
                        vm_log_unmapped_guard_stderr(bc, ip, expr);
                        return vm_finish(&st, (char *)guard_names, guard_vals, 2, FLAT_TERM_FAIL,
                                         opts);
                    }
                    ip = bt;
                    continue;
                }
            }
            ip += 2u + payload_size;
            continue;
        }
        case OP_CALL: {
            uint32_t target = 0;
            memcpy(&target, payload, 4);
            if (st.call_sp >= VM_MAX_CALL) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_ERROR, opts);
            }
            st.via_jump = 0;
            st.calls[st.call_sp].return_ip = ip + 2u + payload_size;
            st.calls[st.call_sp].func_instr_ctx = 0u;
            st.calls[st.call_sp].continuation_kind = FLAT_TASK_NATIVE_CONTINUATION_NONE;
            st.calls[st.call_sp].continuation_token = 0;
            st.call_sp++;
            ip = target;
            continue;
        }
        case OP_CALL_BLOCK: {
            const char *expr;
            uint32_t block_id = 0;
            uint32_t target = 0;
            int er;

            if (payload_size < 2 || payload[0] == '\0') {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.arg", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            expr = (const char *)payload;
            er = vm_eval_block_id_expr(&st, expr, &block_id);
            if (er == -2) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.arg", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            if (er == -3) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.id", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            if (er != 0) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.arg", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            if (vm_ip_for_block_id(bc, block_id, &target) != 0) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.notfound", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            if (st.call_sp >= VM_MAX_CALL) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.block.limit", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            st.via_jump = 0;
            st.calls[st.call_sp].return_ip = ip + 2u + payload_size;
            st.calls[st.call_sp].func_instr_ctx = 0u;
            st.calls[st.call_sp].continuation_kind = FLAT_TASK_NATIVE_CONTINUATION_NONE;
            st.calls[st.call_sp].continuation_token = 0;
            st.call_sp++;
            ip = target;
            continue;
        }
        case OP_JUMP: {
            uint32_t target = 0;
            uint64_t jump_max = vm_effective_max_jumps(opts);
            if (payload_size < 4) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_ERROR, opts);
            }
            memcpy(&target, payload, 4);
            if (bc->jump_block_entry_max && st.jump_block_entry_count) {
                int tbi = vm_block_index(bc, target);
                if (tbi >= 0 && (size_t)tbi < bc->block_count) {
                    uint32_t lim = bc->jump_block_entry_max[tbi];
                    if (lim > 0) {
                        st.jump_block_entry_count[tbi]++;
                        if (st.jump_block_entry_count[tbi] > lim) {
                            if (vm_jump_panic_any(&st, bc, &ip, "jump.block.reached.max",
                                                  trace) != 0) {
                                return vm_finish(&st, (char *)guard_names, guard_vals, 1,
                                                 FLAT_TERM_PANIC, opts);
                            }
                            continue;
                        }
                    }
                }
            }
            st.jump_count++;
            if (st.jump_count > jump_max) {
                if (vm_jump_panic_any(&st, bc, &ip, "vm.jump_limit", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC,
                                     opts);
                }
                continue;
            }
            st.loop_sp = 0;
            st.via_jump = 1;
            ip = target;
            continue;
        }
        case OP_FOREACH: {
            uint32_t target = 0;
            int sr;
            memcpy(&target, payload, 4);
            sr = setup_foreach(&st, bc, &ip, (const char *)(payload + 4), ip + 2u + payload_size,
                               target, trace);
            if (sr == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
            }
            if (sr == 2) {
                continue;
            }
            if (st.loop_sp > 0 && st.loops[st.loop_sp - 1].item_count > 0) {
                ip = st.loops[st.loop_sp - 1].loop_block_ip;
            } else {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_FOR: {
            uint32_t target = 0;
            int sr;
            memcpy(&target, payload, 4);
            sr = setup_for(&st, bc, &ip, (const char *)(payload + 4), ip + 2u + payload_size,
                           target, trace);
            if (sr == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
            }
            if (sr == 2) {
                continue;
            }
            if (st.loop_sp > 0 && st.loops[st.loop_sp - 1].item_count > 0) {
                ip = st.loops[st.loop_sp - 1].loop_block_ip;
            } else {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_WHILE: {
            uint32_t target = 0;
            int sr;

            memcpy(&target, payload, 4);
            (void)target;
            sr = setup_cond_loop(&st, bc, &ip, ip + 2u + payload_size, payload, payload_size, trace,
                                 LOOP_KIND_WHILE);
            if (sr == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
            }
            if (sr == 2) {
                continue;
            }
            if (st.loop_sp > 0 && (st.loops[st.loop_sp - 1].loop_kind == LOOP_KIND_WHILE ||
                                   st.loops[st.loop_sp - 1].loop_kind == LOOP_KIND_DOWHILE ||
                                   st.loops[st.loop_sp - 1].loop_kind == LOOP_KIND_PLAIN)) {
                ip = st.loops[st.loop_sp - 1].loop_block_ip;
            } else {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_DOWHILE: {
            int sr;

            sr = setup_cond_loop(&st, bc, &ip, ip + 2u + payload_size, payload, payload_size, trace,
                                 LOOP_KIND_DOWHILE);
            if (sr == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
            }
            if (sr == 2) {
                continue;
            }
            if (st.loop_sp > 0) {
                ip = st.loops[st.loop_sp - 1].loop_block_ip;
            } else {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_LOOP: {
            int sr;

            sr = setup_plain_loop(&st, bc, &ip, ip + 2u + payload_size, payload, payload_size,
                                  trace);
            if (sr == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
            }
            if (sr == 2) {
                continue;
            }
            if (st.loop_sp > 0) {
                ip = st.loops[st.loop_sp - 1].loop_block_ip;
            } else {
                ip += 2u + payload_size;
            }
            continue;
        }
        case OP_PANIC: {
            uint32_t target = 0;
            if (payload_size >= 4) {
                memcpy(&target, payload, 4);
            }
            if (target == 0) {
                return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_ERROR, opts);
            }
            ip = target;
            continue;
        }
        case OP_CALL_FUNCTION: {
            if (vm_apply_call_function(&st, bc, payload, payload_size, &ip, trace) != 0) {
                if (vm_jump_panic_any(&st, bc, &ip, "call.function.vm", trace) != 0) {
                    return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_PANIC, opts);
                }
                continue;
            }
            continue;
        }
        default:
            snprintf(st.panic_reason, sizeof st.panic_reason, "unsupported opcode 0x%02x", opcode);
            {
                char line[96];
                snprintf(line, sizeof line, "flvm: %s at ip %u\n", st.panic_reason, ip);
                vm_write_stderr(line);
            }
            return vm_finish(&st, (char *)guard_names, guard_vals, 1, FLAT_TERM_ERROR, opts);
        }
    }
}

#undef guard_slot_ty
#undef guard_has_ty
#undef guard_vals
#undef guard_names
#undef entry_index
#undef ip
#undef st

void *flat_vm_state_create_at_label(const FlatBytecode *bc, const FlatVmOptions *opts,
                                    const char *entry_label) {
    VmState *st;
    if (!bc || !bc->data || bc->block_count == 0) return NULL;
    st = (VmState *)calloc(1, sizeof *st);
    if (!st) return NULL;
#if FLAT_WITH_DBSL
    flat_dbsl_runtime_init(&st->dbsl);
#endif
#if FLAT_WITH_DBLM
    flat_dblm_runtime_init(&st->dblm);
#endif
    if (vm_state_initialize(st, bc, opts, entry_label) != 0) {
        free(st);
        return NULL;
    }
#if FLAT_WITH_DBMAR
    /* vm_state_initialize() clears VmState; initialize DBMAR only afterwards. */
    flat_dbmar_runtime_init(&st->dbmar);
    flat_dbmar_backend_native_init(&st->dbmar_backend, &st->dbmar);
#elif FLAT_WITH_DBMAR_WASM
    {
        char bridge_url[2048] = {0}, token[2048] = {0};
        int found_url = 0, found_token = 0;
        (void)flat_env_context_lookup(&st->env, "DBMAR_BRIDGE_URL", bridge_url, sizeof bridge_url, &found_url);
        (void)flat_env_context_lookup(&st->env, "DBMAR_ADMIN_TOKEN", token, sizeof token, &found_token);
        if (flat_dbmar_backend_wasm_init(&st->dbmar_backend,
                found_url ? bridge_url : NULL, found_token ? token : NULL,
                NULL, 0) != 0) {
            free(st);
            return NULL;
        }
    }
#endif
    return st;
}

void *flat_vm_state_create(const FlatBytecode *bc, const FlatVmOptions *opts) {
    return flat_vm_state_create_at_label(bc, opts, NULL);
}

int flat_vm_state_set_task_bridge(void *state, const FlatTaskNativeBridge *bridge) {
    VmState *st = (VmState *)state;
    if (!st || !bridge) return -1;
    st->task_bridge = *bridge;
    return 0;
}

int flat_vm_state_set_initial_args(void *state, const FlatValue *args, size_t arg_count,
                                   FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                                   FlatFileTable *source_files) {
    VmState *st = (VmState *)state;
    const FlatFbBlockParams *params;
    uint32_t ctx_id;
    size_t i;
    char panic[64] = "task.spawn.args";
    if (!st || !st->bc || st->entry_index >= st->bc->block_count ||
        (arg_count > 0 && (!args || !source_coll || !source_pool))) return -1;
    params = st->bc->block_params ? &st->bc->block_params[st->entry_index] : NULL;
    if ((params ? params->param_count : 0u) != arg_count) return -1;
    if (arg_count == 0) return 0;
    ctx_id = flat_vcx_current_id(st->vcx);
    if (ctx_id == 0) return -1;
    for (i = 0; i < arg_count; i++) {
        FlatValue copied;
        memset(&copied, 0, sizeof copied);
        if (!params->params[i][0] ||
            flat_value_deep_copy_between(&args[i], &copied, source_coll, source_pool,
                                         source_files, st->coll, st->pool, &st->files) != 0) {
            return -1;
        }
        if (flat_vcx_set_named_var(st->vcx, ctx_id, params->params[i], &copied, st->coll,
                                   st->pool, &st->files, &st->live, panic, sizeof panic) != 0) {
            flat_value_release(st->coll, st->pool, &copied);
            return -1;
        }
        /* The VCX bind retained the newly allocated value; it now owns the reference. */
    }
    return 0;
}

int flat_vm_state_step(void *state, const FlatVmOptions *opts, uint64_t instruction_budget) {
    if (!state) return 1;
    return vm_state_execute((VmState *)state, opts, instruction_budget);
}

int flat_vm_state_execute(void *state, const FlatVmOptions *opts) {
    return flat_vm_state_step(state, opts, 0);
}

void flat_vm_state_destroy(void *state) {
    VmState *st = (VmState *)state;
    if (!st) return;
    if (st->resources_active) vm_teardown(st, 0);
    free(st);
}

int flat_vm_run_opts(const FlatBytecode *bc, const FlatVmOptions *opts) {
    VmState *st;
    int rc;
    st = (VmState *)flat_vm_state_create(bc, opts);
    if (!st) {
        if (opts && opts->out_termination) *opts->out_termination = (int)FLAT_TERM_ERROR;
        if (opts && opts->out_panic_msg && opts->out_panic_msg_sz) {
            snprintf(opts->out_panic_msg, opts->out_panic_msg_sz, "VM initialization failed");
        }
        return 1;
    }
    rc = flat_vm_state_execute(st, opts);
    flat_vm_state_destroy(st);
    return rc;
}

