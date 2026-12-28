#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_plugin.h"

int flat_native_plugin_init(FlatNativePluginRegisterFn reg) {
    if (!reg) {
        return -1;
    }
    reg(FLAT_NATIVE_LIST_EMPTY, flat_native_list_empty);
    reg(FLAT_NATIVE_LIST_PACK, flat_native_list_pack);
    reg(FLAT_NATIVE_LIST_PUSH, flat_native_list_push);
    reg(FLAT_NATIVE_LIST_GET, flat_native_list_get);
    reg(FLAT_NATIVE_LIST_LEN, flat_native_list_len);
    reg(FLAT_NATIVE_LIST_PREPEND, flat_native_list_prepend);
    reg(FLAT_NATIVE_LIST_INSERT, flat_native_list_insert);
    reg(FLAT_NATIVE_LIST_SET, flat_native_list_set);
    reg(FLAT_NATIVE_LIST_INDEX_OF, flat_native_list_index_of);
    reg(FLAT_NATIVE_LIST_CONTAINS, flat_native_list_contains);
    reg(FLAT_NATIVE_LIST_REMOVE_AT, flat_native_list_remove_at);
    reg(FLAT_NATIVE_LIST_SLICE, flat_native_list_slice);
    reg(FLAT_NATIVE_LIST_SPLICE, flat_native_list_splice);
    reg(FLAT_NATIVE_LIST_RANGE, flat_native_list_range);
    reg(FLAT_NATIVE_LIST_REPEAT, flat_native_list_repeat);
    reg(FLAT_NATIVE_LIST_IS_RECT, flat_native_list_is_rect);
    reg(FLAT_NATIVE_LIST_DIMS, flat_native_list_dims);
    reg(FLAT_NATIVE_LIST_RANK, flat_native_list_rank);
    reg(FLAT_NATIVE_LIST_IS_MATRIX, flat_native_list_is_matrix);
    reg(FLAT_NATIVE_LIST_IS_VECTOR, flat_native_list_is_vector);
    reg(FLAT_NATIVE_LIST_VALUES_TO, flat_native_list_values_to);
    reg(FLAT_NATIVE_LIST_SORT, flat_native_list_sort);
    reg(FLAT_NATIVE_LIST_SORT_MULTI, flat_native_list_sort_multi);
    reg(FLAT_NATIVE_LIST_SORT_ROWS, flat_native_list_sort_rows);
    return 0;
}

/* All mutable execution state is supplied by the calling VM context. */
FlatNativeThreadCapability flat_native_plugin_thread_capability(void) {
    return FLAT_NATIVE_THREAD_CAP_THREAD_SAFE;
}
