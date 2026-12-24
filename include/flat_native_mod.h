#ifndef FLAT_NATIVE_MOD_H
#define FLAT_NATIVE_MOD_H

#include "flat_native.h"
#include "flat_task_native.h"

int flat_native_panic_is_ext(FlatNativeCtx *ctx);
int flat_native_panic_ext_error(FlatNativeCtx *ctx);
int flat_native_panic_ext_err_code(FlatNativeCtx *ctx);
int flat_native_panic_ext_err_code2(FlatNativeCtx *ctx);
int flat_native_panic_ext_err_source(FlatNativeCtx *ctx);

int flat_native_guard_truly(FlatNativeCtx *ctx);
int flat_native_guard_falsely(FlatNativeCtx *ctx);

int flat_native_io_outln(FlatNativeCtx *ctx);
int flat_native_io_out(FlatNativeCtx *ctx);
int flat_native_io_outvar(FlatNativeCtx *ctx);
int flat_native_io_in(FlatNativeCtx *ctx);
int flat_native_io_inln(FlatNativeCtx *ctx);
int flat_native_io_in_num(FlatNativeCtx *ctx);
int flat_native_io_in_bool(FlatNativeCtx *ctx);
int flat_native_io_in_list(FlatNativeCtx *ctx);
int flat_native_io_in_object(FlatNativeCtx *ctx);
int flat_native_io_in_bools(FlatNativeCtx *ctx);
int flat_native_io_docs(FlatNativeCtx *ctx);
int flat_native_io_ctxin(FlatNativeCtx *ctx);
int flat_native_io_ctxout(FlatNativeCtx *ctx);
int flat_native_io_ctxerr(FlatNativeCtx *ctx);
int flat_native_io_outcls(FlatNativeCtx *ctx);
int flat_native_io_err(FlatNativeCtx *ctx);
int flat_native_io_errln(FlatNativeCtx *ctx);
int flat_native_str_to_num(FlatNativeCtx *ctx);
int flat_native_str_from_num(FlatNativeCtx *ctx);
int flat_native_str_to_bool(FlatNativeCtx *ctx);
int flat_native_str_len(FlatNativeCtx *ctx);
int flat_native_str_repeat(FlatNativeCtx *ctx);
int flat_native_str_concat(FlatNativeCtx *ctx);
int flat_native_str_slice(FlatNativeCtx *ctx);
int flat_native_str_index_of(FlatNativeCtx *ctx);
int flat_native_str_contains(FlatNativeCtx *ctx);
int flat_native_str_starts_with(FlatNativeCtx *ctx);
int flat_native_str_ends_with(FlatNativeCtx *ctx);
int flat_native_str_trim(FlatNativeCtx *ctx);
int flat_native_str_split(FlatNativeCtx *ctx);
int flat_native_str_join(FlatNativeCtx *ctx);
int flat_native_str_lower(FlatNativeCtx *ctx);
int flat_native_str_upper(FlatNativeCtx *ctx);
int flat_native_str_replace(FlatNativeCtx *ctx);
int flat_native_str_replace_all(FlatNativeCtx *ctx);
int flat_native_json_parse(FlatNativeCtx *ctx);
int flat_native_json_parse_list(FlatNativeCtx *ctx);
int flat_native_json_parse_object(FlatNativeCtx *ctx);
int flat_native_json_parse_bools(FlatNativeCtx *ctx);
int flat_native_json_stringify(FlatNativeCtx *ctx);
int flat_native_json_check(FlatNativeCtx *ctx);
int flat_native_json_find(FlatNativeCtx *ctx);
int flat_native_json_count(FlatNativeCtx *ctx);
void *flat_json_query_compile(const char *expression);
int flat_json_query_match(FlatNativeCtx *ctx, const void *plan,
                          const void *json, size_t json_len, int *out_match);
int flat_json_query_match_binary(FlatNativeCtx *ctx, const void *plan,
                                 const void *bytes, size_t length, int *out_match);
int flat_json_query_parse_value(const void *bytes, size_t len,
                                FlatStringPool *pool, FlatCollectionPool *coll,
                                FlatValue *out);
void flat_json_query_free(void *plan);
/* Read-only AST inspection for native query planners. Node kinds are stable
 * within this API: 1=AND, 2=OR, 3=NOT, 4=EXISTS, 5=CMP, others=opaque. */
size_t flat_json_query_node_count(const void *plan);
int flat_json_query_root_node(const void *plan);
int flat_json_query_node_info(const void *plan, size_t node,
                              int *kind, int *left, int *right);
int flat_json_query_index_hint_at_node(const void *plan, size_t node,
                                       char *path, size_t path_cap,
                                       int *value_type, char *string_value,
                                       size_t string_cap, size_t *string_len,
                                       double *number_value, int *bool_value);
/* Returns 1 for a safe equality predicate under AND-only ancestry, 0 when
 * the expression cannot be conservatively narrowed by a scalar path index. */
int flat_json_query_index_hint(const void *plan, char *path, size_t path_cap,
                               int *value_type, char *string_value,
                               size_t string_cap, size_t *string_len,
                               double *number_value, int *bool_value);
size_t flat_json_query_index_hint_count(const void *plan);
int flat_json_query_index_hint_at(const void *plan, size_t ordinal,
                                  char *path, size_t path_cap,
                                  int *value_type, char *string_value,
                                  size_t string_cap, size_t *string_len,
                                  double *number_value, int *bool_value);
