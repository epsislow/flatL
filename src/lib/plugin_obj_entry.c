#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_plugin.h"

int flat_native_plugin_init(FlatNativePluginRegisterFn reg) {
    if (!reg) {
        return -1;
    }
    reg(FLAT_NATIVE_OBJ_EMPTY, flat_native_obj_empty);
    reg(FLAT_NATIVE_OBJ_GET, flat_native_obj_get);
    reg(FLAT_NATIVE_OBJ_SET, flat_native_obj_set);
    reg(FLAT_NATIVE_OBJ_HAS, flat_native_obj_has);
    reg(FLAT_NATIVE_OBJ_LEN, flat_native_obj_len);
    reg(FLAT_NATIVE_OBJ_REMOVE, flat_native_obj_remove);
    reg(FLAT_NATIVE_OBJ_KEYS, flat_native_obj_keys);
    reg(FLAT_NATIVE_OBJ_VALUES, flat_native_obj_values);
    reg(FLAT_NATIVE_OBJ_SET2, flat_native_obj_set2);
    reg(FLAT_NATIVE_OBJ_FROM_KVS, flat_native_obj_from_kvs);
    return 0;
}

/* All mutable execution state is supplied by the calling VM context. */
FlatNativeThreadCapability flat_native_plugin_thread_capability(void) {
    return FLAT_NATIVE_THREAD_CAP_THREAD_SAFE;
}
