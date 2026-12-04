#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 10000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int run_case(const char *path, int cancel_owner) {
    FlatBytecode bc; FlatRuntime *rt = NULL; FlatTaskId root = 0;
    size_t i; int started = 0, joined = 0, sent = 0, rc = -1;
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_file(path, &bc) != 0) return -1;
    rt = flat_runtime_create(NULL);
    if (!rt || flat_runtime_task_create(rt, &bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(rt, root) != 0 ||
        flat_runtime_workers_start(rt, WORKERS, 1) != 0) goto done;
    started = 1;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        FlatTaskState target_state = flat_runtime_task_state(rt, cancel_owner ? 3 : 2);
        if (target_state == FLAT_TASK_WAITING) {
            if (flat_runtime_task_cancel_request(rt, cancel_owner ? 2 : 2) != 0) goto done;
            sent = 1; break;
        }
        if (flat_runtime_task_state(rt, 1) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(rt, 1) == FLAT_TASK_CANCELLED) break;
        pause_ms();
    }
    if (!sent) {
        fprintf(stderr, "rwlock cancel target did not wait (owner=%d root=%d target=%d)\n",
                cancel_owner, (int)flat_runtime_task_state(rt, 1),
                (int)flat_runtime_task_state(rt, cancel_owner ? 3 : 2));
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i)
        pause_ms();
    if (flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "rwlock cancel root did not complete (owner=%d root=%d owner_state=%d waiter_state=%d)\n",
                cancel_owner, (int)flat_runtime_task_state(rt, 1),
                (int)flat_runtime_task_state(rt, 2), (int)flat_runtime_task_state(rt, 3));
        goto done;
    }
    if (cancel_owner) {
        if (flat_runtime_task_state(rt, 2) != FLAT_TASK_CANCELLED ||
            flat_runtime_task_state(rt, 3) != FLAT_TASK_COMPLETED) goto done;
    } else if (flat_runtime_task_state(rt, 2) != FLAT_TASK_CANCELLED) goto done;
    if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
    if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(rt) != 0) goto done;
    joined = 1; rc = 0;
done:
    if (rt) {
        if (started && !joined) {
            (void)flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
            if (flat_runtime_lifecycle(rt) == FLAT_RUNTIME_STOPPED) (void)flat_runtime_workers_join(rt);
        }
        (void)flat_runtime_task_destroy(rt, 1);
        (void)flat_runtime_task_destroy(rt, 2);
        (void)flat_runtime_task_destroy(rt, 3);
        (void)flat_runtime_destroy(rt);
    }
    flat_fb_free(&bc);
    return rc;
}
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    if (run_case(argv[1], 0) != 0 || run_case(argv[2], 1) != 0) return 1;
    puts("runtime-rwlock-cancel-ok waiter=removed reader-owner=released handoff=completed");
    return 0;
}
