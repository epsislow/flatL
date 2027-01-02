#include "flat_native_plugin.h"
#include "flat_sockets_native.h"
#include "flat_tls_native.h"
#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_mods.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#if defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)
#define FLAT_HAVE_DLOPEN 1
#include <dlfcn.h>
#endif

static int (*g_handlers[FLAT_NATIVE_COUNT])(FlatNativeCtx *);
static unsigned char g_embedded_handlers[FLAT_NATIVE_COUNT];
static _Thread_local int g_registering_embedded;
static int g_registry_initialized;
static char g_search_dir[512];
static char g_native_path[512];
static int g_native_path_initialized;

/*
 * Process-wide plugin state has two independent critical sections:
 * - runtime lock: one-time initialization, search path, and lazy module loading;
 * - registry lock: handler table publication and lookup.
 *
 * The runtime lock may be held while a plugin initializer runs. Plugin
 * registration only takes the registry lock, so initializer callbacks can
 * publish handlers without recursively acquiring the runtime lock. Native
 * handlers are always invoked after both locks have been released.
 */
static atomic_flag g_runtime_lock = ATOMIC_FLAG_INIT;
static atomic_flag g_registry_lock = ATOMIC_FLAG_INIT;

/* Plugin init registration is staged per thread and committed only on success. */
static _Thread_local int g_plugin_staging;
static _Thread_local int (*g_plugin_staged_handlers[FLAT_NATIVE_COUNT])(FlatNativeCtx *);
static _Thread_local unsigned char g_plugin_staged_set[FLAT_NATIVE_COUNT];

static void runtime_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_runtime_lock, memory_order_acquire)) {
    }
}

static void runtime_unlock(void) {
    atomic_flag_clear_explicit(&g_runtime_lock, memory_order_release);
}

static void registry_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_registry_lock, memory_order_acquire)) {
    }
}

static void registry_unlock(void) {
    atomic_flag_clear_explicit(&g_registry_lock, memory_order_release);
}

static int (*registry_get_handler(uint16_t id))(FlatNativeCtx *) {
    int (*handler)(FlatNativeCtx *) = NULL;
    if (id >= FLAT_NATIVE_COUNT) {
        return NULL;
    }
    registry_lock();
    handler = g_handlers[id];
    registry_unlock();
    return handler;
}

static int registry_is_embedded(uint16_t id) {
    int embedded = 0;
    if (id >= FLAT_NATIVE_COUNT) {
        return 0;
    }
    registry_lock();
    embedded = g_embedded_handlers[id] != 0;
    registry_unlock();
    return embedded;
}

#ifdef FLAT_HAVE_DLOPEN
static void plugin_staging_begin(void) {
    memset(g_plugin_staged_handlers, 0, sizeof g_plugin_staged_handlers);
    memset(g_plugin_staged_set, 0, sizeof g_plugin_staged_set);
    g_plugin_staging = 1;
}

static void plugin_staging_end(int commit) {
    size_t i;
    g_plugin_staging = 0;
    if (!commit) {
        memset(g_plugin_staged_handlers, 0, sizeof g_plugin_staged_handlers);
        memset(g_plugin_staged_set, 0, sizeof g_plugin_staged_set);
        return;
    }
    registry_lock();
    for (i = 0; i < FLAT_NATIVE_COUNT; i++) {
        if (g_plugin_staged_set[i]) {
            g_handlers[i] = g_plugin_staged_handlers[i];
            g_embedded_handlers[i] = 0;
        }
    }
    registry_unlock();
    memset(g_plugin_staged_handlers, 0, sizeof g_plugin_staged_handlers);
    memset(g_plugin_staged_set, 0, sizeof g_plugin_staged_set);
}
#endif
static int g_loaded_math_trig;
static int g_loaded_math_stats;
static int g_loaded_math_mdim;
#if FLAT_WITH_MATH_GPU
static int g_loaded_math_gpu;
#endif
static int g_loaded_math;
static int g_loaded_list;
static int g_loaded_obj;
static int g_loaded_vcx;
static int g_loaded_executor;
static int g_loaded_csv;

#if FLAT_WITH_UIBASH
static void register_embedded_uibash(void) {
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_CREATE_TERM, flat_native_uibash_create_term);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_TERM_EXISTS, flat_native_uibash_term_exists);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_DESTROY_TERM, flat_native_uibash_destroy_term);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_ENTER, flat_native_uibash_enter);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_EXIT, flat_native_uibash_exit);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_WAIT, flat_native_uibash_wait);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_STOP, flat_native_uibash_stop);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_POLL_INPUT, flat_native_uibash_poll_input);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_NEXT_KEY, flat_native_uibash_next_key);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_INPUT_FINISH, flat_native_uibash_input_finish);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_ON, flat_native_uibash_on);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_OFF, flat_native_uibash_off);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_GET_SIZE, flat_native_uibash_get_size);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_IS_EOF, flat_native_uibash_is_eof);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_WRITE, flat_native_uibash_write);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_WRITE_AT, flat_native_uibash_write_at);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_MOVE_CURSOR, flat_native_uibash_move_cursor);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_MOVE_CURSOR_BY, flat_native_uibash_move_cursor_by);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_CLEAR_LINE, flat_native_uibash_clear_line);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_CLEAR_SCREEN, flat_native_uibash_clear_screen);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_CURSOR, flat_native_uibash_cursor);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_FLUSH, flat_native_uibash_flush);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_SET_FG, flat_native_uibash_set_fg);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_SET_BG, flat_native_uibash_set_bg);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_RESET_FG, flat_native_uibash_reset_fg);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_RESET_BG, flat_native_uibash_reset_bg);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_RESET_COLORS, flat_native_uibash_reset_colors);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_SET_STYLE, flat_native_uibash_set_style);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_UNSET_STYLE, flat_native_uibash_unset_style);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_RESET_STYLE, flat_native_uibash_reset_style);
    flat_native_plugin_register(FLAT_NATIVE_UIBASH_SET_COLORS, flat_native_uibash_set_colors);
}
#endif