size_t flat_json_query_index_union_branch_count(const void *plan);
size_t flat_json_query_index_union_hint_count(const void *plan, size_t branch);
int flat_json_query_index_union_hint_at(const void *plan, size_t branch, size_t ordinal,
                                        char *path, size_t path_cap,
                                        int *value_type, char *string_value,
                                        size_t string_cap, size_t *string_len,
                                        double *number_value, int *bool_value);

int flat_native_math_trig_sin(FlatNativeCtx *ctx);
int flat_native_math_trig_cos(FlatNativeCtx *ctx);
int flat_native_math_trig_tan(FlatNativeCtx *ctx);
int flat_native_math_trig_num_pi(FlatNativeCtx *ctx);
int flat_native_math_trig_num_tau(FlatNativeCtx *ctx);
int flat_native_math_trig_deg_to_rad(FlatNativeCtx *ctx);
int flat_native_math_trig_rad_to_deg(FlatNativeCtx *ctx);
int flat_native_math_trig_sin_deg(FlatNativeCtx *ctx);
int flat_native_math_trig_cos_deg(FlatNativeCtx *ctx);
int flat_native_math_trig_tan_deg(FlatNativeCtx *ctx);

int flat_native_math_stats_mean(FlatNativeCtx *ctx);
int flat_native_math_stats_median(FlatNativeCtx *ctx);
int flat_native_math_stats_var(FlatNativeCtx *ctx);
int flat_native_math_stats_stdev(FlatNativeCtx *ctx);

int flat_native_math_mdim_add(FlatNativeCtx *ctx);
int flat_native_math_mdim_subtract(FlatNativeCtx *ctx);
int flat_native_math_mdim_multiply(FlatNativeCtx *ctx);
int flat_native_math_mdim_divide(FlatNativeCtx *ctx);
int flat_native_math_mdim_sum(FlatNativeCtx *ctx);
int flat_native_math_mdim_min(FlatNativeCtx *ctx);
int flat_native_math_mdim_max(FlatNativeCtx *ctx);
int flat_native_math_mdim_avg(FlatNativeCtx *ctx);
int flat_native_math_mdim_dot(FlatNativeCtx *ctx);
int flat_native_math_mdim_transpose(FlatNativeCtx *ctx);
int flat_native_math_mdim_matmul(FlatNativeCtx *ctx);
int flat_native_math_mdim_reshape(FlatNativeCtx *ctx);
int flat_native_math_mdim_determinant(FlatNativeCtx *ctx);
int flat_native_math_mdim_inverse(FlatNativeCtx *ctx);

int flat_native_math_pow(FlatNativeCtx *ctx);
int flat_native_math_sqrt(FlatNativeCtx *ctx);
int flat_native_math_exp(FlatNativeCtx *ctx);
int flat_native_math_log(FlatNativeCtx *ctx);
int flat_native_math_log10(FlatNativeCtx *ctx);
int flat_native_math_floor(FlatNativeCtx *ctx);
int flat_native_math_ceil(FlatNativeCtx *ctx);
int flat_native_math_round(FlatNativeCtx *ctx);
int flat_native_math_mod(FlatNativeCtx *ctx);
int flat_native_math_floor_mod(FlatNativeCtx *ctx);
int flat_native_math_sum(FlatNativeCtx *ctx);
int flat_native_math_min(FlatNativeCtx *ctx);
int flat_native_math_max(FlatNativeCtx *ctx);
int flat_native_math_sum2(FlatNativeCtx *ctx);
int flat_native_math_min2(FlatNativeCtx *ctx);
int flat_native_math_max2(FlatNativeCtx *ctx);
int flat_native_math_num_pi(FlatNativeCtx *ctx);
int flat_native_math_num_tau(FlatNativeCtx *ctx);
int flat_native_math_num_e(FlatNativeCtx *ctx);
int flat_native_math_calc(FlatNativeCtx *ctx);
int flat_native_math_seed(FlatNativeCtx *ctx);
int flat_native_math_random(FlatNativeCtx *ctx);

int flat_native_list_empty(FlatNativeCtx *ctx);
int flat_native_list_pack(FlatNativeCtx *ctx);
int flat_native_list_push(FlatNativeCtx *ctx);
int flat_native_list_get(FlatNativeCtx *ctx);
int flat_native_list_len(FlatNativeCtx *ctx);
int flat_native_list_prepend(FlatNativeCtx *ctx);
int flat_native_list_insert(FlatNativeCtx *ctx);
int flat_native_list_set(FlatNativeCtx *ctx);
int flat_native_list_index_of(FlatNativeCtx *ctx);
int flat_native_list_contains(FlatNativeCtx *ctx);
int flat_native_list_remove_at(FlatNativeCtx *ctx);
int flat_native_list_slice(FlatNativeCtx *ctx);
int flat_native_list_splice(FlatNativeCtx *ctx);
int flat_native_list_range(FlatNativeCtx *ctx);
int flat_native_list_repeat(FlatNativeCtx *ctx);
int flat_native_list_is_rect(FlatNativeCtx *ctx);
int flat_native_list_dims(FlatNativeCtx *ctx);
int flat_native_list_rank(FlatNativeCtx *ctx);
int flat_native_list_is_matrix(FlatNativeCtx *ctx);
int flat_native_list_is_vector(FlatNativeCtx *ctx);
int flat_native_list_values_to(FlatNativeCtx *ctx);

