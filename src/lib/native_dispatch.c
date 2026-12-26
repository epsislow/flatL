#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_plugin.h"
#include <string.h>
#if FLAT_WITH_DBLM
#include "flat_dblm_runtime.h"
#endif

static int flat_native_invoke_inner(uint16_t id, FlatNativeCtx *ctx) {
    if (!ctx || id >= FLAT_NATIVE_COUNT) {
        return -1;
    }
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
    if (id == FLAT_NATIVE_PROC_CREATE) return flat_native_proc_create(ctx);
    if (id == FLAT_NATIVE_PROC_CLONE) return flat_native_proc_clone(ctx);
    if (id == FLAT_NATIVE_PROC_SET_EXECUTABLE) return flat_native_proc_set_executable(ctx);
    if (id == FLAT_NATIVE_PROC_SET_ARGS) return flat_native_proc_set_args(ctx);
    if (id == FLAT_NATIVE_PROC_SET_CWD) return flat_native_proc_set_cwd(ctx);
    if (id == FLAT_NATIVE_PROC_SET_ENV) return flat_native_proc_set_env(ctx);
    if (id == FLAT_NATIVE_PROC_UNSET_ENV) return flat_native_proc_unset_env(ctx);
    if (id == FLAT_NATIVE_PROC_SET_STDIN) return flat_native_proc_set_stdin(ctx);
    if (id == FLAT_NATIVE_PROC_SET_STDOUT) return flat_native_proc_set_stdout(ctx);
    if (id == FLAT_NATIVE_PROC_SET_STDERR) return flat_native_proc_set_stderr(ctx);
    if (id == FLAT_NATIVE_PROC_RUN) return flat_native_proc_run(ctx);
    if (id == FLAT_NATIVE_PROC_PID) return flat_native_proc_pid(ctx);
    if (id == FLAT_NATIVE_PROC_WAIT) return flat_native_proc_wait(ctx);
    if (id == FLAT_NATIVE_PROC_TRY_WAIT) return flat_native_proc_try_wait(ctx);
    if (id == FLAT_NATIVE_PROC_EXIT_CODE) return flat_native_proc_exit_code(ctx);
    if (id == FLAT_NATIVE_PROC_IS_RUNNING) return flat_native_proc_is_running(ctx);
    if (id == FLAT_NATIVE_PROC_HAS_RUN) return flat_native_proc_has_run(ctx);
    if (id == FLAT_NATIVE_PROC_PIPE_TO) return flat_native_proc_pipe_to(ctx);
    if (id == FLAT_NATIVE_PROC_ADD_PIPE_TO) return flat_native_proc_add_pipe_to(ctx);
    if (id == FLAT_NATIVE_PROC_RUN_PIPE) return flat_native_proc_run_pipe(ctx);
    if (id == FLAT_NATIVE_PROC_WAIT_PIPE) return flat_native_proc_wait_pipe(ctx);
    if (id == FLAT_NATIVE_PROC_PIPE_EXIT_CODE) return flat_native_proc_pipe_exit_code(ctx);
    if (id == FLAT_NATIVE_PROC_CLOSE_PIPE) return flat_native_proc_close_pipe(ctx);
    if (id == FLAT_NATIVE_PROC_READ) return flat_native_proc_read(ctx);
    if (id == FLAT_NATIVE_PROC_WRITE) return flat_native_proc_write(ctx);
    if (id == FLAT_NATIVE_PROC_CLOSE_STREAM) return flat_native_proc_close_stream(ctx);
    if (id == FLAT_NATIVE_PROC_TERMINATE) return flat_native_proc_terminate(ctx);
    if (id == FLAT_NATIVE_PROC_KILL) return flat_native_proc_kill(ctx);
    if (id == FLAT_NATIVE_PROC_SIGNAL) return flat_native_proc_signal(ctx);
    if (id == FLAT_NATIVE_PROC_CLOSE) return flat_native_proc_close(ctx);
    if (id == FLAT_NATIVE_PROC_FORCE_CLOSE) return flat_native_proc_force_close(ctx);
    if (id == FLAT_NATIVE_PROC_FORCE_CLOSE_PIPE) return flat_native_proc_force_close_pipe(ctx);
#endif
    if (id == FLAT_NATIVE_TASK_SPAWN) return flat_native_task_spawn(ctx);
    if (id == FLAT_NATIVE_TASK_SPAWN_UI) return flat_native_task_spawn_ui(ctx);
    if (id == FLAT_NATIVE_TASK_WAIT) return flat_native_task_wait(ctx);
    if (id == FLAT_NATIVE_TASK_SLEEP) return flat_native_task_sleep(ctx);
    if (id == FLAT_NATIVE_TASK_STATE) return flat_native_task_state(ctx);
    if (id == FLAT_NATIVE_TASK_RESULT) return flat_native_task_result(ctx);
    if (id == FLAT_NATIVE_TASK_SPAWN_FOR) return flat_native_task_spawn_for(ctx);
    if (id == FLAT_NATIVE_TASK_SPAWN_FOR_MODE) return flat_native_task_spawn_for_mode(ctx);
    if (id == FLAT_NATIVE_TASK_SPAWN_FOR_LIMIT) return flat_native_task_spawn_for_limit(ctx);
    if (id == FLAT_NATIVE_TASK_STOP_FOR) return flat_native_task_stop_for(ctx);
    if (id == FLAT_NATIVE_TASK_CANCEL_FOR) return flat_native_task_cancel_for(ctx);
    if (id == FLAT_NATIVE_TASK_WAIT_FOR_STARTED) return flat_native_task_wait_for_started(ctx);
    if (id == FLAT_NATIVE_TASK_WAIT_FOR_COMPLETED) return flat_native_task_wait_for_completed(ctx);
    if (id == FLAT_NATIVE_TASK_WAIT_FOR_ALL) return flat_native_task_wait_for_all(ctx);
    if (id == FLAT_NATIVE_TASK_WAIT_FOR_IDLE) return flat_native_task_wait_for_idle(ctx);
#if FLAT_WITH_DBSL
    if (id == FLAT_NATIVE_DBSL_OPEN) return flat_native_dbsl_open(ctx);
    if (id == FLAT_NATIVE_DBSL_CLOSE) return flat_native_dbsl_close(ctx);
    if (id == FLAT_NATIVE_DBSL_EXEC) return flat_native_dbsl_exec(ctx);
    if (id == FLAT_NATIVE_DBSL_PREPARE) return flat_native_dbsl_prepare(ctx);
    if (id == FLAT_NATIVE_DBSL_BIND) return flat_native_dbsl_bind(ctx);
    if (id == FLAT_NATIVE_DBSL_STEP) return flat_native_dbsl_step(ctx);
    if (id == FLAT_NATIVE_DBSL_COLUMN) return flat_native_dbsl_column(ctx);
    if (id == FLAT_NATIVE_DBSL_FINALIZE) return flat_native_dbsl_finalize(ctx);
    if (id == FLAT_NATIVE_DBSL_COLUMN_COUNT) return flat_native_dbsl_column_count(ctx);
    if (id == FLAT_NATIVE_DBSL_COLUMN_NAME) return flat_native_dbsl_column_name(ctx);
    if (id == FLAT_NATIVE_DBSL_COLUMN_NAMES) return flat_native_dbsl_column_names(ctx);
    if (id == FLAT_NATIVE_DBSL_ROW) return flat_native_dbsl_row(ctx);
    if (id == FLAT_NATIVE_DBSL_ROW_OBJ) return flat_native_dbsl_row_obj(ctx);
    if (id == FLAT_NATIVE_DBSL_AFFECTED_ROWS) return flat_native_dbsl_affected_rows(ctx);
    if (id == FLAT_NATIVE_DBSL_LAST_INSERT_ID) return flat_native_dbsl_last_insert_id(ctx);
    if (id == FLAT_NATIVE_DBSL_BINDS) return flat_native_dbsl_binds(ctx);
#endif
#if FLAT_WITH_DBMAR || FLAT_WITH_DBMAR_WASM
    if (id == FLAT_NATIVE_DBMAR_OPEN) return flat_native_dbmar_open(ctx);
    if (id == FLAT_NATIVE_DBMAR_CLOSE) return flat_native_dbmar_close(ctx);
    if (id == FLAT_NATIVE_DBMAR_EXEC) return flat_native_dbmar_exec(ctx);
    if (id == FLAT_NATIVE_DBMAR_PREPARE) return flat_native_dbmar_prepare(ctx);
    if (id == FLAT_NATIVE_DBMAR_BIND) return flat_native_dbmar_bind(ctx);
    if (id == FLAT_NATIVE_DBMAR_STEP) return flat_native_dbmar_step(ctx);
    if (id == FLAT_NATIVE_DBMAR_COLUMN) return flat_native_dbmar_column(ctx);
    if (id == FLAT_NATIVE_DBMAR_FINALIZE) return flat_native_dbmar_finalize(ctx);
    if (id == FLAT_NATIVE_DBMAR_COLUMN_COUNT) return flat_native_dbmar_column_count(ctx);
    if (id == FLAT_NATIVE_DBMAR_COLUMN_NAME) return flat_native_dbmar_column_name(ctx);
    if (id == FLAT_NATIVE_DBMAR_COLUMN_NAMES) return flat_native_dbmar_column_names(ctx);
    if (id == FLAT_NATIVE_DBMAR_ROW) return flat_native_dbmar_row(ctx);
    if (id == FLAT_NATIVE_DBMAR_ROW_OBJ) return flat_native_dbmar_row_obj(ctx);
    if (id == FLAT_NATIVE_DBMAR_AFFECTED_ROWS) return flat_native_dbmar_affected_rows(ctx);
    if (id == FLAT_NATIVE_DBMAR_LAST_INSERT_ID) return flat_native_dbmar_last_insert_id(ctx);
    if (id == FLAT_NATIVE_DBMAR_BINDS) return flat_native_dbmar_binds(ctx);
#endif
#if FLAT_WITH_FFI
    if (id == FLAT_NATIVE_FFI_OPEN) return flat_native_ffi_open(ctx);
    if (id == FLAT_NATIVE_FFI_SYMBOL) return flat_native_ffi_symbol(ctx);
    if (id == FLAT_NATIVE_FFI_SIGNATURE) return flat_native_ffi_signature(ctx);
    if (id == FLAT_NATIVE_FFI_START) return flat_native_ffi_start(ctx);
    if (id == FLAT_NATIVE_FFI_WAIT) return flat_native_ffi_wait(ctx);
    if (id == FLAT_NATIVE_FFI_CLOSE) return flat_native_ffi_close(ctx);
    if (id == FLAT_NATIVE_FFI_CLOSE_SYMBOL) return flat_native_ffi_close_symbol(ctx);
    if (id == FLAT_NATIVE_FFI_CLOSE_LIBRARY) return flat_native_ffi_close_library(ctx);
    if (id == FLAT_NATIVE_FFI_CLOSE_SIGNATURE) return flat_native_ffi_close_signature(ctx);
    if (id == FLAT_NATIVE_FFI_EXPORTS) return flat_native_ffi_exports(ctx);
    if (id == FLAT_NATIVE_FFI_SYMBOL_INFO) return flat_native_ffi_symbol_info(ctx);
    if (id == FLAT_NATIVE_FFI_FIND) return flat_native_ffi_find(ctx);
    if (id == FLAT_NATIVE_FFI_HAS_SYMBOL) return flat_native_ffi_has_symbol(ctx);
    if (id == FLAT_NATIVE_FFI_CALLBACK_WITH_TASK) return flat_native_ffi_callback_with_task(ctx);
    if (id == FLAT_NATIVE_FFI_CALLBACK_CODE) return flat_native_ffi_callback_code(ctx);
    if (id == FLAT_NATIVE_FFI_CLOSE_CALLBACK) return flat_native_ffi_close_callback(ctx);
    if (id == FLAT_NATIVE_FFI_RETIRE_CALLBACK) return flat_native_ffi_retire_callback(ctx);
#else
    if (id >= FLAT_NATIVE_FFI_OPEN && id <= FLAT_NATIVE_FFI_RETIRE_CALLBACK) {
        if (ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
        snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "ffi.disabled");
        return -1;
    }
#endif
#if FLAT_WITH_DBLM
    if (id == FLAT_NATIVE_DBLM_OPEN) return flat_native_dblm_open(ctx);
    if (id == FLAT_NATIVE_DBLM_CLOSE) return flat_native_dblm_close(ctx);
    if (id == FLAT_NATIVE_DBLM_GET) return flat_native_dblm_get(ctx);
    if (id == FLAT_NATIVE_DBLM_GET_PATH) return flat_native_dblm_get_path(ctx);
    if (id == FLAT_NATIVE_DBLM_SET_PATH) return flat_native_dblm_set_path(ctx);
    if (id == FLAT_NATIVE_DBLM_DEL_PATH) return flat_native_dblm_del_path(ctx);
    if (id == FLAT_NATIVE_DBLM_SET) return flat_native_dblm_set(ctx);
    if (id == FLAT_NATIVE_DBLM_SET_VAL) return flat_native_dblm_set_val(ctx);
    if (id == FLAT_NATIVE_DBLM_GET_VAL) return flat_native_dblm_get_val(ctx);
    if (id == FLAT_NATIVE_DBLM_SET_PATH_VAL) return flat_native_dblm_set_path_val(ctx);
    if (id == FLAT_NATIVE_DBLM_GET_PATH_VAL) return flat_native_dblm_get_path_val(ctx);
    if (id == FLAT_NATIVE_DBLM_DEL) return flat_native_dblm_del(ctx);
    if (id == FLAT_NATIVE_DBLM_HAS) return flat_native_dblm_has(ctx);
    if (id == FLAT_NATIVE_DBLM_SYNC) return flat_native_dblm_sync(ctx);
    if (id == FLAT_NATIVE_DBLM_COUNT) return flat_native_dblm_count(ctx);
    if (id == FLAT_NATIVE_DBLM_BEGIN) return flat_native_dblm_begin(ctx);
    if (id == FLAT_NATIVE_DBLM_COMMIT) return flat_native_dblm_commit(ctx);
    if (id == FLAT_NATIVE_DBLM_ABORT) return flat_native_dblm_abort(ctx);
    if (id == FLAT_NATIVE_DBLM_CURSOR) return flat_native_dblm_cursor(ctx);
    if (id == FLAT_NATIVE_DBLM_CURSOR_CLOSE) return flat_native_dblm_cursor_close(ctx);
    if (id == FLAT_NATIVE_DBLM_FIRST) return flat_native_dblm_first(ctx);
    if (id == FLAT_NATIVE_DBLM_LAST) return flat_native_dblm_last(ctx);
    if (id == FLAT_NATIVE_DBLM_NEXT) return flat_native_dblm_next(ctx);
    if (id == FLAT_NATIVE_DBLM_PREV) return flat_native_dblm_prev(ctx);
    if (id == FLAT_NATIVE_DBLM_SEEK) return flat_native_dblm_seek(ctx);
    if (id == FLAT_NATIVE_DBLM_CURSOR_KEY) return flat_native_dblm_cursor_key(ctx);
    if (id == FLAT_NATIVE_DBLM_CURSOR_VALUE) return flat_native_dblm_cursor_value(ctx);
    if (id == FLAT_NATIVE_DBLM_FIND) return flat_native_dblm_find(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_DEFINE) return flat_native_dblm_index_define(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_DROP) return flat_native_dblm_index_drop(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_LIST) return flat_native_dblm_index_list(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_BUILD) return flat_native_dblm_index_build(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD) return flat_native_dblm_index_rebuild(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD_START) return flat_native_dblm_index_rebuild_start(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD_STEP) return flat_native_dblm_index_rebuild_step(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD_STATUS) return flat_native_dblm_index_rebuild_status(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD_STOP) return flat_native_dblm_index_rebuild_stop(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_REBUILD_DROP) return flat_native_dblm_index_rebuild_drop(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_LOOKUP) return flat_native_dblm_index_lookup(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_LOOKUP_PREFIX) return flat_native_dblm_index_lookup_prefix(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_LOOKUP_RANGE) return flat_native_dblm_index_lookup_range(ctx);
    if (id == FLAT_NATIVE_DBLM_INDEX_CHECK) return flat_native_dblm_index_check(ctx);
    if (id == FLAT_NATIVE_DBLM_EXPLAIN) return flat_native_dblm_explain(ctx);
    if (id == FLAT_NATIVE_DBLM_EXPLAIN_ANALYZE) return flat_native_dblm_explain_analyze(ctx);
    if (id == FLAT_NATIVE_DBLM_DEL_WHERE) return flat_native_dblm_del_where(ctx);
    if (id == FLAT_NATIVE_DBLM_DEL_PREFIX_KEYS) return flat_native_dblm_del_prefix_keys(ctx);
    if (id == FLAT_NATIVE_DBLM_CLEAR) return flat_native_dblm_clear(ctx);
    if (id == FLAT_NATIVE_DBLM_RESET) return flat_native_dblm_reset(ctx);
    if (id == FLAT_NATIVE_DBLM_KEYTAG_REBUILD_START) return flat_native_dblm_keytag_rebuild_start(ctx);
    if (id == FLAT_NATIVE_DBLM_KEYTAG_REBUILD_STEP) return flat_native_dblm_keytag_rebuild_step(ctx);
    if (id == FLAT_NATIVE_DBLM_KEYTAG_REBUILD_STATUS) return flat_native_dblm_keytag_rebuild_status(ctx);
    if (id == FLAT_NATIVE_DBLM_NUMERIC_INDEX_BUILD) return flat_native_dblm_numeric_index_build(ctx);
    if (id == FLAT_NATIVE_DBLM_NUMERIC_INDEX_BUILD_STEP) return flat_native_dblm_numeric_index_build_step(ctx);
    if (id == FLAT_NATIVE_DBLM_NUMERIC_INDEX_BUILD_STATUS) return flat_native_dblm_numeric_index_build_status(ctx);
    if (id == FLAT_NATIVE_DBLM_STORAGE_STATS) return flat_native_dblm_storage_stats(ctx);
    if (id == FLAT_NATIVE_DBLM_MAP_GROW) return flat_native_dblm_map_grow(ctx);
    if (id == FLAT_NATIVE_DBLM_RESIZE_STATE) return flat_native_dblm_resize_state(ctx);
    if (id == FLAT_NATIVE_DBLM_WAIT_RESIZE) return flat_native_dblm_wait_resize(ctx);
    if (id == FLAT_NATIVE_DBLM_KEYTAG_STATS) return flat_native_dblm_keytag_stats(ctx);
    if (id == FLAT_NATIVE_DBLM_KEYTAG_PRUNE) return flat_native_dblm_keytag_prune(ctx);

#endif
    if (id == FLAT_NATIVE_TASK_CANCEL) return flat_native_task_cancel(ctx);
    if (id == FLAT_NATIVE_TASK_SHUTDOWN) return flat_native_task_shutdown(ctx);
    if (id == FLAT_NATIVE_TASK_CREATE_TOPIC) return flat_native_task_create_topic(ctx);
    if (id == FLAT_NATIVE_TASK_CREATE_EVENT) return flat_native_task_create_event(ctx);
    if (id == FLAT_NATIVE_TASK_EMIT) return flat_native_task_emit(ctx);
    if (id == FLAT_NATIVE_TASK_CLOSE_EVENT) return flat_native_task_close_event(ctx);
    if (id == FLAT_NATIVE_TASK_CLOSE_TOPIC) return flat_native_task_close_topic(ctx);
    if (id == FLAT_NATIVE_CHANNEL_CREATE) return flat_native_channel_create(ctx);
    if (id == FLAT_NATIVE_CHANNEL_SET) return flat_native_channel_set(ctx);
    if (id == FLAT_NATIVE_CHANNEL_VAR) return flat_native_channel_var(ctx);
    if (id == FLAT_NATIVE_CHANNEL_LOCK) return flat_native_channel_lock(ctx);
    if (id == FLAT_NATIVE_CHANNEL_UNLOCK) return flat_native_channel_unlock(ctx);
    if (id == FLAT_NATIVE_CHANNEL_REVERT) return flat_native_channel_revert(ctx);
    if (id == FLAT_NATIVE_CHANNEL_DESTROY) return flat_native_channel_destroy(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_CREATE) return flat_native_sync_mx_create(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_LOCK) return flat_native_sync_mx_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_UNLOCK) return flat_native_sync_mx_unlock(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_CLOSE) return flat_native_sync_mx_close(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_STATE) return flat_native_sync_mx_state(ctx);
    if (id == FLAT_NATIVE_SYNC_MX_RECOVER) return flat_native_sync_mx_recover(ctx);
    if (id == FLAT_NATIVE_SYNC_NL_LOCK) return flat_native_sync_nl_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_NL_TRY_LOCK) return flat_native_sync_nl_try_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_NL_UNLOCK) return flat_native_sync_nl_unlock(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_CREATE) return flat_native_sync_rl_create(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_LOCK) return flat_native_sync_rl_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_TRY_LOCK) return flat_native_sync_rl_try_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_UNLOCK) return flat_native_sync_rl_unlock(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_CLOSE) return flat_native_sync_rl_close(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_IS_LOCKED) return flat_native_sync_rl_is_locked(ctx);
    if (id == FLAT_NATIVE_SYNC_RL_HAS_LOCK) return flat_native_sync_rl_has_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_CREATE) return flat_native_sync_rw_create(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_READ_LOCK) return flat_native_sync_rw_read_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_TRY_READ_LOCK) return flat_native_sync_rw_try_read_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_READ_UNLOCK) return flat_native_sync_rw_read_unlock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_WRITE_LOCK) return flat_native_sync_rw_write_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_TRY_WRITE_LOCK) return flat_native_sync_rw_try_write_lock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_WRITE_UNLOCK) return flat_native_sync_rw_write_unlock(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_STATE) return flat_native_sync_rw_state(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_RECOVER) return flat_native_sync_rw_recover(ctx);
    if (id == FLAT_NATIVE_SYNC_RW_CLOSE) return flat_native_sync_rw_close(ctx);
    if (id == FLAT_NATIVE_SYNC_WG_CREATE) return flat_native_sync_wg_create(ctx);
    if (id == FLAT_NATIVE_SYNC_WG_ADD) return flat_native_sync_wg_add(ctx);
    if (id == FLAT_NATIVE_SYNC_WG_CLOSE) return flat_native_sync_wg_close(ctx);
    if (id == FLAT_NATIVE_SYNC_WG_WAIT) return flat_native_sync_wg_wait(ctx);
    if (id == FLAT_NATIVE_SYNC_BR_CREATE) return flat_native_sync_br_create(ctx);
    if (id == FLAT_NATIVE_SYNC_BR_WAIT) return flat_native_sync_br_wait(ctx);
    if (id == FLAT_NATIVE_SYNC_BR_GEN) return flat_native_sync_br_gen(ctx);
    if (id == FLAT_NATIVE_SYNC_BR_STATE) return flat_native_sync_br_state(ctx);
    if (id == FLAT_NATIVE_SYNC_BR_CLOSE) return flat_native_sync_br_close(ctx);
    if (id == FLAT_NATIVE_SYNC_OC_CREATE) return flat_native_sync_oc_create(ctx);
    if (id == FLAT_NATIVE_SYNC_OC_RUN) return flat_native_sync_oc_run(ctx);
    if (id == FLAT_NATIVE_SYNC_OC_CLOSE) return flat_native_sync_oc_close(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_CREATE) return flat_native_sync_at_create(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_LOAD) return flat_native_sync_at_load(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_STORE) return flat_native_sync_at_store(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_ADD) return flat_native_sync_at_add(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_SWAP) return flat_native_sync_at_swap(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_SWAP_IF) return flat_native_sync_at_swap_if(ctx);
    if (id == FLAT_NATIVE_SYNC_AT_CLOSE) return flat_native_sync_at_close(ctx);
    if (id == FLAT_NATIVE_MQ_CREATE) return flat_native_mq_create(ctx);
    if (id == FLAT_NATIVE_MQ_TRY_SEND) return flat_native_mq_try_send(ctx);
    if (id == FLAT_NATIVE_MQ_COUNT) return flat_native_mq_count(ctx);
    if (id == FLAT_NATIVE_MQ_DROP) return flat_native_mq_drop(ctx);
    if (id == FLAT_NATIVE_MQ_SEND_LOCK) return flat_native_mq_send_lock(ctx);
    if (id == FLAT_NATIVE_MQ_SEND_UNLOCK) return flat_native_mq_send_unlock(ctx);
    if (id == FLAT_NATIVE_MQ_CLOSE) return flat_native_mq_close(ctx);
    if (id == FLAT_NATIVE_MQ_TRY_RECEIVE) return flat_native_mq_try_receive(ctx);
    if (id == FLAT_NATIVE_MQ_ACK) return flat_native_mq_ack(ctx);
    if (id == FLAT_NATIVE_MQ_NACK) return flat_native_mq_nack(ctx);
    if (id == FLAT_NATIVE_MQ_GET_NRS) return flat_native_mq_get_nrs(ctx);
    if (id == FLAT_NATIVE_MQ_GET_BY_ID) return flat_native_mq_get_by_id(ctx);
    if (id == FLAT_NATIVE_MQ_REQUEUE) return flat_native_mq_requeue(ctx);
    if (id == FLAT_NATIVE_MQ_DISCARD) return flat_native_mq_discard(ctx);
    if (id == FLAT_NATIVE_MQ_SET_RETRY_POLICY) return flat_native_mq_set_retry_policy(ctx);
    if (id == FLAT_NATIVE_MQ_SET_DEAD_LETTER_QUEUE) return flat_native_mq_set_dead_letter_queue(ctx);
    if (id == FLAT_NATIVE_MQ_DEAD_LETTER) return flat_native_mq_dead_letter(ctx);
    if (id == FLAT_NATIVE_MQ_GET_DLQS) return flat_native_mq_get_dlqs(ctx);
    if (id == FLAT_NATIVE_MQ_GET_DLQ_BY_ID) return flat_native_mq_get_dlq_by_id(ctx);
    if (id == FLAT_NATIVE_MQ_REQUEUE_FROM_DLQ) return flat_native_mq_requeue_from_dlq(ctx);
    if (id == FLAT_NATIVE_MQ_DISCARD_DLQ) return flat_native_mq_discard_dlq(ctx);
    if (id == FLAT_NATIVE_MQ_STATS) return flat_native_mq_stats(ctx);
    if (id == FLAT_NATIVE_MQ_CONSUMER_STATS) return flat_native_mq_consumer_stats(ctx);
    if (id == FLAT_NATIVE_MQ_RETRY_STATS) return flat_native_mq_retry_stats(ctx);
    if (id == FLAT_NATIVE_MQ_DLQ_STATS) return flat_native_mq_dlq_stats(ctx);
    if (id == FLAT_NATIVE_MQ_SEND) return flat_native_mq_send(ctx);
    if (id == FLAT_NATIVE_MQ_RECEIVE) return flat_native_mq_receive(ctx);
    if (id == FLAT_NATIVE_MQ_RECEIVE_UNTIL) return flat_native_mq_receive_until(ctx);
    if (id == FLAT_NATIVE_UIWEB_CREATE) return flat_native_uiweb_create(ctx);
    if (id == FLAT_NATIVE_UIWEB_START) return flat_native_uiweb_start(ctx);
    if (id == FLAT_NATIVE_UIWEB_HTML) return flat_native_uiweb_html(ctx);
    if (id == FLAT_NATIVE_UIWEB_EVALJS) return flat_native_uiweb_evaljs(ctx);
    if (id == FLAT_NATIVE_UIWEB_CLOSE) return flat_native_uiweb_close(ctx);
    if (id == FLAT_NATIVE_UIWEB_STOP) return flat_native_uiweb_stop(ctx);
    if (id == FLAT_NATIVE_UIWEB_WAIT) return flat_native_uiweb_wait(ctx);
    if (id == FLAT_NATIVE_UIWEB_STATE) return flat_native_uiweb_state(ctx);
    if (id == FLAT_NATIVE_UIWEB_TITLE) return flat_native_uiweb_title(ctx);
    if (flat_native_is_optional_id(id)) {
        return flat_native_invoke_optional(id, ctx);
    }
    switch ((FlatNativeId)id) {
    case FLAT_NATIVE_PANIC_IS_EXT: return flat_native_panic_is_ext(ctx);
    case FLAT_NATIVE_PANIC_EXT_ERROR: return flat_native_panic_ext_error(ctx);
    case FLAT_NATIVE_PANIC_EXT_ERR_CODE: return flat_native_panic_ext_err_code(ctx);
    case FLAT_NATIVE_PANIC_EXT_ERR_CODE2: return flat_native_panic_ext_err_code2(ctx);
    case FLAT_NATIVE_PANIC_EXT_ERR_SOURCE: return flat_native_panic_ext_err_source(ctx);
    case FLAT_NATIVE_GUARD_TRULY: return flat_native_guard_truly(ctx);
    case FLAT_NATIVE_GUARD_FALSELY: return flat_native_guard_falsely(ctx);
    case FLAT_NATIVE_IO_OUTLN:
        return flat_native_io_outln(ctx);
    case FLAT_NATIVE_IO_OUT:
        return flat_native_io_out(ctx);
    case FLAT_NATIVE_IO_OUTVAR:
        return flat_native_io_outvar(ctx);
    case FLAT_NATIVE_IO_IN:
        return flat_native_io_in(ctx);
    case FLAT_NATIVE_IO_INLN:
        return flat_native_io_inln(ctx);
    case FLAT_NATIVE_IO_IN_NUM:
        return flat_native_io_in_num(ctx);
    case FLAT_NATIVE_IO_IN_BOOL:
        return flat_native_io_in_bool(ctx);
    case FLAT_NATIVE_IO_IN_LIST:
        return flat_native_io_in_list(ctx);
    case FLAT_NATIVE_IO_IN_OBJECT:
        return flat_native_io_in_object(ctx);
    case FLAT_NATIVE_IO_IN_BOOLS:
        return flat_native_io_in_bools(ctx);
    case FLAT_NATIVE_IO_DOCS:
        return flat_native_io_docs(ctx);
    case FLAT_NATIVE_IO_CTXIN:
        return flat_native_io_ctxin(ctx);
    case FLAT_NATIVE_IO_CTXOUT:
        return flat_native_io_ctxout(ctx);
    case FLAT_NATIVE_IO_CTXERR:
        return flat_native_io_ctxerr(ctx);
    case FLAT_NATIVE_IO_ERR:
        return flat_native_io_err(ctx);
    case FLAT_NATIVE_IO_ERRLN:
        return flat_native_io_errln(ctx);
    case FLAT_NATIVE_IO_OUTCLS:
        return flat_native_io_outcls(ctx);
    case FLAT_NATIVE_STR_TO_NUM:
        return flat_native_str_to_num(ctx);
    case FLAT_NATIVE_STR_TO_BOOL:
        return flat_native_str_to_bool(ctx);
    case FLAT_NATIVE_STR_LEN:
        return flat_native_str_len(ctx);
    case FLAT_NATIVE_STR_REPEAT:
        return flat_native_str_repeat(ctx);
    case FLAT_NATIVE_STR_CONCAT:
        return flat_native_str_concat(ctx);
    case FLAT_NATIVE_STR_SLICE:
        return flat_native_str_slice(ctx);
    case FLAT_NATIVE_STR_INDEX_OF:
        return flat_native_str_index_of(ctx);
    case FLAT_NATIVE_STR_CONTAINS:
        return flat_native_str_contains(ctx);
    case FLAT_NATIVE_STR_STARTS_WITH:
        return flat_native_str_starts_with(ctx);
    case FLAT_NATIVE_STR_ENDS_WITH:
        return flat_native_str_ends_with(ctx);
    case FLAT_NATIVE_STR_TRIM:
        return flat_native_str_trim(ctx);
    case FLAT_NATIVE_STR_SPLIT:
        return flat_native_str_split(ctx);
    case FLAT_NATIVE_STR_JOIN:
        return flat_native_str_join(ctx);
    case FLAT_NATIVE_STR_LOWER:
        return flat_native_str_lower(ctx);
    case FLAT_NATIVE_STR_UPPER:
        return flat_native_str_upper(ctx);
    case FLAT_NATIVE_STR_REPLACE:
        return flat_native_str_replace(ctx);
    case FLAT_NATIVE_STR_REPLACE_ALL:
        return flat_native_str_replace_all(ctx);
    case FLAT_NATIVE_JSON_PARSE:
        return flat_native_json_parse(ctx);
    case FLAT_NATIVE_JSON_PARSE_LIST:
        return flat_native_json_parse_list(ctx);
    case FLAT_NATIVE_JSON_PARSE_OBJECT:
        return flat_native_json_parse_object(ctx);
    case FLAT_NATIVE_JSON_PARSE_BOOLS:
        return flat_native_json_parse_bools(ctx);
    case FLAT_NATIVE_JSON_STRINGIFY:
        return flat_native_json_stringify(ctx);
    case FLAT_NATIVE_JSON_CHECK:
        return flat_native_json_check(ctx);
    case FLAT_NATIVE_JSON_FIND:
        return flat_native_json_find(ctx);
    case FLAT_NATIVE_JSON_COUNT:
        return flat_native_json_count(ctx);
    default:
        return -1;
    }
}