#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
static void register_embedded_proc(void) {
    flat_native_plugin_register(FLAT_NATIVE_PROC_CREATE, flat_native_proc_create);
    flat_native_plugin_register(FLAT_NATIVE_PROC_CLONE, flat_native_proc_clone);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_EXECUTABLE, flat_native_proc_set_executable);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_ARGS, flat_native_proc_set_args);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_CWD, flat_native_proc_set_cwd);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_ENV, flat_native_proc_set_env);
    flat_native_plugin_register(FLAT_NATIVE_PROC_UNSET_ENV, flat_native_proc_unset_env);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_STDIN, flat_native_proc_set_stdin);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_STDOUT, flat_native_proc_set_stdout);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SET_STDERR, flat_native_proc_set_stderr);
    flat_native_plugin_register(FLAT_NATIVE_PROC_RUN, flat_native_proc_run);
    flat_native_plugin_register(FLAT_NATIVE_PROC_PID, flat_native_proc_pid);
    flat_native_plugin_register(FLAT_NATIVE_PROC_WAIT, flat_native_proc_wait);
    flat_native_plugin_register(FLAT_NATIVE_PROC_TRY_WAIT, flat_native_proc_try_wait);
    flat_native_plugin_register(FLAT_NATIVE_PROC_EXIT_CODE, flat_native_proc_exit_code);
    flat_native_plugin_register(FLAT_NATIVE_PROC_IS_RUNNING, flat_native_proc_is_running);
    flat_native_plugin_register(FLAT_NATIVE_PROC_HAS_RUN, flat_native_proc_has_run);
    flat_native_plugin_register(FLAT_NATIVE_PROC_PIPE_TO, flat_native_proc_pipe_to);
    flat_native_plugin_register(FLAT_NATIVE_PROC_ADD_PIPE_TO, flat_native_proc_add_pipe_to);
    flat_native_plugin_register(FLAT_NATIVE_PROC_RUN_PIPE, flat_native_proc_run_pipe);
    flat_native_plugin_register(FLAT_NATIVE_PROC_WAIT_PIPE, flat_native_proc_wait_pipe);
    flat_native_plugin_register(FLAT_NATIVE_PROC_PIPE_EXIT_CODE, flat_native_proc_pipe_exit_code);
    flat_native_plugin_register(FLAT_NATIVE_PROC_CLOSE_PIPE, flat_native_proc_close_pipe);
    flat_native_plugin_register(FLAT_NATIVE_PROC_READ, flat_native_proc_read);
    flat_native_plugin_register(FLAT_NATIVE_PROC_WRITE, flat_native_proc_write);
    flat_native_plugin_register(FLAT_NATIVE_PROC_CLOSE_STREAM, flat_native_proc_close_stream);
    flat_native_plugin_register(FLAT_NATIVE_PROC_TERMINATE, flat_native_proc_terminate);
    flat_native_plugin_register(FLAT_NATIVE_PROC_KILL, flat_native_proc_kill);
    flat_native_plugin_register(FLAT_NATIVE_PROC_SIGNAL, flat_native_proc_signal);
    flat_native_plugin_register(FLAT_NATIVE_PROC_CLOSE, flat_native_proc_close);
    flat_native_plugin_register(FLAT_NATIVE_PROC_FORCE_CLOSE, flat_native_proc_force_close);
    flat_native_plugin_register(FLAT_NATIVE_PROC_FORCE_CLOSE_PIPE, flat_native_proc_force_close_pipe);
}
#endif

static void register_embedded_mem(void) {
    flat_native_plugin_register(FLAT_NATIVE_MEM_VARS_MAX, flat_native_mem_vars_max);
    flat_native_plugin_register(FLAT_NATIVE_MEM_VARS_USED, flat_native_mem_vars_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_VARS_AVAIL, flat_native_mem_vars_avail);
    flat_native_plugin_register(FLAT_NATIVE_MEM_LIST_MAX, flat_native_mem_list_max);
    flat_native_plugin_register(FLAT_NATIVE_MEM_LIST_USED, flat_native_mem_list_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_LIST_AVAIL, flat_native_mem_list_avail);
    flat_native_plugin_register(FLAT_NATIVE_MEM_OBJECT_MAX, flat_native_mem_object_max);
    flat_native_plugin_register(FLAT_NATIVE_MEM_OBJECT_USED, flat_native_mem_object_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_OBJECT_AVAIL, flat_native_mem_object_avail);
    flat_native_plugin_register(FLAT_NATIVE_MEM_STRREF_MAX, flat_native_mem_strref_max);
    flat_native_plugin_register(FLAT_NATIVE_MEM_STRREF_USED, flat_native_mem_strref_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_STRREF_AVAIL, flat_native_mem_strref_avail);
    flat_native_plugin_register(FLAT_NATIVE_MEM_STR_USED, flat_native_mem_str_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_BOOL_USED, flat_native_mem_bool_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_NUM_USED, flat_native_mem_num_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_NULL_USED, flat_native_mem_null_used);
    flat_native_plugin_register(FLAT_NATIVE_MEM_REF_EMPTY, flat_native_mem_ref_empty);
    flat_native_plugin_register(FLAT_NATIVE_MEM_REF_FROM, flat_native_mem_ref_from);
    flat_native_plugin_register(FLAT_NATIVE_MEM_TYPE_OF, flat_native_mem_type_of);
    flat_native_plugin_register(FLAT_NATIVE_MEM_SLOT_TYPE, flat_native_mem_slot_type);
    flat_native_plugin_register(FLAT_NATIVE_MEM_SLOT_FROZEN, flat_native_mem_slot_frozen);
    flat_native_plugin_register(FLAT_NATIVE_MEM_SLOT_CONST, flat_native_mem_slot_const);
    flat_native_plugin_register(FLAT_NATIVE_MEM_INFO_RES_ID, flat_native_mem_info_res_id);
}

static void register_embedded_date(void) {
    flat_native_plugin_register(FLAT_NATIVE_STR_TO_DATE, flat_native_str_to_date);
    flat_native_plugin_register(FLAT_NATIVE_STR_TO_TIME, flat_native_str_to_time);
    flat_native_plugin_register(FLAT_NATIVE_STR_TO_DATETIME, flat_native_str_to_datetime);
    flat_native_plugin_register(FLAT_NATIVE_DATE_FORMAT, flat_native_date_format);
    flat_native_plugin_register(FLAT_NATIVE_DATE_PARSE_AUTO, flat_native_date_parse_auto);
    flat_native_plugin_register(FLAT_NATIVE_DATE_PARSE, flat_native_date_parse);
    flat_native_plugin_register(FLAT_NATIVE_DATE_NOW, flat_native_date_now);
    flat_native_plugin_register(FLAT_NATIVE_DATE_TODAY, flat_native_date_today);
    flat_native_plugin_register(FLAT_NATIVE_DATE_ADD, flat_native_date_add);
    flat_native_plugin_register(FLAT_NATIVE_DATE_CMP, flat_native_date_cmp);
    flat_native_plugin_register(FLAT_NATIVE_DATE_TO_SECONDS, flat_native_date_to_seconds);
    flat_native_plugin_register(FLAT_NATIVE_DATE_FROM_SECONDS, flat_native_date_from_seconds);
    flat_native_plugin_register(FLAT_NATIVE_DATE_TO_MS, flat_native_date_to_ms);
    flat_native_plugin_register(FLAT_NATIVE_DATE_FROM_MS, flat_native_date_from_ms);
    flat_native_plugin_register(FLAT_NATIVE_DATE_TIME_TO_SEC, flat_native_date_time_to_sec);
    flat_native_plugin_register(FLAT_NATIVE_DATE_SEC_TO_TIME, flat_native_date_sec_to_time);
    flat_native_plugin_register(FLAT_NATIVE_DATE_RUN_OFFSET, flat_native_date_run_offset);
}

static void register_embedded_clock(void) {
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_NOW, flat_native_clock_now);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_NOW_US, flat_native_clock_now_us);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_CREATE, flat_native_clock_create);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_START, flat_native_clock_start);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_STOP, flat_native_clock_stop);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_RESET, flat_native_clock_reset);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_ELAPSED, flat_native_clock_elapsed);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_RUNNING, flat_native_clock_running);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_LAP, flat_native_clock_lap);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_LAP_COUNT, flat_native_clock_lap_count);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_LAP_LAST, flat_native_clock_lap_last);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_LAP_GET, flat_native_clock_lap_get);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_LAP_CLEAR, flat_native_clock_lap_clear);
    flat_native_plugin_register(FLAT_NATIVE_CLOCK_CLOSE, flat_native_clock_close);
}

#if FLAT_WITH_ENV
static void register_embedded_env(void) {
    flat_native_plugin_register(FLAT_NATIVE_ENV_HAS, flat_native_env_has);
    flat_native_plugin_register(FLAT_NATIVE_ENV_GET, flat_native_env_get);
    flat_native_plugin_register(FLAT_NATIVE_ENV_ARGC, flat_native_env_argc);
    flat_native_plugin_register(FLAT_NATIVE_ENV_ARGS, flat_native_env_args);
}
#endif