int flat_native_obj_empty(FlatNativeCtx *ctx);
int flat_native_obj_get(FlatNativeCtx *ctx);
int flat_native_obj_set(FlatNativeCtx *ctx);
int flat_native_obj_has(FlatNativeCtx *ctx);
int flat_native_obj_len(FlatNativeCtx *ctx);
int flat_native_obj_remove(FlatNativeCtx *ctx);
int flat_native_obj_keys(FlatNativeCtx *ctx);
int flat_native_obj_values(FlatNativeCtx *ctx);
int flat_native_obj_set2(FlatNativeCtx *ctx);

int flat_native_mem_vars_max(FlatNativeCtx *ctx);
int flat_native_mem_vars_used(FlatNativeCtx *ctx);
int flat_native_mem_vars_avail(FlatNativeCtx *ctx);
int flat_native_mem_list_max(FlatNativeCtx *ctx);
int flat_native_mem_list_used(FlatNativeCtx *ctx);
int flat_native_mem_list_avail(FlatNativeCtx *ctx);
int flat_native_mem_object_max(FlatNativeCtx *ctx);
int flat_native_mem_object_used(FlatNativeCtx *ctx);
int flat_native_mem_object_avail(FlatNativeCtx *ctx);
int flat_native_mem_strref_max(FlatNativeCtx *ctx);
int flat_native_mem_strref_used(FlatNativeCtx *ctx);
int flat_native_mem_strref_avail(FlatNativeCtx *ctx);
int flat_native_mem_str_used(FlatNativeCtx *ctx);
int flat_native_mem_bool_used(FlatNativeCtx *ctx);
int flat_native_mem_num_used(FlatNativeCtx *ctx);
int flat_native_mem_null_used(FlatNativeCtx *ctx);
int flat_native_mem_ref_empty(FlatNativeCtx *ctx);
int flat_native_mem_ref_from(FlatNativeCtx *ctx);
int flat_native_mem_type_of(FlatNativeCtx *ctx);
int flat_native_mem_slot_type(FlatNativeCtx *ctx);
int flat_native_mem_slot_frozen(FlatNativeCtx *ctx);
int flat_native_mem_slot_const(FlatNativeCtx *ctx);
int flat_native_mem_info_res_id(FlatNativeCtx *ctx);

int flat_native_file_read_ctx(FlatNativeCtx *ctx);
int flat_native_file_create_ctx(FlatNativeCtx *ctx);
int flat_native_file_write_ctx(FlatNativeCtx *ctx);
int flat_native_file_append_ctx(FlatNativeCtx *ctx);
int flat_native_file_read_write_ctx(FlatNativeCtx *ctx);
int flat_native_file_readln(FlatNativeCtx *ctx);
int flat_native_file_read(FlatNativeCtx *ctx);
int flat_native_file_write(FlatNativeCtx *ctx);
int flat_native_file_writeln(FlatNativeCtx *ctx);
int flat_native_file_write_bytes(FlatNativeCtx *ctx);
int flat_native_file_flush(FlatNativeCtx *ctx);
int flat_native_file_pos(FlatNativeCtx *ctx);
int flat_native_file_size(FlatNativeCtx *ctx);
int flat_native_file_setpos(FlatNativeCtx *ctx);
int flat_native_file_setposrel(FlatNativeCtx *ctx);
int flat_native_file_iseof(FlatNativeCtx *ctx);
int flat_native_file_close(FlatNativeCtx *ctx);
int flat_native_file_truncate(FlatNativeCtx *ctx);
int flat_native_file_sep(FlatNativeCtx *ctx);

int flat_native_str_to_date(FlatNativeCtx *ctx);
int flat_native_str_to_time(FlatNativeCtx *ctx);
int flat_native_str_to_datetime(FlatNativeCtx *ctx);
int flat_native_date_format(FlatNativeCtx *ctx);
int flat_native_date_parse_auto(FlatNativeCtx *ctx);
int flat_native_date_parse(FlatNativeCtx *ctx);
int flat_native_date_now(FlatNativeCtx *ctx);
int flat_native_date_today(FlatNativeCtx *ctx);
int flat_native_date_add(FlatNativeCtx *ctx);
int flat_native_date_cmp(FlatNativeCtx *ctx);
int flat_native_date_to_seconds(FlatNativeCtx *ctx);
int flat_native_date_from_seconds(FlatNativeCtx *ctx);
int flat_native_date_to_ms(FlatNativeCtx *ctx);
int flat_native_date_from_ms(FlatNativeCtx *ctx);
int flat_native_date_time_to_sec(FlatNativeCtx *ctx);
int flat_native_date_sec_to_time(FlatNativeCtx *ctx);
int flat_native_date_run_offset(FlatNativeCtx *ctx);

int flat_native_clock_now(FlatNativeCtx *ctx);
int flat_native_clock_now_us(FlatNativeCtx *ctx);
int flat_native_clock_create(FlatNativeCtx *ctx);
int flat_native_clock_start(FlatNativeCtx *ctx);
int flat_native_clock_stop(FlatNativeCtx *ctx);
int flat_native_clock_reset(FlatNativeCtx *ctx);
int flat_native_clock_elapsed(FlatNativeCtx *ctx);
int flat_native_clock_running(FlatNativeCtx *ctx);
int flat_native_clock_lap(FlatNativeCtx *ctx);
int flat_native_clock_lap_count(FlatNativeCtx *ctx);
int flat_native_clock_lap_last(FlatNativeCtx *ctx);
int flat_native_clock_lap_get(FlatNativeCtx *ctx);
int flat_native_clock_lap_clear(FlatNativeCtx *ctx);
int flat_native_clock_close(FlatNativeCtx *ctx);

