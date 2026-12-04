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
    FlatTaskState writer = flat_runtime_task_state(rt, 2);
    FlatTaskState first_reader = flat_runtime_task_state(rt, 3);
    FlatTaskState second_reader = flat_runtime_task_state(rt, 4);
    FlatVmResult result;
    if (writer != FLAT_TASK_FAILED || first_reader != FLAT_TASK_COMPLETED ||
        second_reader != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "multi-reader cycle states mismatch: writer=%d first=%d second=%d\n",
                (int)writer, (int)first_reader, (int)second_reader);
        return -1;
    }
    if (flat_runtime_task_result(rt, 2, &result) != 0 ||
        result.termination != FLAT_TERM_PANIC ||
        !strstr(result.diagnostic, "sync.rw.deadlock")) {
        fprintf(stderr, "non-head reader cycle expected sync.rw.deadlock, got '%s'\n",
                result.diagnostic);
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
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState state = flat_runtime_task_state(rt, root);
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) goto done;
            pause_ms();
        }
    } else if (flat_runtime_schedule(rt, root, 0, &turns) != 0) goto done;
    if (flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED || verify(rt) != 0) goto done;
    if (workers) {
        if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(rt) != 0) goto done;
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
        for (i = 1; i <= 4; ++i) (void)flat_runtime_task_destroy(rt, (FlatTaskId)i);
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
    puts("runtime-rwlock-multi-reader-deadlock-ok non_head_reader=detected survivors=completed cooperative=pass workers=pass");
    return 0;
}