#if FLAT_WITH_PATH
static void register_embedded_path(void) {
    flat_native_plugin_register(FLAT_NATIVE_PATH_JOIN, flat_native_path_join);
    flat_native_plugin_register(FLAT_NATIVE_PATH_BASE, flat_native_path_base);
    flat_native_plugin_register(FLAT_NATIVE_PATH_DIR, flat_native_path_dir);
    flat_native_plugin_register(FLAT_NATIVE_PATH_EXT, flat_native_path_ext);
    flat_native_plugin_register(FLAT_NATIVE_PATH_NORMALIZE, flat_native_path_normalize);
    flat_native_plugin_register(FLAT_NATIVE_PATH_IS_ABS, flat_native_path_is_abs);
}
#endif

#if FLAT_WITH_FS
static void register_embedded_fs(void) {
    flat_native_plugin_register(FLAT_NATIVE_FS_EXISTS, flat_native_fs_exists);
    flat_native_plugin_register(FLAT_NATIVE_FS_IS_FILE, flat_native_fs_is_file);
    flat_native_plugin_register(FLAT_NATIVE_FS_IS_DIR, flat_native_fs_is_dir);
    flat_native_plugin_register(FLAT_NATIVE_FS_MKDIR, flat_native_fs_mkdir);
    flat_native_plugin_register(FLAT_NATIVE_FS_LIST_DIR, flat_native_fs_list_dir);
    flat_native_plugin_register(FLAT_NATIVE_FS_REMOVE, flat_native_fs_remove);
}
#endif

#if FLAT_WITH_ENC
static void register_embedded_enc(void) {
    flat_native_plugin_register(FLAT_NATIVE_ENC_ENCODE, flat_native_enc_encode);
    flat_native_plugin_register(FLAT_NATIVE_ENC_DECODE, flat_native_enc_decode);
}
#endif

#if FLAT_WITH_RE
static void register_embedded_re(void) {
    flat_native_plugin_register(FLAT_NATIVE_RE_TEST, flat_native_re_test);
    flat_native_plugin_register(FLAT_NATIVE_RE_MATCH, flat_native_re_match);
    flat_native_plugin_register(FLAT_NATIVE_RE_FIND, flat_native_re_find);
    flat_native_plugin_register(FLAT_NATIVE_RE_REPLACE, flat_native_re_replace);
    flat_native_plugin_register(FLAT_NATIVE_RE_SPLIT, flat_native_re_split);
}
#endif

#if FLAT_WITH_HASH
static void register_embedded_hash(void) {
    flat_native_plugin_register(FLAT_NATIVE_HASH_DIGEST, flat_native_hash_digest);
    flat_native_plugin_register(FLAT_NATIVE_HASH_HMAC, flat_native_hash_hmac);
    flat_native_plugin_register(FLAT_NATIVE_HASH_RANDOM_BYTES, flat_native_hash_random_bytes);
}
#endif

#if FLAT_WITH_JWT
static void register_embedded_jwt(void) {
    flat_native_plugin_register(FLAT_NATIVE_JWT_SIGN, flat_native_jwt_sign);
    flat_native_plugin_register(FLAT_NATIVE_JWT_VERIFY, flat_native_jwt_verify);
    flat_native_plugin_register(FLAT_NATIVE_JWT_DECODE, flat_native_jwt_decode);
    flat_native_plugin_register(FLAT_NATIVE_JWT_HEADER, flat_native_jwt_header);
    flat_native_plugin_register(FLAT_NATIVE_JWT_CLAIMS, flat_native_jwt_claims);
}
#endif

#if FLAT_WITH_BYTES
static void register_embedded_bytes(void) {
    flat_native_plugin_register(FLAT_NATIVE_BYTES_READ, flat_native_bytes_read);
    flat_native_plugin_register(FLAT_NATIVE_BYTES_WRITE, flat_native_bytes_write);
    flat_native_plugin_register(FLAT_NATIVE_BYTES_CONCAT, flat_native_bytes_concat);
    flat_native_plugin_register(FLAT_NATIVE_BYTES_SLICE, flat_native_bytes_slice);
    flat_native_plugin_register(FLAT_NATIVE_BYTES_LEN, flat_native_bytes_len);
    flat_native_plugin_register(FLAT_NATIVE_BYTES_WRITESTR, flat_native_bytes_writestr);
}
#endif

#if FLAT_WITH_DOM
static void register_embedded_dom(void) {
    flat_native_plugin_register(FLAT_NATIVE_DOM_PARSE_HTML, flat_native_dom_parse_html);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SELECT, flat_native_dom_select);
    flat_native_plugin_register(FLAT_NATIVE_DOM_TEXT, flat_native_dom_text);
    flat_native_plugin_register(FLAT_NATIVE_DOM_ATTR, flat_native_dom_attr);
    flat_native_plugin_register(FLAT_NATIVE_DOM_FORM_FIELDS, flat_native_dom_form_fields);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CLOSE, flat_native_dom_close);
    flat_native_plugin_register(FLAT_NATIVE_DOM_TAG, flat_native_dom_tag);
    flat_native_plugin_register(FLAT_NATIVE_DOM_HAS_ATTR, flat_native_dom_has_attr);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CLASSES, flat_native_dom_classes);
    flat_native_plugin_register(FLAT_NATIVE_DOM_HAS_CLASS, flat_native_dom_has_class);
    flat_native_plugin_register(FLAT_NATIVE_DOM_PARENT, flat_native_dom_parent);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CHILDREN, flat_native_dom_children);
    flat_native_plugin_register(FLAT_NATIVE_DOM_NEXT, flat_native_dom_next);
    flat_native_plugin_register(FLAT_NATIVE_DOM_PREV, flat_native_dom_prev);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CLOSEST, flat_native_dom_closest);
    flat_native_plugin_register(FLAT_NATIVE_DOM_VALUE, flat_native_dom_value);
    flat_native_plugin_register(FLAT_NATIVE_DOM_DATA, flat_native_dom_data);
    flat_native_plugin_register(FLAT_NATIVE_DOM_INPUT_TYPE, flat_native_dom_input_type);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CHECKED, flat_native_dom_checked);
    flat_native_plugin_register(FLAT_NATIVE_DOM_DISABLED, flat_native_dom_disabled);
    flat_native_plugin_register(FLAT_NATIVE_DOM_REQUIRED, flat_native_dom_required);
    flat_native_plugin_register(FLAT_NATIVE_DOM_OPTIONS, flat_native_dom_options);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SELECTED_OPTIONS, flat_native_dom_selected_options);
    flat_native_plugin_register(FLAT_NATIVE_DOM_ID, flat_native_dom_id);
    flat_native_plugin_register(FLAT_NATIVE_DOM_TEXT_CONTENT, flat_native_dom_text_content);
    flat_native_plugin_register(FLAT_NATIVE_DOM_INNER_TEXT, flat_native_dom_inner_text);
    flat_native_plugin_register(FLAT_NATIVE_DOM_HTML, flat_native_dom_html);
    flat_native_plugin_register(FLAT_NATIVE_DOM_OUTER_HTML, flat_native_dom_outer_html);
    flat_native_plugin_register(FLAT_NATIVE_DOM_PROP, flat_native_dom_prop);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CREATE_ELEMENT, flat_native_dom_create_element);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CREATE_TEXT, flat_native_dom_create_text);
    flat_native_plugin_register(FLAT_NATIVE_DOM_APPEND, flat_native_dom_append);
    flat_native_plugin_register(FLAT_NATIVE_DOM_PREPEND, flat_native_dom_prepend);
    flat_native_plugin_register(FLAT_NATIVE_DOM_INSERT_BEFORE, flat_native_dom_insert_before);
    flat_native_plugin_register(FLAT_NATIVE_DOM_REMOVE, flat_native_dom_remove);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CLEAR, flat_native_dom_clear);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SET_ATTR, flat_native_dom_set_attr);
    flat_native_plugin_register(FLAT_NATIVE_DOM_REMOVE_ATTR, flat_native_dom_remove_attr);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SET_DATA, flat_native_dom_set_data);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SET_PROP, flat_native_dom_set_prop);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SET_TEXT, flat_native_dom_set_text);
    flat_native_plugin_register(FLAT_NATIVE_DOM_SET_HTML, flat_native_dom_set_html);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CREATE_FRAG, flat_native_dom_create_frag);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CLONE, flat_native_dom_clone);
    flat_native_plugin_register(FLAT_NATIVE_DOM_CREATE_COMMENT, flat_native_dom_create_comment);
    flat_native_plugin_register(FLAT_NATIVE_DOM_REPLACE, flat_native_dom_replace);
}
#endif

