#include "flat_native.h"
#include "flat_native_mod.h"
#include "flat_native_plugin.h"

int flat_native_plugin_init(FlatNativePluginRegisterFn reg) {
    if (!reg) return -1;
    reg(FLAT_NATIVE_MATH_GPU_CALC_LIST, flat_native_math_gpu_calc_list);
    reg(FLAT_NATIVE_MATH_GPU_CALC, flat_native_math_gpu_calc);
    return 0;
}

FlatNativeThreadCapability flat_native_plugin_thread_capability(void) {
    return FLAT_NATIVE_THREAD_CAP_THREAD_SAFE;
}