int flat_native_vcx_current(FlatNativeCtx *ctx);
int flat_native_vcx_isactive(FlatNativeCtx *ctx);
int flat_native_vcx_set(FlatNativeCtx *ctx);
int flat_native_vcx_create(FlatNativeCtx *ctx);
int flat_native_vcx_create_auto(FlatNativeCtx *ctx);
int flat_native_vcx_var(FlatNativeCtx *ctx);
int flat_native_vcx_has_var(FlatNativeCtx *ctx);
int flat_native_vcx_vars_copy(FlatNativeCtx *ctx);
int flat_native_vcx_vars_copy_like(FlatNativeCtx *ctx);
int flat_native_vcx_vars_used(FlatNativeCtx *ctx);
int flat_native_vcx_vars_avail(FlatNativeCtx *ctx);
int flat_native_vcx_vars_max(FlatNativeCtx *ctx);
int flat_native_vcx_destroy(FlatNativeCtx *ctx);
int flat_native_vcx_call_instr(FlatNativeCtx *ctx);
int flat_native_vcx_vars_copy_by_names(FlatNativeCtx *ctx);
int flat_native_vcx_bind_call_params(FlatNativeCtx *ctx);
int flat_native_vcx_copy_call_return(FlatNativeCtx *ctx);
int flat_native_vcx_dschema_allow(FlatNativeCtx *ctx);
int flat_native_vcx_dschema_list(FlatNativeCtx *ctx);

int flat_native_executor_unique_begin(FlatNativeCtx *ctx);
int flat_native_executor_unique_end(FlatNativeCtx *ctx);
int flat_native_executor_global_begin(FlatNativeCtx *ctx);
int flat_native_executor_global_end(FlatNativeCtx *ctx);

int flat_native_csv_reader(FlatNativeCtx *ctx);
int flat_native_csv_writer(FlatNativeCtx *ctx);
int flat_native_csv_close(FlatNativeCtx *ctx);
int flat_native_csv_reset(FlatNativeCtx *ctx);
int flat_native_csv_is_eof(FlatNativeCtx *ctx);
int flat_native_csv_rows(FlatNativeCtx *ctx);
int flat_native_csv_cols(FlatNativeCtx *ctx);
int flat_native_csv_get_row(FlatNativeCtx *ctx);
int flat_native_csv_get_col(FlatNativeCtx *ctx);
int flat_native_csv_set_row(FlatNativeCtx *ctx);
int flat_native_csv_next(FlatNativeCtx *ctx);
int flat_native_csv_next_cells(FlatNativeCtx *ctx);
int flat_native_csv_set_separator(FlatNativeCtx *ctx);
int flat_native_csv_set_line_endings(FlatNativeCtx *ctx);
int flat_native_csv_set_encoding(FlatNativeCtx *ctx);
int flat_native_csv_set_quote(FlatNativeCtx *ctx);
int flat_native_csv_write_rows(FlatNativeCtx *ctx);
int flat_native_csv_write_cols(FlatNativeCtx *ctx);
int flat_native_csv_write_records(FlatNativeCtx *ctx);
int flat_native_csv_write_collection(FlatNativeCtx *ctx);
int flat_native_csv_flush(FlatNativeCtx *ctx);
int flat_native_csv_get_cells(FlatNativeCtx *ctx);
int flat_native_csv_view(FlatNativeCtx *ctx);
int flat_native_csv_close_view(FlatNativeCtx *ctx);
int flat_native_csv_set_cell(FlatNativeCtx *ctx);
int flat_native_csv_write_view_row(FlatNativeCtx *ctx);
int flat_native_csv_get_cell(FlatNativeCtx *ctx);
int flat_native_csv_get_view_row(FlatNativeCtx *ctx);
int flat_native_csv_set_obj_headers(FlatNativeCtx *ctx);
int flat_native_csv_next_record(FlatNativeCtx *ctx);
int flat_native_csv_get_collection(FlatNativeCtx *ctx);

int flat_native_http_create(FlatNativeCtx *ctx);
int flat_native_http_header(FlatNativeCtx *ctx);
int flat_native_http_request_body(FlatNativeCtx *ctx);
int flat_native_http_response_body(FlatNativeCtx *ctx);
int flat_native_http_timeout(FlatNativeCtx *ctx);
int flat_native_http_send(FlatNativeCtx *ctx);
int flat_native_http_status(FlatNativeCtx *ctx);
int flat_native_http_error(FlatNativeCtx *ctx);
int flat_native_http_error_code(FlatNativeCtx *ctx);
int flat_native_http_close(FlatNativeCtx *ctx);
int flat_native_http_headers(FlatNativeCtx *ctx);
int flat_native_http_json(FlatNativeCtx *ctx);
int flat_native_http_response_headers(FlatNativeCtx *ctx);
int flat_native_http_max_body(FlatNativeCtx *ctx);
int flat_native_http_transport_ok(FlatNativeCtx *ctx);
int flat_native_http_status_ok(FlatNativeCtx *ctx);
int flat_native_http_request_info(FlatNativeCtx *ctx);
int flat_native_http_response_info(FlatNativeCtx *ctx);
int flat_native_http_max_redirects(FlatNativeCtx *ctx);
int flat_native_http_response_statuses(FlatNativeCtx *ctx);
int flat_native_http_bearer(FlatNativeCtx *ctx);
int flat_native_http_basic(FlatNativeCtx *ctx);
int flat_native_http_form(FlatNativeCtx *ctx);
int flat_native_http_add_part(FlatNativeCtx *ctx);
int flat_native_http_add_file_part(FlatNativeCtx *ctx);
int flat_native_http_remove_part(FlatNativeCtx *ctx);
int flat_native_http_reset_parts(FlatNativeCtx *ctx);
int flat_native_http_parts_load(FlatNativeCtx *ctx);
int flat_native_http_parts_max(FlatNativeCtx *ctx);
int flat_native_http_part_info(FlatNativeCtx *ctx);