#if defined(FLAT_WASM_BUILD) && !FLAT_WITH_TLS
/*
 * Browser/WASM builds intentionally disable the native OpenSSL transport.
 * Keep the public native ID registered without creating a link-time dependency
 * on mod_tls.c: some embedded/WASM link configurations compile the plugin host
 * independently from the optional native TLS module.
 */
static int flat_native_tls_connect_wasm_disabled(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", "tls.disabled");
    return -1;
}
static int flat_native_tls_listen_wasm_disabled(FlatNativeCtx *ctx) {
    if (ctx && ctx->io_status) *ctx->io_status = FLAT_IO_ERR;
    if (ctx) snprintf(ctx->panic_detail, sizeof ctx->panic_detail, "%s", "tls.disabled");
    return -1;
}
#endif

static void register_embedded_tcp_sockets(void) {
#if defined(FLAT_WASM_BUILD) && !FLAT_WITH_TLS
    flat_native_plugin_register(FLAT_NATIVE_TLS_CONNECT, flat_native_tls_connect_wasm_disabled);
    flat_native_plugin_register(FLAT_NATIVE_TLS_LISTEN, flat_native_tls_listen_wasm_disabled);
#else
    flat_native_plugin_register(FLAT_NATIVE_TLS_CONNECT, flat_native_tls_connect);
    flat_native_plugin_register(FLAT_NATIVE_TLS_LISTEN, flat_native_tls_listen);
#endif
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_CONNECT, flat_native_sockets_tcp_connect);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_PEER_SOURCE, flat_native_sockets_tcp_peer_source);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_LISTEN, flat_native_sockets_tcp_listen);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_SOURCE, flat_native_sockets_tcp_source);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_BOUND_PORT, flat_native_sockets_tcp_bound_port);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_STOP, flat_native_sockets_tcp_stop);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_SEND, flat_native_sockets_tcp_send);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_SHUTDOWN_WRITE, flat_native_sockets_tcp_shutdown_write);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_CLOSE, flat_native_sockets_tcp_close);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_PEER_STATE, flat_native_sockets_tcp_peer_state);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_TCP_LISTENER_STATE, flat_native_sockets_tcp_listener_state);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_BIND, flat_native_sockets_udp_bind);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_SOURCE, flat_native_sockets_udp_source);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_BOUND_PORT, flat_native_sockets_udp_bound_port);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_SEND_TO, flat_native_sockets_udp_send_to);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_CLOSE, flat_native_sockets_udp_close);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_UDP_STATE, flat_native_sockets_udp_state);
}

#if FLAT_WITH_HTTP
static void register_embedded_http(void) {
    flat_native_plugin_register(FLAT_NATIVE_HTTP_CREATE, flat_native_http_create);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SUPPORTED, flat_native_sockets_ws_supported);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_CONNECT, flat_native_sockets_ws_connect);
    flat_native_plugin_register(FLAT_NATIVE_WSS_CONNECT, flat_native_wss_connect);
    flat_native_plugin_register(FLAT_NATIVE_WSS_LISTEN, flat_native_wss_listen);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SEND, flat_native_sockets_ws_send);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SEND_BINARY, flat_native_sockets_ws_send_binary);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_CLOSE, flat_native_sockets_ws_close);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_LISTEN, flat_native_sockets_ws_listen);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_STOP, flat_native_sockets_ws_stop);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SOURCE, flat_native_sockets_ws_source);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SERVER_SEND, flat_native_sockets_ws_server_send);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SERVER_SEND_BINARY, flat_native_sockets_ws_server_send_binary);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SERVER_CLOSE, flat_native_sockets_ws_server_close);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_PEER_STATE, flat_native_sockets_ws_peer_state);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_LISTENER_STATE, flat_native_sockets_ws_listener_state);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_LISTENER_PEERS, flat_native_sockets_ws_listener_peers);
    flat_native_plugin_register(FLAT_NATIVE_SOCKETS_WS_SERVER_CLOSE_ALL, flat_native_sockets_ws_server_close_all);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_HEADER, flat_native_http_header);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_REQUEST_BODY, flat_native_http_request_body);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_RESPONSE_BODY, flat_native_http_response_body);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_TIMEOUT, flat_native_http_timeout);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_SEND, flat_native_http_send);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_STATUS, flat_native_http_status);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_ERROR, flat_native_http_error);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_ERROR_CODE, flat_native_http_error_code);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_CLOSE, flat_native_http_close);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_HEADERS, flat_native_http_headers);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_JSON, flat_native_http_json);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_RESPONSE_HEADERS, flat_native_http_response_headers);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_MAX_BODY, flat_native_http_max_body);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_TRANSPORT_OK, flat_native_http_transport_ok);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_STATUS_OK, flat_native_http_status_ok);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_REQUEST_INFO, flat_native_http_request_info);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_RESPONSE_INFO, flat_native_http_response_info);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_MAX_REDIRECTS, flat_native_http_max_redirects);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_RESPONSE_STATUSES, flat_native_http_response_statuses);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_BEARER, flat_native_http_bearer);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_BASIC, flat_native_http_basic);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_FORM, flat_native_http_form);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_ADD_PART, flat_native_http_add_part);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_ADD_FILE_PART, flat_native_http_add_file_part);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_REMOVE_PART, flat_native_http_remove_part);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_RESET_PARTS, flat_native_http_reset_parts);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_PARTS_LOAD, flat_native_http_parts_load);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_PARTS_MAX, flat_native_http_parts_max);
    flat_native_plugin_register(FLAT_NATIVE_HTTP_PART_INFO, flat_native_http_part_info);
}
#endif

static void register_embedded_vcx(void) {
    flat_native_plugin_register(FLAT_NATIVE_VCX_CURRENT, flat_native_vcx_current);
    flat_native_plugin_register(FLAT_NATIVE_VCX_ISACTIVE, flat_native_vcx_isactive);
    flat_native_plugin_register(FLAT_NATIVE_VCX_SET, flat_native_vcx_set);
    flat_native_plugin_register(FLAT_NATIVE_VCX_CREATE, flat_native_vcx_create);
    flat_native_plugin_register(FLAT_NATIVE_VCX_CREATE_AUTO, flat_native_vcx_create_auto);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VAR, flat_native_vcx_var);
    flat_native_plugin_register(FLAT_NATIVE_VCX_HAS_VAR, flat_native_vcx_has_var);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY, flat_native_vcx_vars_copy);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY_LIKE, flat_native_vcx_vars_copy_like);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_USED, flat_native_vcx_vars_used);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_AVAIL, flat_native_vcx_vars_avail);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_MAX, flat_native_vcx_vars_max);
    flat_native_plugin_register(FLAT_NATIVE_VCX_DESTROY, flat_native_vcx_destroy);
    flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY_BY_NAMES, flat_native_vcx_vars_copy_by_names);
    flat_native_plugin_register(FLAT_NATIVE_VCX_CALL_INSTR, flat_native_vcx_call_instr);
    flat_native_plugin_register(FLAT_NATIVE_VCX_DSCHEMA_ALLOW, flat_native_vcx_dschema_allow);
    flat_native_plugin_register(FLAT_NATIVE_VCX_DSCHEMA_LIST, flat_native_vcx_dschema_list);
    flat_native_plugin_register(FLAT_NATIVE_VCX_BIND_CALL_PARAMS, flat_native_vcx_bind_call_params);
    flat_native_plugin_register(FLAT_NATIVE_VCX_COPY_CALL_RETURN, flat_native_vcx_copy_call_return);
    g_loaded_vcx = 1;
}

