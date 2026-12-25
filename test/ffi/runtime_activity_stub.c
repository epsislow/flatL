/* Standalone FFI runtime tests initialize without an owning FlatRuntime.
 * These fail-closed stubs satisfy the optional runtime adapter symbols; a
 * non-NULL owner is not used by this test executable. */
#include "flat_runtime.h"

int flat_runtime_activity_acquire(FlatRuntime *runtime, uint64_t *out_id) {
    (void)runtime;
    if (out_id) *out_id = 0;
    return -1;
}

int flat_runtime_activity_release(FlatRuntime *runtime, uint64_t id) {
    (void)runtime;
    (void)id;
    return -1;
}