int flat_native_env_has(FlatNativeCtx *ctx);
int flat_native_env_get(FlatNativeCtx *ctx);
int flat_native_env_argc(FlatNativeCtx *ctx);
int flat_native_env_args(FlatNativeCtx *ctx);

int flat_native_path_join(FlatNativeCtx *ctx);
int flat_native_path_base(FlatNativeCtx *ctx);
int flat_native_path_dir(FlatNativeCtx *ctx);
int flat_native_path_ext(FlatNativeCtx *ctx);
int flat_native_path_normalize(FlatNativeCtx *ctx);
int flat_native_path_is_abs(FlatNativeCtx *ctx);

int flat_native_fs_exists(FlatNativeCtx *ctx);
int flat_native_fs_is_file(FlatNativeCtx *ctx);
int flat_native_fs_is_dir(FlatNativeCtx *ctx);
int flat_native_fs_mkdir(FlatNativeCtx *ctx);
int flat_native_fs_list_dir(FlatNativeCtx *ctx);
int flat_native_fs_remove(FlatNativeCtx *ctx);

int flat_native_enc_encode(FlatNativeCtx *ctx);
int flat_native_enc_decode(FlatNativeCtx *ctx);

int flat_native_re_test(FlatNativeCtx *ctx);
int flat_native_re_match(FlatNativeCtx *ctx);
int flat_native_re_find(FlatNativeCtx *ctx);
int flat_native_re_replace(FlatNativeCtx *ctx);
int flat_native_re_split(FlatNativeCtx *ctx);

int flat_native_hash_digest(FlatNativeCtx *ctx);
int flat_native_hash_hmac(FlatNativeCtx *ctx);
int flat_native_hash_random_bytes(FlatNativeCtx *ctx);

int flat_native_jwt_sign(FlatNativeCtx *ctx);
int flat_native_jwt_verify(FlatNativeCtx *ctx);
int flat_native_jwt_decode(FlatNativeCtx *ctx);
int flat_native_jwt_header(FlatNativeCtx *ctx);
int flat_native_jwt_claims(FlatNativeCtx *ctx);

int flat_native_bytes_read(FlatNativeCtx *ctx);
int flat_native_bytes_write(FlatNativeCtx *ctx);
int flat_native_bytes_concat(FlatNativeCtx *ctx);
int flat_native_bytes_slice(FlatNativeCtx *ctx);
int flat_native_bytes_len(FlatNativeCtx *ctx);
int flat_native_bytes_writestr(FlatNativeCtx *ctx);

int flat_native_dom_parse_html(FlatNativeCtx *ctx);
int flat_native_dom_select(FlatNativeCtx *ctx);
int flat_native_dom_text(FlatNativeCtx *ctx);
int flat_native_dom_attr(FlatNativeCtx *ctx);
int flat_native_dom_form_fields(FlatNativeCtx *ctx);
int flat_native_dom_close(FlatNativeCtx *ctx);
int flat_native_dom_tag(FlatNativeCtx *ctx);
int flat_native_dom_has_attr(FlatNativeCtx *ctx);
int flat_native_dom_classes(FlatNativeCtx *ctx);
int flat_native_dom_has_class(FlatNativeCtx *ctx);
int flat_native_dom_parent(FlatNativeCtx *ctx);
int flat_native_dom_children(FlatNativeCtx *ctx);
int flat_native_dom_next(FlatNativeCtx *ctx);
int flat_native_dom_prev(FlatNativeCtx *ctx);
int flat_native_dom_closest(FlatNativeCtx *ctx);
int flat_native_dom_value(FlatNativeCtx *ctx);
int flat_native_dom_data(FlatNativeCtx *ctx);
int flat_native_dom_input_type(FlatNativeCtx *ctx);
int flat_native_dom_checked(FlatNativeCtx *ctx);
int flat_native_dom_disabled(FlatNativeCtx *ctx);
int flat_native_dom_required(FlatNativeCtx *ctx);
int flat_native_dom_options(FlatNativeCtx *ctx);
int flat_native_dom_selected_options(FlatNativeCtx *ctx);
int flat_native_dom_id(FlatNativeCtx *ctx);
int flat_native_dom_text_content(FlatNativeCtx *ctx);
int flat_native_dom_inner_text(FlatNativeCtx *ctx);
int flat_native_dom_html(FlatNativeCtx *ctx);
int flat_native_dom_outer_html(FlatNativeCtx *ctx);
int flat_native_dom_prop(FlatNativeCtx *ctx);
int flat_native_dom_create_frag(FlatNativeCtx *ctx);
int flat_native_dom_clone(FlatNativeCtx *ctx);
int flat_native_dom_create_element(FlatNativeCtx *ctx);
int flat_native_dom_create_text(FlatNativeCtx *ctx);
int flat_native_dom_append(FlatNativeCtx *ctx);
int flat_native_dom_prepend(FlatNativeCtx *ctx);
int flat_native_dom_insert_before(FlatNativeCtx *ctx);
int flat_native_dom_remove(FlatNativeCtx *ctx);
int flat_native_dom_clear(FlatNativeCtx *ctx);
int flat_native_dom_set_attr(FlatNativeCtx *ctx);
int flat_native_dom_remove_attr(FlatNativeCtx *ctx);
int flat_native_dom_set_data(FlatNativeCtx *ctx);
int flat_native_dom_set_prop(FlatNativeCtx *ctx);
int flat_native_dom_set_text(FlatNativeCtx *ctx);
int flat_native_dom_set_html(FlatNativeCtx *ctx);
int flat_native_dom_create_comment(FlatNativeCtx *ctx);
int flat_native_dom_replace(FlatNativeCtx *ctx);

