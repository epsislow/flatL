#include "flat_native.h"
#include "flat_native_plugin.h"

/* The math_gpu module is introduced as a separate native plugin first.
 * Native operations are registered by the follow-up calc_list integration. */
int flat_native_plugin_init(FlatNativePluginRegisterFn reg) {
    return reg ? 0 : -1;
}

FlatNativeThreadCapability flat_native_plugin_thread_capability(void) {
    return FLAT_NATIVE_THREAD_CAP_THREAD_SAFE;
}
