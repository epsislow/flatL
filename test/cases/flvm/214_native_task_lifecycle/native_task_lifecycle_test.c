#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_task.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root_id = 0;
    uint64_t turns = 0;
    int rc = 0;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root_id) != 0 ||
        flat_runtime_task_start(runtime, root_id) != 0) { rc = 3; goto done; }
    if (flat_runtime_schedule(runtime, 64, 0, &turns) != 0 || turns == 0) { rc = 4; goto done; }
    if (flat_runtime_task_state(runtime, root_id) != FLAT_TASK_COMPLETED) { rc = 5; goto done; }
    if (flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED) rc = 6;
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_STOPPED) rc = 7;
    if (!rc && flat_runtime_task_destroy(runtime, root_id) != 0) rc = 8;
    if (!rc && flat_runtime_task_destroy(runtime, 2) != 0) rc = 8;
done:
    if (runtime) {
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_STOPPED) {
            (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            (void)flat_runtime_schedule(runtime, 64, 0, &turns);
        }
        if (root_id && flat_runtime_task_state(runtime, root_id) >= 0)
            (void)flat_runtime_task_destroy(runtime, root_id);
        if (flat_runtime_task_state(runtime, 2) >= 0) (void)flat_runtime_task_destroy(runtime, 2);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 9;
    }
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "native task lifecycle failed: %d\n", rc); return rc; }
    puts("native-task-lifecycle-ok");
    return 0;
}