int flat_native_uiweb_create(FlatNativeCtx *ctx);
int flat_native_uiweb_start(FlatNativeCtx *ctx);
int flat_native_uiweb_html(FlatNativeCtx *ctx);
int flat_native_uiweb_evaljs(FlatNativeCtx *ctx);
int flat_native_uiweb_close(FlatNativeCtx *ctx);
int flat_native_uiweb_stop(FlatNativeCtx *ctx);
int flat_native_uiweb_wait(FlatNativeCtx *ctx);
int flat_native_uiweb_state(FlatNativeCtx *ctx);
int flat_native_uiweb_title(FlatNativeCtx *ctx);

int flat_native_task_spawn(FlatNativeCtx *ctx);
int flat_native_task_spawn_ui(FlatNativeCtx *ctx);
int flat_native_task_wait(FlatNativeCtx *ctx);
int flat_native_task_sleep(FlatNativeCtx *ctx);
int flat_native_task_state(FlatNativeCtx *ctx);
int flat_native_task_result(FlatNativeCtx *ctx);
int flat_native_task_spawn_for(FlatNativeCtx *ctx);
int flat_native_task_spawn_for_mode(FlatNativeCtx *ctx);
int flat_native_task_spawn_for_limit(FlatNativeCtx *ctx);
int flat_native_task_wait_for_started(FlatNativeCtx *ctx);
int flat_native_task_wait_for_completed(FlatNativeCtx *ctx);
int flat_native_task_wait_for_all(FlatNativeCtx *ctx);
int flat_native_task_wait_for_idle(FlatNativeCtx *ctx);
int flat_native_task_stop_for(FlatNativeCtx *ctx);
int flat_native_task_cancel_for(FlatNativeCtx *ctx);
int flat_native_task_cancel(FlatNativeCtx *ctx);
int flat_native_task_shutdown(FlatNativeCtx *ctx);
int flat_native_task_create_topic(FlatNativeCtx *ctx);
int flat_native_task_create_event(FlatNativeCtx *ctx);
int flat_native_task_emit(FlatNativeCtx *ctx);
int flat_native_task_close_event(FlatNativeCtx *ctx);
int flat_native_task_close_topic(FlatNativeCtx *ctx);
int flat_native_channel_create(FlatNativeCtx *ctx);
int flat_native_channel_set(FlatNativeCtx *ctx);
int flat_native_channel_var(FlatNativeCtx *ctx);
int flat_native_channel_lock(FlatNativeCtx *ctx);
int flat_native_channel_unlock(FlatNativeCtx *ctx);
int flat_native_channel_revert(FlatNativeCtx *ctx);
int flat_native_channel_destroy(FlatNativeCtx *ctx);

#endif

int flat_native_sync_mx_create(FlatNativeCtx *ctx);
int flat_native_sync_mx_lock(FlatNativeCtx *ctx);
int flat_native_sync_mx_unlock(FlatNativeCtx *ctx);
int flat_native_sync_mx_close(FlatNativeCtx *ctx);
int flat_native_sync_mx_state(FlatNativeCtx *ctx);
int flat_native_sync_mx_recover(FlatNativeCtx *ctx);
int flat_native_sync_nl_lock(FlatNativeCtx *ctx);
int flat_native_sync_nl_try_lock(FlatNativeCtx *ctx);
int flat_native_sync_nl_unlock(FlatNativeCtx *ctx);
int flat_native_sync_rl_create(FlatNativeCtx *ctx);
int flat_native_sync_rl_lock(FlatNativeCtx *ctx);
int flat_native_sync_rl_try_lock(FlatNativeCtx *ctx);
int flat_native_sync_rl_unlock(FlatNativeCtx *ctx);
int flat_native_sync_rl_close(FlatNativeCtx *ctx);
int flat_native_sync_rl_is_locked(FlatNativeCtx *ctx);
int flat_native_sync_rl_has_lock(FlatNativeCtx *ctx);
int flat_native_sync_rw_create(FlatNativeCtx *ctx);
int flat_native_sync_rw_read_lock(FlatNativeCtx *ctx);
int flat_native_sync_rw_try_read_lock(FlatNativeCtx *ctx);
int flat_native_sync_rw_read_unlock(FlatNativeCtx *ctx);
int flat_native_sync_rw_write_lock(FlatNativeCtx *ctx);
int flat_native_sync_rw_try_write_lock(FlatNativeCtx *ctx);
int flat_native_sync_rw_write_unlock(FlatNativeCtx *ctx);
int flat_native_sync_rw_state(FlatNativeCtx *ctx);
int flat_native_sync_rw_recover(FlatNativeCtx *ctx);
int flat_native_sync_rw_close(FlatNativeCtx *ctx);
int flat_native_sync_wg_create(FlatNativeCtx *ctx);
int flat_native_sync_wg_add(FlatNativeCtx *ctx);
int flat_native_sync_wg_close(FlatNativeCtx *ctx);
int flat_native_sync_wg_wait(FlatNativeCtx *ctx);
int flat_native_sync_br_create(FlatNativeCtx *ctx);
int flat_native_sync_br_wait(FlatNativeCtx *ctx);
int flat_native_sync_br_gen(FlatNativeCtx *ctx);
int flat_native_sync_br_state(FlatNativeCtx *ctx);
int flat_native_sync_br_close(FlatNativeCtx *ctx);
int flat_native_sync_oc_create(FlatNativeCtx *ctx);
int flat_native_sync_oc_run(FlatNativeCtx *ctx);
int flat_native_sync_oc_close(FlatNativeCtx *ctx);
int flat_native_sync_at_create(FlatNativeCtx *ctx);
int flat_native_sync_at_load(FlatNativeCtx *ctx);
int flat_native_sync_at_store(FlatNativeCtx *ctx);
int flat_native_sync_at_add(FlatNativeCtx *ctx);
int flat_native_sync_at_swap(FlatNativeCtx *ctx);
int flat_native_sync_at_swap_if(FlatNativeCtx *ctx);
int flat_native_sync_at_close(FlatNativeCtx *ctx);