int flat_native_invoke(uint16_t id, FlatNativeCtx *ctx) {
    char module[FGIR_NATIVE_MODULE_LEN] = {0};
    char err[256];
    FlatNativeThreadCapability policy;
    int gated = 0;
#if FLAT_WITH_DBLM
    int dblm_gated = 0;
#endif
    int result;

    if (!ctx || id >= FLAT_NATIVE_COUNT) return -1;

    /* Load/publish optional plugin metadata before selecting its invocation gate.
     * Otherwise the first call could observe a built-in default and bypass a
     * plugin's SERIALIZED declaration while the handler is being lazy-loaded. */
    if (flat_native_is_optional_id(id) &&
        flat_native_runtime_prepare(ctx->native_runtime, id, err, sizeof err) != 0) {
        fprintf(stderr, "flvm: %s\n", err[0] ? err : "native preparation failed");
        return -1;
    }

    if (flat_native_module_for_id(id, module, sizeof module) == 0) {
        policy = flat_native_module_worker_policy(module);
        if (flat_native_worker_mode_is_active() &&
            policy != FLAT_NATIVE_THREAD_CAP_THREAD_SAFE &&
            policy != FLAT_NATIVE_THREAD_CAP_SERIALIZED) {
            fprintf(stderr, "flvm: native module %s is not permitted while worker execution is active\n",
                    module);
            return -1;
        }
        if (policy == FLAT_NATIVE_THREAD_CAP_SERIALIZED) {
            if (flat_native_module_gate_enter(module) != 0) return -1;
            gated = 1;
        }
    }

#if FLAT_WITH_DBLM
    /* mapGrow owns the gate transition itself: mode=force must close the gate
     * and wait for every other DBLM native call to leave before aborting. */
    if (module[0] && strcmp(module, "dblm") == 0 && (id != FLAT_NATIVE_DBLM_MAP_GROW && id != FLAT_NATIVE_DBLM_RESIZE_STATE && id != FLAT_NATIVE_DBLM_WAIT_RESIZE)) {
        if (flat_dblm_native_enter(err, sizeof err) != 0) {
            const char *msg = err[0] ? err : "dblm.resize.force.started";
            if (ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
            snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%.*s",
                     (int)(sizeof ctx->panic_detail - 1u), msg);
            if (gated) (void)flat_native_module_gate_leave(module);
            return -1;
        }
        dblm_gated = 1;
    }
#endif
    result = flat_native_invoke_inner(id, ctx);
#if FLAT_WITH_DBLM
    if (dblm_gated) flat_dblm_native_leave();
#endif
    if (gated && flat_native_module_gate_leave(module) != 0) return -1;
    return result;
}