static void register_embedded_executor(void) {
    flat_native_plugin_register(FLAT_NATIVE_EXECUTOR_UNIQUE_BEGIN, flat_native_executor_unique_begin);
    flat_native_plugin_register(FLAT_NATIVE_EXECUTOR_UNIQUE_END, flat_native_executor_unique_end);
    flat_native_plugin_register(FLAT_NATIVE_EXECUTOR_GLOBAL_BEGIN, flat_native_executor_global_begin);
    flat_native_plugin_register(FLAT_NATIVE_EXECUTOR_GLOBAL_END, flat_native_executor_global_end);
    g_loaded_executor = 1;
}

static void register_embedded_str_extras(void) {
    flat_native_plugin_register(FLAT_NATIVE_STR_FROM_NUM, flat_native_str_from_num);
}

static void register_embedded_file(void) {
    flat_native_plugin_register(FLAT_NATIVE_FILE_READ_CTX, flat_native_file_read_ctx);
    flat_native_plugin_register(FLAT_NATIVE_FILE_CREATE_CTX, flat_native_file_create_ctx);
    flat_native_plugin_register(FLAT_NATIVE_FILE_WRITE_CTX, flat_native_file_write_ctx);
    flat_native_plugin_register(FLAT_NATIVE_FILE_APPEND_CTX, flat_native_file_append_ctx);
    flat_native_plugin_register(FLAT_NATIVE_FILE_READ_WRITE_CTX, flat_native_file_read_write_ctx);
    flat_native_plugin_register(FLAT_NATIVE_FILE_READLN, flat_native_file_readln);
    flat_native_plugin_register(FLAT_NATIVE_FILE_READ, flat_native_file_read);
    flat_native_plugin_register(FLAT_NATIVE_FILE_WRITE, flat_native_file_write);
    flat_native_plugin_register(FLAT_NATIVE_FILE_WRITELN, flat_native_file_writeln);
    flat_native_plugin_register(FLAT_NATIVE_FILE_WRITE_BYTES, flat_native_file_write_bytes);
    flat_native_plugin_register(FLAT_NATIVE_FILE_FLUSH, flat_native_file_flush);
    flat_native_plugin_register(FLAT_NATIVE_FILE_POS, flat_native_file_pos);
    flat_native_plugin_register(FLAT_NATIVE_FILE_SIZE, flat_native_file_size);
    flat_native_plugin_register(FLAT_NATIVE_FILE_SETPOS, flat_native_file_setpos);
    flat_native_plugin_register(FLAT_NATIVE_FILE_SETPOS_REL, flat_native_file_setposrel);
    flat_native_plugin_register(FLAT_NATIVE_FILE_ISEOF, flat_native_file_iseof);
    flat_native_plugin_register(FLAT_NATIVE_FILE_CLOSE, flat_native_file_close);
    flat_native_plugin_register(FLAT_NATIVE_FILE_TRUNCATE, flat_native_file_truncate);
    flat_native_plugin_register(FLAT_NATIVE_FILE_SEP, flat_native_file_sep);
}

int flat_native_runtime_manifest_has_module(const FlatNativeRuntimeContext *runtime,
                                            const char *mod) {
    int i;
    if (!runtime || !runtime->manifest || runtime->manifest_count <= 0) {
        return 0;
    }
    for (i = 0; i < runtime->manifest_count; i++) {
        if (strcmp(runtime->manifest[i].module, mod) == 0) {
            return 1;
        }
    }
    return 0;
}

static void module_to_so_basename(const char *mod, char *out, size_t out_sz) {
    size_t i;
    snprintf(out, out_sz, "libflat_");
    if (strlen(out) + strlen(mod) + 8 >= out_sz) {
        out[0] = '\0';
        return;
    }
    {
        char *p = out + strlen(out);
        for (i = 0; mod[i]; i++) {
            p[i] = mod[i] == '.' ? '_' : mod[i];
        }
        p[i] = '\0';
    }
    snprintf(out + strlen(out), out_sz - strlen(out), ".so");
}

#if defined(FLAT_WASM_BUILD) || !defined(FLAT_HAVE_DLOPEN)
static int load_module_plugin_static(const char *mod, char *err, size_t err_size) {
#if FLAT_WITH_MATH_GPU
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_GPU) == 0) {
        if (g_loaded_math_gpu) return 0;
        flat_native_plugin_register(FLAT_NATIVE_MATH_GPU_CALC_LIST, flat_native_math_gpu_calc_list);
        flat_native_plugin_register(FLAT_NATIVE_MATH_GPU_CALC, flat_native_math_gpu_calc);
        g_loaded_math_gpu = 1;
        return 0;
    }