int flat_native_mq_create(FlatNativeCtx *ctx);
int flat_native_mq_try_send(FlatNativeCtx *ctx);
int flat_native_mq_send(FlatNativeCtx *ctx);
int flat_native_mq_count(FlatNativeCtx *ctx);
int flat_native_mq_drop(FlatNativeCtx *ctx);
int flat_native_mq_send_lock(FlatNativeCtx *ctx);
int flat_native_mq_send_unlock(FlatNativeCtx *ctx);
int flat_native_mq_close(FlatNativeCtx *ctx);
int flat_native_mq_try_receive(FlatNativeCtx *ctx);
int flat_native_mq_receive(FlatNativeCtx *ctx);
int flat_native_mq_receive_until(FlatNativeCtx *ctx);
int flat_native_mq_ack(FlatNativeCtx *ctx);
int flat_native_mq_nack(FlatNativeCtx *ctx);
int flat_native_mq_get_nrs(FlatNativeCtx *ctx);
int flat_native_mq_get_by_id(FlatNativeCtx *ctx);
int flat_native_mq_requeue(FlatNativeCtx *ctx);
int flat_native_mq_discard(FlatNativeCtx *ctx);
int flat_native_mq_set_retry_policy(FlatNativeCtx *ctx);
int flat_native_mq_set_dead_letter_queue(FlatNativeCtx *ctx);
int flat_native_mq_dead_letter(FlatNativeCtx *ctx);
int flat_native_mq_get_dlqs(FlatNativeCtx *ctx);
int flat_native_mq_get_dlq_by_id(FlatNativeCtx *ctx);
int flat_native_mq_requeue_from_dlq(FlatNativeCtx *ctx);
int flat_native_mq_discard_dlq(FlatNativeCtx *ctx);
int flat_native_mq_stats(FlatNativeCtx *ctx);
int flat_native_mq_consumer_stats(FlatNativeCtx *ctx);
int flat_native_mq_retry_stats(FlatNativeCtx *ctx);
int flat_native_mq_dlq_stats(FlatNativeCtx *ctx);

int flat_native_dbsl_open(FlatNativeCtx *ctx);
int flat_native_dbsl_close(FlatNativeCtx *ctx);
int flat_native_dbsl_exec(FlatNativeCtx *ctx);
int flat_native_dbsl_prepare(FlatNativeCtx *ctx);
int flat_native_dbsl_bind(FlatNativeCtx *ctx);
int flat_native_dbsl_step(FlatNativeCtx *ctx);
int flat_native_dbsl_column(FlatNativeCtx *ctx);
int flat_native_dbsl_finalize(FlatNativeCtx *ctx);
int flat_native_dbsl_column_count(FlatNativeCtx *ctx);
int flat_native_dbsl_column_name(FlatNativeCtx *ctx);
int flat_native_dbsl_column_names(FlatNativeCtx *ctx);
int flat_native_dbsl_row(FlatNativeCtx *ctx);
int flat_native_dbsl_row_obj(FlatNativeCtx *ctx);
int flat_native_dbsl_affected_rows(FlatNativeCtx *ctx);
int flat_native_dbsl_last_insert_id(FlatNativeCtx *ctx);
int flat_native_dbsl_binds(FlatNativeCtx *ctx);

int flat_native_dbmar_open(FlatNativeCtx *ctx);
int flat_native_dbmar_close(FlatNativeCtx *ctx);
int flat_native_dbmar_exec(FlatNativeCtx *ctx);
int flat_native_dbmar_prepare(FlatNativeCtx *ctx);
int flat_native_dbmar_bind(FlatNativeCtx *ctx);
int flat_native_dbmar_step(FlatNativeCtx *ctx);
int flat_native_dbmar_column(FlatNativeCtx *ctx);
int flat_native_dbmar_finalize(FlatNativeCtx *ctx);
int flat_native_dbmar_column_count(FlatNativeCtx *ctx);
int flat_native_dbmar_column_name(FlatNativeCtx *ctx);
int flat_native_dbmar_column_names(FlatNativeCtx *ctx);
int flat_native_dbmar_row(FlatNativeCtx *ctx);
int flat_native_dbmar_row_obj(FlatNativeCtx *ctx);
int flat_native_dbmar_affected_rows(FlatNativeCtx *ctx);
int flat_native_dbmar_last_insert_id(FlatNativeCtx *ctx);
int flat_native_dbmar_binds(FlatNativeCtx *ctx);

