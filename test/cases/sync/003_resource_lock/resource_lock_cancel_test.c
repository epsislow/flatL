#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 10000
#define WORKERS 4

static void pause_one_ms(void) {
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
}

static void cleanup(FlatRuntime *runtime, int joined) {
    size_t i;
    if (!runtime) return;
    (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (!joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    for (i = 1; i <= 4; ++i) (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
    (void)flat_runtime_destroy(runtime);
}

static int run_cancel_case(const FlatBytecode *bc, int cancel_owner) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    int cancel_sent = 0, joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING) {
            FlatTaskId target = cancel_owner ? 1 : 2;
            if (flat_runtime_task_cancel_request(runtime, target) != 0) goto done;
            cancel_sent = 1;
            break;
        }
        if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, 1) == FLAT_TASK_COMPLETED) break;
        pause_one_ms();
    }
    if (!cancel_sent) {
        fprintf(stderr, "resource-lock cancellation waiter did not block (owner=%d)\n", cancel_owner);
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        FlatTaskState root_state = flat_runtime_task_state(runtime, 1);
        FlatTaskState waiter_state = flat_runtime_task_state(runtime, 2);
        if (cancel_owner) {
            if (root_state == FLAT_TASK_CANCELLED && waiter_state == FLAT_TASK_COMPLETED) break;
        } else {
            if (root_state == FLAT_TASK_COMPLETED && waiter_state == FLAT_TASK_CANCELLED) break;
        }
        pause_one_ms();
    }
    if ((cancel_owner && (flat_runtime_task_state(runtime, 1) != FLAT_TASK_CANCELLED ||
                          flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED)) ||
        (!cancel_owner && (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
                           flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED))) {
        fprintf(stderr, "resource-lock cancellation states mismatch owner=%d root=%d waiter=%d\n",
                cancel_owner, (int)flat_runtime_task_state(runtime, 1),
                (int)flat_runtime_task_state(runtime, 2));
        goto done;
    }
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    joined = 1;
    rc = 0;
done:
    cleanup(runtime, joined);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode waiter, owner;
    int rc = 0;
    memset(&waiter, 0, sizeof waiter);
    memset(&owner, 0, sizeof owner);
    if (argc != 3 || flat_fb_load_file(argv[1], &waiter) != 0 ||
        flat_fb_load_file(argv[2], &owner) != 0) return 2;
    if (run_cancel_case(&waiter, 0) != 0 || run_cancel_case(&owner, 1) != 0) rc = 1;
    flat_fb_free(&owner);
    flat_fb_free(&waiter);
    if (rc == 0) puts("runtime-resource-lock-cancel-ok waiter=removed owner=release-handoff");
    return rc;
}