#endif
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_TRIG) == 0) {
        if (g_loaded_math_trig) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_SIN, flat_native_math_trig_sin);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_COS, flat_native_math_trig_cos);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_TAN, flat_native_math_trig_tan);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_NUM_PI, flat_native_math_trig_num_pi);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_NUM_TAU, flat_native_math_trig_num_tau);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_DEG_TO_RAD, flat_native_math_trig_deg_to_rad);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_RAD_TO_DEG, flat_native_math_trig_rad_to_deg);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_SIN_DEG, flat_native_math_trig_sin_deg);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_COS_DEG, flat_native_math_trig_cos_deg);
        flat_native_plugin_register(FLAT_NATIVE_MATH_TRIG_TAN_DEG, flat_native_math_trig_tan_deg);
        g_loaded_math_trig = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_STATS) == 0) {
        if (g_loaded_math_stats) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_MATH_STATS_MEAN, flat_native_math_stats_mean);
        flat_native_plugin_register(FLAT_NATIVE_MATH_STATS_MEDIAN, flat_native_math_stats_median);
        flat_native_plugin_register(FLAT_NATIVE_MATH_STATS_VAR, flat_native_math_stats_var);
        flat_native_plugin_register(FLAT_NATIVE_MATH_STATS_STDEV, flat_native_math_stats_stdev);
        g_loaded_math_stats = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_MDIM) == 0) {
        if (g_loaded_math_mdim) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_ADD, flat_native_math_mdim_add);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_SUBTRACT, flat_native_math_mdim_subtract);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_MULTIPLY, flat_native_math_mdim_multiply);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_DIVIDE, flat_native_math_mdim_divide);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_SUM, flat_native_math_mdim_sum);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_MIN, flat_native_math_mdim_min);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_MAX, flat_native_math_mdim_max);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_AVG, flat_native_math_mdim_avg);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_DOT, flat_native_math_mdim_dot);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_TRANSPOSE, flat_native_math_mdim_transpose);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_MATMUL, flat_native_math_mdim_matmul);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_RESHAPE, flat_native_math_mdim_reshape);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_DETERMINANT, flat_native_math_mdim_determinant);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MDIM_INVERSE, flat_native_math_mdim_inverse);
        g_loaded_math_mdim = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH) == 0) {
        if (g_loaded_math) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_MATH_POW, flat_native_math_pow);
        flat_native_plugin_register(FLAT_NATIVE_MATH_SQRT, flat_native_math_sqrt);
        flat_native_plugin_register(FLAT_NATIVE_MATH_EXP, flat_native_math_exp);
        flat_native_plugin_register(FLAT_NATIVE_MATH_LOG, flat_native_math_log);
        flat_native_plugin_register(FLAT_NATIVE_MATH_LOG10, flat_native_math_log10);
        flat_native_plugin_register(FLAT_NATIVE_MATH_FLOOR, flat_native_math_floor);
        flat_native_plugin_register(FLAT_NATIVE_MATH_CEIL, flat_native_math_ceil);
        flat_native_plugin_register(FLAT_NATIVE_MATH_ROUND, flat_native_math_round);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MOD, flat_native_math_mod);
        flat_native_plugin_register(FLAT_NATIVE_MATH_FLOOR_MOD, flat_native_math_floor_mod);
        flat_native_plugin_register(FLAT_NATIVE_MATH_SUM, flat_native_math_sum);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MIN, flat_native_math_min);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MAX, flat_native_math_max);
        flat_native_plugin_register(FLAT_NATIVE_MATH_SUM2, flat_native_math_sum2);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MIN2, flat_native_math_min2);
        flat_native_plugin_register(FLAT_NATIVE_MATH_MAX2, flat_native_math_max2);
        flat_native_plugin_register(FLAT_NATIVE_MATH_NUM_PI, flat_native_math_num_pi);
        flat_native_plugin_register(FLAT_NATIVE_MATH_NUM_TAU, flat_native_math_num_tau);
        flat_native_plugin_register(FLAT_NATIVE_MATH_NUM_E, flat_native_math_num_e);
        flat_native_plugin_register(FLAT_NATIVE_MATH_CALC, flat_native_math_calc);
        flat_native_plugin_register(FLAT_NATIVE_MATH_SEED, flat_native_math_seed);
        flat_native_plugin_register(FLAT_NATIVE_MATH_RANDOM, flat_native_math_random);
        flat_native_plugin_register(FLAT_NATIVE_MATH_CONV_UNIT, flat_native_math_conv_unit);
        g_loaded_math = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_LIST) == 0) {
        if (g_loaded_list) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_LIST_EMPTY, flat_native_list_empty);
        flat_native_plugin_register(FLAT_NATIVE_LIST_PACK, flat_native_list_pack);
        flat_native_plugin_register(FLAT_NATIVE_LIST_PUSH, flat_native_list_push);
        flat_native_plugin_register(FLAT_NATIVE_LIST_GET, flat_native_list_get);
        flat_native_plugin_register(FLAT_NATIVE_LIST_LEN, flat_native_list_len);
        flat_native_plugin_register(FLAT_NATIVE_LIST_PREPEND, flat_native_list_prepend);
        flat_native_plugin_register(FLAT_NATIVE_LIST_INSERT, flat_native_list_insert);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SET, flat_native_list_set);
        flat_native_plugin_register(FLAT_NATIVE_LIST_INDEX_OF, flat_native_list_index_of);
        flat_native_plugin_register(FLAT_NATIVE_LIST_CONTAINS, flat_native_list_contains);
        flat_native_plugin_register(FLAT_NATIVE_LIST_REMOVE_AT, flat_native_list_remove_at);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SLICE, flat_native_list_slice);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SPLICE, flat_native_list_splice);
        flat_native_plugin_register(FLAT_NATIVE_LIST_RANGE, flat_native_list_range);
        flat_native_plugin_register(FLAT_NATIVE_LIST_REPEAT, flat_native_list_repeat);
        flat_native_plugin_register(FLAT_NATIVE_LIST_IS_RECT, flat_native_list_is_rect);
        flat_native_plugin_register(FLAT_NATIVE_LIST_DIMS, flat_native_list_dims);
        flat_native_plugin_register(FLAT_NATIVE_LIST_RANK, flat_native_list_rank);
        flat_native_plugin_register(FLAT_NATIVE_LIST_IS_MATRIX, flat_native_list_is_matrix);
        flat_native_plugin_register(FLAT_NATIVE_LIST_IS_VECTOR, flat_native_list_is_vector);
        flat_native_plugin_register(FLAT_NATIVE_LIST_VALUES_TO, flat_native_list_values_to);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SORT, flat_native_list_sort);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SORT_MULTI, flat_native_list_sort_multi);
        flat_native_plugin_register(FLAT_NATIVE_LIST_SORT_ROWS, flat_native_list_sort_rows);
        g_loaded_list = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_OBJ) == 0) {
        if (g_loaded_obj) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_OBJ_EMPTY, flat_native_obj_empty);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_GET, flat_native_obj_get);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_SET, flat_native_obj_set);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_HAS, flat_native_obj_has);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_LEN, flat_native_obj_len);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_REMOVE, flat_native_obj_remove);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_KEYS, flat_native_obj_keys);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_VALUES, flat_native_obj_values);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_SET2, flat_native_obj_set2);
        flat_native_plugin_register(FLAT_NATIVE_OBJ_FROM_KVS, flat_native_obj_from_kvs);
        g_loaded_obj = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_VCX) == 0) {
        if (g_loaded_vcx) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_VCX_CURRENT, flat_native_vcx_current);
        flat_native_plugin_register(FLAT_NATIVE_VCX_ISACTIVE, flat_native_vcx_isactive);
        flat_native_plugin_register(FLAT_NATIVE_VCX_SET, flat_native_vcx_set);
        flat_native_plugin_register(FLAT_NATIVE_VCX_CREATE, flat_native_vcx_create);
        flat_native_plugin_register(FLAT_NATIVE_VCX_CREATE_AUTO, flat_native_vcx_create_auto);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VAR, flat_native_vcx_var);
        flat_native_plugin_register(FLAT_NATIVE_VCX_HAS_VAR, flat_native_vcx_has_var);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY, flat_native_vcx_vars_copy);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY_LIKE, flat_native_vcx_vars_copy_like);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_USED, flat_native_vcx_vars_used);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_AVAIL, flat_native_vcx_vars_avail);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_MAX, flat_native_vcx_vars_max);
        flat_native_plugin_register(FLAT_NATIVE_VCX_DESTROY, flat_native_vcx_destroy);
        flat_native_plugin_register(FLAT_NATIVE_VCX_VARS_COPY_BY_NAMES, flat_native_vcx_vars_copy_by_names);
        flat_native_plugin_register(FLAT_NATIVE_VCX_CALL_INSTR, flat_native_vcx_call_instr);
        flat_native_plugin_register(FLAT_NATIVE_VCX_DSCHEMA_ALLOW, flat_native_vcx_dschema_allow);
        flat_native_plugin_register(FLAT_NATIVE_VCX_DSCHEMA_LIST, flat_native_vcx_dschema_list);
        flat_native_plugin_register(FLAT_NATIVE_VCX_BIND_CALL_PARAMS, flat_native_vcx_bind_call_params);
        flat_native_plugin_register(FLAT_NATIVE_VCX_COPY_CALL_RETURN, flat_native_vcx_copy_call_return);
        g_loaded_vcx = 1;
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_EXECUTOR) == 0) {
        if (g_loaded_executor) {
            return 0;
        }
        register_embedded_executor();
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_CSV) == 0) {
        if (g_loaded_csv) {
            return 0;
        }
        flat_native_plugin_register(FLAT_NATIVE_CSV_READER, flat_native_csv_reader);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITER, flat_native_csv_writer);
        flat_native_plugin_register(FLAT_NATIVE_CSV_CLOSE, flat_native_csv_close);
        flat_native_plugin_register(FLAT_NATIVE_CSV_RESET, flat_native_csv_reset);
        flat_native_plugin_register(FLAT_NATIVE_CSV_ISEOF, flat_native_csv_is_eof);
        flat_native_plugin_register(FLAT_NATIVE_CSV_ROWS, flat_native_csv_rows);
        flat_native_plugin_register(FLAT_NATIVE_CSV_COLS, flat_native_csv_cols);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_ROW, flat_native_csv_get_row);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_COL, flat_native_csv_get_col);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_ROW, flat_native_csv_set_row);
        flat_native_plugin_register(FLAT_NATIVE_CSV_NEXT, flat_native_csv_next);
        flat_native_plugin_register(FLAT_NATIVE_CSV_NEXT_CELLS, flat_native_csv_next_cells);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_SEPARATOR, flat_native_csv_set_separator);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_LINE_ENDINGS,
                                    flat_native_csv_set_line_endings);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_ENCODING, flat_native_csv_set_encoding);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_QUOTE, flat_native_csv_set_quote);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITE_ROWS, flat_native_csv_write_rows);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITE_COLS, flat_native_csv_write_cols);
        flat_native_plugin_register(FLAT_NATIVE_CSV_FLUSH, flat_native_csv_flush);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_CELLS, flat_native_csv_get_cells);
        flat_native_plugin_register(FLAT_NATIVE_CSV_VIEW, flat_native_csv_view);
        flat_native_plugin_register(FLAT_NATIVE_CSV_CLOSE_VIEW, flat_native_csv_close_view);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_CELL, flat_native_csv_set_cell);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_CELL, flat_native_csv_get_cell);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_VIEW_ROW, flat_native_csv_get_view_row);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITE_ROW, flat_native_csv_write_view_row);
        flat_native_plugin_register(FLAT_NATIVE_CSV_SET_OBJ_HEADERS, flat_native_csv_set_obj_headers);
        flat_native_plugin_register(FLAT_NATIVE_CSV_NEXT_RECORD, flat_native_csv_next_record);
        flat_native_plugin_register(FLAT_NATIVE_CSV_GET_COLLECTION, flat_native_csv_get_collection);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITE_RECORDS, flat_native_csv_write_records);
        flat_native_plugin_register(FLAT_NATIVE_CSV_WRITE_COLLECTION, flat_native_csv_write_collection);
        g_loaded_csv = 1;
        return 0;
    }
    snprintf(err, err_size, "optional native module not available: \"%s\"", mod);
    return -1;
}
#endif