int flat_native_dblm_open(FlatNativeCtx *ctx);
int flat_native_dblm_close(FlatNativeCtx *ctx);
int flat_native_dblm_get(FlatNativeCtx *ctx);
int flat_native_dblm_get_path(FlatNativeCtx *ctx);
int flat_native_dblm_set_path(FlatNativeCtx *ctx);
int flat_native_dblm_del_path(FlatNativeCtx *ctx);
int flat_native_dblm_set(FlatNativeCtx *ctx);
int flat_native_dblm_set_val(FlatNativeCtx *ctx);
int flat_native_dblm_get_val(FlatNativeCtx *ctx);
int flat_native_dblm_set_path_val(FlatNativeCtx *ctx);
int flat_native_dblm_get_path_val(FlatNativeCtx *ctx);
int flat_native_dblm_del(FlatNativeCtx *ctx);
int flat_native_dblm_has(FlatNativeCtx *ctx);
int flat_native_dblm_sync(FlatNativeCtx *ctx);
int flat_native_dblm_storage_stats(FlatNativeCtx *ctx);
int flat_native_dblm_map_grow(FlatNativeCtx *ctx);
int flat_native_dblm_resize_state(FlatNativeCtx *ctx);
int flat_native_dblm_wait_resize(FlatNativeCtx *ctx);
int flat_native_dblm_count(FlatNativeCtx *ctx);
int flat_native_dblm_begin(FlatNativeCtx *ctx);
int flat_native_dblm_commit(FlatNativeCtx *ctx);
int flat_native_dblm_abort(FlatNativeCtx *ctx);
int flat_native_dblm_cursor(FlatNativeCtx *ctx);
int flat_native_dblm_cursor_close(FlatNativeCtx *ctx);
int flat_native_dblm_first(FlatNativeCtx *ctx);
int flat_native_dblm_last(FlatNativeCtx *ctx);
int flat_native_dblm_next(FlatNativeCtx *ctx);
int flat_native_dblm_prev(FlatNativeCtx *ctx);
int flat_native_dblm_seek(FlatNativeCtx *ctx);
int flat_native_dblm_cursor_key(FlatNativeCtx *ctx);
int flat_native_dblm_cursor_value(FlatNativeCtx *ctx);
int flat_native_dblm_find(FlatNativeCtx *ctx);
int flat_native_dblm_index_define(FlatNativeCtx *ctx);
int flat_native_dblm_index_build(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild_start(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild_step(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild_status(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild_stop(FlatNativeCtx *ctx);
int flat_native_dblm_index_rebuild_drop(FlatNativeCtx *ctx);
int flat_native_dblm_index_drop(FlatNativeCtx *ctx);
int flat_native_dblm_index_list(FlatNativeCtx *ctx);
int flat_native_dblm_index_lookup(FlatNativeCtx *ctx);
int flat_native_dblm_index_lookup_prefix(FlatNativeCtx *ctx);
int flat_native_dblm_index_lookup_range(FlatNativeCtx *ctx);
int flat_native_dblm_index_check(FlatNativeCtx *ctx);
int flat_native_dblm_explain(FlatNativeCtx *ctx);
int flat_native_dblm_explain_analyze(FlatNativeCtx *ctx);
int flat_native_dblm_del_where(FlatNativeCtx *ctx);
int flat_native_dblm_del_prefix_keys(FlatNativeCtx *ctx);
int flat_native_dblm_clear(FlatNativeCtx *ctx);
int flat_native_dblm_reset(FlatNativeCtx *ctx);
int flat_native_dblm_keytag_rebuild_start(FlatNativeCtx *ctx);
int flat_native_dblm_keytag_rebuild_step(FlatNativeCtx *ctx);
int flat_native_dblm_keytag_rebuild_status(FlatNativeCtx *ctx);
int flat_native_dblm_numeric_index_build(FlatNativeCtx *ctx);
int flat_native_dblm_numeric_index_build_step(FlatNativeCtx *ctx);
int flat_native_dblm_numeric_index_build_status(FlatNativeCtx *ctx);
int flat_native_dblm_keytag_stats(FlatNativeCtx *ctx);
int flat_native_dblm_keytag_prune(FlatNativeCtx *ctx);


int flat_native_ffi_open(FlatNativeCtx *ctx);
int flat_native_ffi_symbol(FlatNativeCtx *ctx);
int flat_native_ffi_signature(FlatNativeCtx *ctx);
int flat_native_ffi_start(FlatNativeCtx *ctx);
int flat_native_ffi_wait(FlatNativeCtx *ctx);
int flat_native_ffi_close(FlatNativeCtx *ctx);
int flat_native_ffi_close_symbol(FlatNativeCtx *ctx);
int flat_native_ffi_close_library(FlatNativeCtx *ctx);
int flat_native_ffi_close_signature(FlatNativeCtx *ctx);
int flat_native_ffi_exports(FlatNativeCtx *ctx);
int flat_native_ffi_symbol_info(FlatNativeCtx *ctx);
int flat_native_ffi_find(FlatNativeCtx *ctx);
int flat_native_ffi_has_symbol(FlatNativeCtx *ctx);
