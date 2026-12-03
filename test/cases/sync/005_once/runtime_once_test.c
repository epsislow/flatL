#include "flat_channel.h"
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_value.h"
#include "flat_number.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 10000
#define WORKERS 4

static void pause_one_ms(void) {
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
}

static int get_number(FlatRuntime *runtime, const char *name, double *out) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool &&
        flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_NUMBER) {
        *out = flat_number_as_f64(&value);
        rc = 0;
    }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}

static int wait_root(FlatRuntime *runtime, int worker_mode) {
    size_t i;
    uint64_t turns = 0;
    int joined = 0, rc = -1;
    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) return -1;
        for (i = 0; i < WAIT_LIMIT; ++i) {
            FlatTaskState state = flat_runtime_task_state(runtime, 1);
            if (state == FLAT_TASK_COMPLETED) { rc = 0; break; }
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) break;
            pause_one_ms();
        }
    } else {
        rc = flat_runtime_schedule(runtime, 1, 0, &turns);
    }
    if (rc == 0 && flat_runtime_task_state(runtime, 1) == FLAT_TASK_COMPLETED) {
        if (worker_mode) {
            if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) rc = -1;
            for (i = 0; rc == 0 && i < WAIT_LIMIT &&
                 flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_one_ms();
            if (rc == 0 && (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
                            flat_runtime_workers_join(runtime) != 0)) rc = -1;
            else if (rc == 0) joined = 1;
        }
    } else {
        rc = -1;
    }
    if (worker_mode && !joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    return rc;
}

static int run_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatVmResult result;
    double init_count = 0, retry_count = 0, recursive_retry_count = 0;
    FlatVmResult recursive_result;
    int rc = -1;
    memset(&result, 0, sizeof result);
    if (!runtime) return -1;
    {
        FlatTaskId root = 0;
        if (flat_runtime_task_create(runtime, bc, NULL, &root) != 0 || root != 1 ||
            flat_runtime_task_start(runtime, root) != 0 || wait_root(runtime, worker_mode) != 0) {
            (void)flat_runtime_task_result(runtime, 1, &result);
            fprintf(stderr, "Once root failed worker=%d state=%d termination=%d diagnostic=%s\n",
                    worker_mode, (int)result.state, (int)result.termination, result.diagnostic);
            goto done;
        }
    }
    if (flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 5) != FLAT_TASK_FAILED ||
        flat_runtime_task_result(runtime, 4, &result) != 0 ||
        result.termination != FLAT_TERM_FAIL ||
        flat_runtime_task_result(runtime, 5, &recursive_result) != 0 ||
        recursive_result.termination != FLAT_TERM_PANIC ||
        !strstr(recursive_result.diagnostic, "sync.oc.run.recursive") ||
        get_number(runtime, "init_count", &init_count) != 0 ||
        get_number(runtime, "retry_count", &retry_count) != 0 ||
        get_number(runtime, "recursive_retry_count", &recursive_retry_count) != 0 ||
        init_count != 1 || retry_count != 1 || recursive_retry_count != 1) {
        fprintf(stderr, "Once assertions failed worker=%d init=%.0f retry=%.0f recursive_retry=%.0f\n",
                worker_mode, init_count, retry_count, recursive_retry_count);
        goto done;
    }
    rc = 0;
done:
    if (runtime) {
        FlatTaskId id;
        for (id = 1; id <= 5; ++id) (void)flat_runtime_task_destroy(runtime, id);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int run_owner_cancel(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    uint64_t turns = 0;
    double init_count = 0;
    size_t i;
    int rc = -1, waiting = 0;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING &&
            flat_runtime_task_state(runtime, 3) == FLAT_TASK_WAITING) {
            waiting = 1;
            break;
        }
        if (flat_runtime_schedule(runtime, 1, 1, &turns) != 0) goto done;
    }
    if (!waiting || flat_runtime_task_cancel(runtime, 2) != 0 ||
        flat_runtime_schedule(runtime, 1, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_COMPLETED ||
        get_number(runtime, "init_count", &init_count) != 0 || init_count != 1) {
        fprintf(stderr, "Once owner-cancel recovery failed waiting=%d init=%.0f\n",
                waiting, init_count);
        goto done;
    }
    rc = 0;
done:
    if (runtime) {
        FlatTaskId id;
        for (id = 1; id <= 3; ++id) (void)flat_runtime_task_destroy(runtime, id);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int run_channel_guard(const FlatBytecode *bc) {
    FlatVmResult result;
    int rc;
    memset(&result, 0, sizeof result);
    rc = flat_runtime_run_scheduled(bc, NULL, &result);
    if (result.termination != FLAT_TERM_PANIC ||
        !strstr(result.diagnostic, "sync.oc.channel-transaction")) {
        fprintf(stderr, "Once Channel transaction guard expected PANIC; got rc=%d term=%d diagnostic=%s\n",
                rc, (int)result.termination, result.diagnostic);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    FlatBytecode bc, cancel_bc, guard_bc;
    int rc = 0;
    memset(&bc, 0, sizeof bc);
    memset(&cancel_bc, 0, sizeof cancel_bc);
    memset(&guard_bc, 0, sizeof guard_bc);
    if (argc != 4 || flat_fb_load_file(argv[1], &bc) != 0 ||
        flat_fb_load_file(argv[2], &cancel_bc) != 0 ||
        flat_fb_load_file(argv[3], &guard_bc) != 0) return 2;
    if (run_program(&bc, 0) != 0) rc = 1;
    if (rc == 0 && run_program(&bc, 1) != 0) rc = 1;
    if (rc == 0 && run_owner_cancel(&cancel_bc) != 0) rc = 1;
    if (rc == 0 && run_channel_guard(&guard_bc) != 0) rc = 1;
    flat_fb_free(&guard_bc);
    flat_fb_free(&cancel_bc);
    flat_fb_free(&bc);
    if (rc != 0) return rc;
    puts("runtime-once-ok continuation=vm-call-frame cooperative=pass workers=pass fail-retry=pass owner-cancel=retry channel-guard=pass");
    return 0;
}