static int try_dlopen_path(const char *path, const char *module, char *err, size_t err_size) {
#ifdef FLAT_HAVE_DLOPEN
    void *h;
    FlatNativePluginInitFn init;
    FlatNativePluginCapabilityFn capability_fn;
    FlatNativeThreadCapability capability = FLAT_NATIVE_THREAD_CAP_UNSUPPORTED;
    if (!path || !path[0]) {
        return -1;
    }
    h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        snprintf(err, err_size, "dlopen %s: %s", path, dlerror());
        return -1;
    }
    init = (FlatNativePluginInitFn)dlsym(h, FLAT_NATIVE_PLUGIN_INIT_SYMBOL);
    if (!init) {
        snprintf(err, err_size, "dlsym %s: %s", FLAT_NATIVE_PLUGIN_INIT_SYMBOL, dlerror());
        dlclose(h);
        return -1;
    }
    plugin_staging_begin();
    if (init(flat_native_plugin_register) != 0) {
        plugin_staging_end(0);
        snprintf(err, err_size, "plugin init failed: %s", path);
        dlclose(h);
        return -1;
    }
    plugin_staging_end(1);
    capability_fn = (FlatNativePluginCapabilityFn)dlsym(h, FLAT_NATIVE_PLUGIN_CAPABILITY_SYMBOL);
    if (capability_fn) {
        capability = capability_fn();
        if (capability < FLAT_NATIVE_THREAD_CAP_THREAD_SAFE ||
            capability > FLAT_NATIVE_THREAD_CAP_PENDING) {
            capability = FLAT_NATIVE_THREAD_CAP_UNSUPPORTED;
        }
    }
    /* A legacy plugin without explicit metadata is unsupported in worker mode. */
    if (flat_native_module_set_thread_capability(module, capability) != 0) {
        snprintf(err, err_size, "cannot publish thread capability for plugin module: %s", module);
        /* Keep the loaded module resident: its handlers are already published. */
        (void)h;
        return -1;
    }
    /* Keep a successful module resident for the process lifetime. */
    (void)h;
    return 0;
#else
    (void)path;
    (void)module;
    snprintf(err, err_size, "optional native plugins require dlopen (not built on this OS)");
    return -1;
#endif
}

static int load_module_plugin(const char *mod, char *err, size_t err_size) {
    char base[128];
    char path[640];
    const char *env;

    /* Keep the most recent dlopen/dlsym failure for diagnostics. */
    if (err && err_size) err[0] = '\0';

#if defined(FLAT_WASM_BUILD)
    return load_module_plugin_static(mod, err, err_size);
#endif

    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_TRIG) == 0 && g_loaded_math_trig) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_STATS) == 0 && g_loaded_math_stats) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_MDIM) == 0 && g_loaded_math_mdim) {
        return 0;
    }
#if FLAT_WITH_MATH_GPU
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_GPU) == 0 && g_loaded_math_gpu) {
        return 0;
    }
#endif
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH) == 0 && g_loaded_math) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_LIST) == 0 && g_loaded_list) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_OBJ) == 0 && g_loaded_obj) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_VCX) == 0 && g_loaded_vcx) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_EXECUTOR) == 0 && g_loaded_executor) {
        return 0;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_CSV) == 0 && g_loaded_csv) {
        return 0;
    }

    module_to_so_basename(mod, base, sizeof base);
    if (!base[0]) {
        snprintf(err, err_size, "invalid module name for plugin");
        return -1;
    }

    /* Snapshot process plugin search configuration on first lazy load. The
       host must set FLAT_NATIVE_PATH before the first optional plugin load. */
    if (!g_native_path_initialized) {
        env = getenv("FLAT_NATIVE_PATH");
        snprintf(g_native_path, sizeof g_native_path, "%s", env ? env : "");
        g_native_path_initialized = 1;
    }
    env = g_native_path;
    if (env[0]) {
        char buf[512];
        size_t k;
        snprintf(buf, sizeof buf, "%s", env);
        for (k = 0; buf[k]; k++) {
            size_t start = k;
            while (buf[k] && buf[k] != ':') {
                k++;
            }
            if (k > start) {
                char dir[512];
                snprintf(dir, sizeof dir, "%.*s", (int)(k - start), buf + start);
                snprintf(path, sizeof path, "%s/%s", dir, base);
                if (try_dlopen_path(path, mod, err, err_size) == 0) {
                    goto ok;
                }
            }
            if (buf[k] == ':') {
                continue;
            }
            break;
        }
    }

    if (g_search_dir[0]) {
        snprintf(path, sizeof path, "%s/%s", g_search_dir, base);
        if (try_dlopen_path(path, mod, err, err_size) == 0) {
            goto ok;
        }
    }

    snprintf(path, sizeof path, "bin/%s", base);
    if (try_dlopen_path(path, mod, err, err_size) == 0) {
        goto ok;
    }

#if !defined(FLAT_HAVE_DLOPEN)
    return load_module_plugin_static(mod, err, err_size);
#else

    if (!err || !err_size || !err[0]) {
        snprintf(err, err_size, "optional native plugin not found for \"%s\" (tried FLAT_NATIVE_PATH, "
                               "VM dir, bin/)",
                 mod);
    }
    return -1;
#endif

ok:
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_TRIG) == 0) {
        g_loaded_math_trig = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_STATS) == 0) {
        g_loaded_math_stats = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_MDIM) == 0) {
        g_loaded_math_mdim = 1;
    }
#if FLAT_WITH_MATH_GPU
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH_GPU) == 0) {
        g_loaded_math_gpu = 1;
    }
