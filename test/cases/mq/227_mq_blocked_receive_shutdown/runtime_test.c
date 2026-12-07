#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_mq_runtime.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 10000

static void pause_one_ms(void) {
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
}

static int wait_for_state(FlatRuntime *runtime, FlatTaskId task,
                          FlatTaskState expected) {
    unsigned i;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, task) == expected) return 0;
        if (flat_runtime_shutdown_status(runtime) == FLAT_RUNTIME_SHUTDOWN_COMPLETE)
            return -1;
        pause_one_ms();
    }
    return -1;
}

static int wait_for_shutdown(FlatRuntime *runtime) {
    unsigned i;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_shutdown_status(runtime) == FLAT_RUNTIME_SHUTDOWN_COMPLETE)
            return 0;
        pause_one_ms();
    }
    return -1;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId task = 0;
    FlatVmResult result;
    int workers_started = 0, workers_joined = 0, rc = 1;

    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;

    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &task) != 0 ||
        flat_runtime_task_start(runtime, task) != 0 ||
        flat_runtime_workers_start(runtime, 2, 1) != 0) {
        fprintf(stderr, "MQ blocked receive setup failed\n");
        goto done;
    }
    workers_started = 1;

    if (wait_for_state(runtime, task, FLAT_TASK_WAITING) != 0) {
        fprintf(stderr, "task did not park in mq.receive (state=%d)\n",
                (int)flat_runtime_task_state(runtime, task));
        goto done;
    }

    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0 ||
        wait_for_shutdown(runtime) != 0) {
        fprintf(stderr, "CANCEL did not complete blocked mq.receive (status=%d)\n",
                (int)flat_runtime_shutdown_status(runtime));
        goto done;
    }

    if (flat_runtime_task_state(runtime, task) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_result(runtime, task, &result) != 0 ||
        result.state != FLAT_VM_CANCELLED) {
        fprintf(stderr, "blocked MQ task terminal state mismatch task=%d result=%d\n",
                (int)flat_runtime_task_state(runtime, task), (int)result.state);
        goto done;
    }

    if (flat_runtime_workers_join(runtime) != 0) {
        fprintf(stderr, "worker join failed after blocked MQ cancellation\n");
        goto done;
    }
    workers_joined = 1;
    if (flat_runtime_task_destroy(runtime, task) != 0) {
        fprintf(stderr, "task destroy failed after shutdown\n");
        goto done;
    }
    task = 0;
    /* MQ queues are runtime-owned but explicitly host-closed resources. The
     * cancelled waiter must release its queue reference so close can succeed. */
    if (flat_runtime_mq_close(runtime, 1) != 0) {
        fprintf(stderr, "MQ queue remained busy after waiter cancellation\n");
        goto done;
    }
    if (flat_runtime_destroy(runtime) != 0) {
        fprintf(stderr, "runtime destroy failed after blocked MQ cancellation\n");
        runtime = NULL;
        goto done;
    }
    runtime = NULL;
    rc = 0;

done:
    if (runtime) {
        (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
        (void)wait_for_shutdown(runtime);
        if (workers_started && !workers_joined &&
            flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        if (task) (void)flat_runtime_task_destroy(runtime, task);
        (void)flat_runtime_destroy(runtime);
    }
    flat_fb_free(&bc);
    if (rc == 0) puts("mq-blocked-receive-shutdown-ok");
    return rc;
}
