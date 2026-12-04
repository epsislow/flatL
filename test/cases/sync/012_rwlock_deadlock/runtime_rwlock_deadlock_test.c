#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 10000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int verify(FlatRuntime *rt) {
    FlatTaskState a = flat_runtime_task_state(rt, 2);
    FlatTaskState b = flat_runtime_task_state(rt, 3);
    FlatVmResult result;
    if (!((a == FLAT_TASK_COMPLETED && b == FLAT_TASK_FAILED) ||
          (a == FLAT_TASK_FAILED && b == FLAT_TASK_COMPLETED))) {
        fprintf(stderr, "rwlock cycle states mismatch: a=%d b=%d\n", (int)a, (int)b);
        return -1;
    }
    if (flat_runtime_task_result(rt, a == FLAT_TASK_FAILED ? 2 : 3, &result) != 0 ||
        result.termination != FLAT_TERM_PANIC || !strstr(result.diagnostic, "sync.rw.deadlock")) {
        fprintf(stderr, "rwlock cycle expected sync.rw.deadlock, got '%s'\n", result.diagnostic);
        return -1;
    }
    return 0;
}
static int run(const FlatBytecode *bc, int workers) {
    FlatRuntime *rt = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    uint64_t turns = 0;
    size_t i;
    int started = 0, joined = 0, rc = -1;
    if (!rt || flat_runtime_task_create(rt, bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(rt, root) != 0) goto done;
    if (workers) {
        if (flat_runtime_workers_start(rt, WORKERS, 1) != 0) goto done;
        started = 1;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState st = flat_runtime_task_state(rt, 1);
            if (st == FLAT_TASK_FAILED || st == FLAT_TASK_CANCELLED) goto done;
            pause_ms();
        }
    } else if (flat_runtime_schedule(rt, 1, 0, &turns) != 0) goto done;
    if (flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED || verify(rt) != 0) goto done;
    if (workers) {
        if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(rt) != 0) goto done;
        joined = 1;
    }
    rc = 0;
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
    return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc;
    int rc;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    rc = run(&bc, 0) || run(&bc, 1);
    flat_fb_free(&bc);
    if (rc) return 1;
    puts("runtime-rwlock-deadlock-ok cycle=rejected survivor=completed cooperative=pass workers=pass");
    return 0;
}