#endif
    if (strcmp(mod, FLAT_NATIVE_MODULE_MATH) == 0) {
        g_loaded_math = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_LIST) == 0) {
        g_loaded_list = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_OBJ) == 0) {
        g_loaded_obj = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_VCX) == 0) {
        g_loaded_vcx = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_EXECUTOR) == 0) {
        g_loaded_executor = 1;
    }
    if (strcmp(mod, FLAT_NATIVE_MODULE_CSV) == 0) {
        g_loaded_csv = 1;
    }
    return 0;
}

static void flat_native_runtime_init_locked(void) {
    if (g_registry_initialized) {
        return;
    }
    g_registry_initialized = 1;
    g_registering_embedded = 1;
    register_embedded_mem();
#if !defined(_WIN32) && !defined(FLAT_WASM_BUILD)
    register_embedded_proc();
#endif
    register_embedded_file();
    register_embedded_date();
    register_embedded_clock();
    register_embedded_tcp_sockets();
#if FLAT_WITH_HTTP
    register_embedded_http();
#endif
#if FLAT_WITH_DOM
    register_embedded_dom();
#endif
#if FLAT_WITH_ENV
    register_embedded_env();
#endif
#if FLAT_WITH_PATH
    register_embedded_path();
#endif
#if FLAT_WITH_FS
    register_embedded_fs();
#endif
#if FLAT_WITH_ENC
    register_embedded_enc();
#endif
#if FLAT_WITH_RE
    register_embedded_re();
#endif
#if FLAT_WITH_HASH
    register_embedded_hash();
#endif
#if FLAT_WITH_JWT
    register_embedded_jwt();
#endif
#if FLAT_WITH_BYTES
    register_embedded_bytes();
#endif
    register_embedded_vcx();
    register_embedded_executor();
#if FLAT_WITH_UIBASH
    register_embedded_uibash();
#endif
    register_embedded_str_extras();
    g_registering_embedded = 0;
}

void flat_native_runtime_init(void) {
    runtime_lock();
    flat_native_runtime_init_locked();
    runtime_unlock();
}

void flat_native_runtime_set_search_dir(const char *dir) {
    runtime_lock();
    if (flat_native_module_capabilities_is_frozen()) {
        runtime_unlock();
        return;
    }
    if (!dir) {
        g_search_dir[0] = '\0';
    } else {
        snprintf(g_search_dir, sizeof g_search_dir, "%s", dir);
    }
    runtime_unlock();
}

void flat_native_runtime_set_search_dir_from_argv0(const char *argv0) {
    char path[512];
    char *slash;
    if (!argv0) {
        return;
    }
    snprintf(path, sizeof path, "%s", argv0);
    slash = strrchr(path, '/');
    if (!slash) {
        slash = strrchr(path, '\\');
    }
    if (slash) {
        *slash = '\0';
        flat_native_runtime_set_search_dir(path);
    }
}

void flat_native_plugin_register(uint16_t id, int (*handler)(FlatNativeCtx *)) {
    if (id >= FLAT_NATIVE_COUNT || !handler) {
        return;
    }
    if (g_plugin_staging) {
        g_plugin_staged_handlers[id] = handler;
        g_plugin_staged_set[id] = 1;
        return;
    }
    registry_lock();
    g_handlers[id] = handler;
    g_embedded_handlers[id] = g_registering_embedded ? 1 : 0;
    registry_unlock();
}

int flat_native_runtime_prepare(const FlatNativeRuntimeContext *runtime, uint16_t native_id,
                                char *err, size_t err_size) {
    char mod[FGIR_NATIVE_MODULE_LEN];
    int result = -1;

    if (err && err_size) {
        err[0] = '\0';
    }
    if (native_id >= FLAT_NATIVE_COUNT) {
        if (err && err_size) snprintf(err, err_size, "unknown native id %u", (unsigned)native_id);
        return -1;
    }

    runtime_lock();
    flat_native_runtime_init_locked();
    if (!flat_native_is_optional_id(native_id)) {
        result = 0;
        goto done;
    }
    if (registry_get_handler(native_id) && registry_is_embedded(native_id)) {
        /* Core handlers are part of the VM runtime, not optional plugins. */
        result = 0;
        goto done;
    }
    if (flat_native_module_for_id(native_id, mod, sizeof mod) != 0) {
        if (err && err_size) snprintf(err, err_size, "unknown native id %u", (unsigned)native_id);
        goto done;
    }
    if (!flat_native_mod_is_built(mod)) {
        if (err && err_size) snprintf(err, err_size, "module %s not built into this toolchain", mod);
        goto done;
    }
    /* Authorization is per VM, even if the process has loaded the module. */
    if (!flat_native_runtime_manifest_has_module(runtime, mod)) {
        if (err && err_size) snprintf(err, err_size, "native %s not declared in program manifest", mod);
        goto done;
    }
    if (!registry_get_handler(native_id)) {
        if (flat_native_module_capabilities_is_frozen()) {
            if (err && err_size) snprintf(err, err_size,
                                          "native plugin module %s was not loaded before worker capability freeze",
                                          mod);
            goto done;
        }
        if (load_module_plugin(mod, err, err_size) != 0) {
            goto done;
        }
    }
    if (!registry_get_handler(native_id)) {
        if (err && err_size) snprintf(err, err_size, "optional native handler missing for id %u",
                                      (unsigned)native_id);
        goto done;
    }
    result = 0;

done:
    runtime_unlock();
    return result;
}

int flat_native_runtime_freeze_worker_capabilities(void) {
    runtime_lock();
    flat_native_runtime_init_locked();
    flat_native_module_capabilities_freeze();
    runtime_unlock();
    return 0;
}

int flat_native_runtime_worker_policy(const FlatNativeRuntimeContext *runtime,
                                      uint16_t native_id,
                                      FlatNativeThreadCapability *policy_out,
                                      char *err, size_t err_size) {
    char module[FGIR_NATIVE_MODULE_LEN];
    FlatNativeThreadCapability policy;

    if (policy_out) *policy_out = FLAT_NATIVE_THREAD_CAP_UNSUPPORTED;
    if (!policy_out) {
        if (err && err_size) snprintf(err, err_size, "missing worker policy output");
        return -1;
    }
    if (flat_native_runtime_prepare(runtime, native_id, err, err_size) != 0) return -1;
    if (flat_native_module_for_id(native_id, module, sizeof module) != 0) {
        if (err && err_size) snprintf(err, err_size, "unknown native module for id %u",
                                      (unsigned)native_id);
        return -1;
    }
    policy = flat_native_module_worker_policy(module);
    if (policy != FLAT_NATIVE_THREAD_CAP_THREAD_SAFE &&
        policy != FLAT_NATIVE_THREAD_CAP_SERIALIZED) {
        if (err && err_size) snprintf(err, err_size,
                                      "native module %s is not permitted in worker mode", module);
        return -1;
    }
    *policy_out = policy;
    return 0;
}

int flat_native_invoke_optional(uint16_t id, FlatNativeCtx *ctx) {
    char err[256];
    int (*handler)(FlatNativeCtx *);
    if (!ctx) {
        fprintf(stderr, "flvm: invalid native context\n");
        return -1;
    }
    if (flat_native_runtime_prepare(ctx->native_runtime, id, err, sizeof err) != 0) {
        fprintf(stderr, "flvm: %s\n", err[0] ? err : "native preparation failed");
        return -1;
    }
    handler = registry_get_handler(id);
    if (!handler) {
        fprintf(stderr, "flvm: optional native handler missing for id %u\n", (unsigned)id);
        return -1;
    }
    /* Never hold registry/lifecycle locks while running user native code. */
    return handler(ctx);
}
