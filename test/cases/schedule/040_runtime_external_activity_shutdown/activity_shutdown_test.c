#include "flat_runtime.h"
#include <stdio.h>

int main(void) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    uint64_t lease = 0, rejected_lease = 0;
    if (!runtime || flat_runtime_activity_acquire(runtime, &lease) != 0 ||
        lease == 0) return 1;

    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0 ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_DRAINING ||
        flat_runtime_activity_acquire(runtime, &rejected_lease) == 0 ||
        flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_BLOCKED ||
        flat_runtime_destroy(runtime) == 0) return 2;

    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0 ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_CANCELLING ||
        flat_runtime_activity_acquire(runtime, &rejected_lease) == 0 ||
        flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_IN_PROGRESS ||
        flat_runtime_destroy(runtime) == 0) return 3;

    if (flat_runtime_activity_release(runtime, lease) != 0 ||
        flat_runtime_activity_pending(runtime) != 0 ||
        flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_STOPPED) return 4;

    if (flat_runtime_destroy(runtime) != 0) return 5;
    puts("runtime-activity-shutdown-ok coordinator=tracked drain=wait cancel=wait admission=closed destroy=guarded");
    return 0;
}
