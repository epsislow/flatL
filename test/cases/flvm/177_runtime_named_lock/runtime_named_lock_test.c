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
#define TASK_COUNT 20
#define WORKERS 4

static void pause_one_ms(void) {
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
}

static int get_value(FlatRuntime *runtime, const char *name, FlatValue *out,
                     FlatCollectionPool **out_coll, FlatStringPool **out_pool) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    int rc = -1;
    if (!coll || !pool) goto done;
    memset(out, 0, sizeof *out);
    if (flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, out) == 0) {
        *out_coll = coll;
        *out_pool = pool;
        return 0;
    }
done:
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}

static int get_number(FlatRuntime *runtime, const char *name, double *out) {
    FlatValue value;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    int rc = -1;
    if (get_value(runtime, name, &value, &coll, &pool) == 0 && value.tag == VAL_NUMBER) {
        *out = flat_number_as_f64(&value);
        rc = 0;
    }
    if (coll && pool) {
        flat_value_release(coll, pool, &value);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    return rc;
}

static int get_bool(FlatRuntime *runtime, const char *name, int *out) {
    FlatValue value;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    int rc = -1;
    if (get_value(runtime, name, &value, &coll, &pool) == 0 && value.tag == VAL_BOOL) {
        *out = value.u.boolean != 0;
        rc = 0;
    }
    if (coll && pool) {
        flat_value_release(coll, pool, &value);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    return rc;
}

static void cleanup_runtime(FlatRuntime *runtime, int workers_started,
                            int workers_joined) {
    size_t i;
    if (!runtime) return;
    (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (workers_started && !workers_joined &&
        flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    for (i = 1; i <= TASK_COUNT; ++i)
        (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
    (void)flat_runtime_channel_destroy(runtime, 1);
    (void)flat_runtime_destroy(runtime);
}

static int verify_runtime(FlatRuntime *runtime, int check_tasks) {
    double first = -1, second = -1, rank = -1, counter = -1;
    int try_result = 1, independent = 0, failure_released = 0, recursive_released = 0;
    FlatTaskState a, b;
    if (get_bool(runtime, "try_result", &try_result) != 0 ||
        get_number(runtime, "fifo_first", &first) != 0 ||
        get_number(runtime, "fifo_second", &second) != 0 ||
        get_bool(runtime, "independent", &independent) != 0 ||
        get_bool(runtime, "failure_released", &failure_released) != 0 ||
        get_bool(runtime, "recursive_released", &recursive_released) != 0 ||
        get_number(runtime, "rank", &rank) != 0 ||
        get_number(runtime, "counter", &counter) != 0) return -1;
    if (try_result != 0 || first != 1 || second != 2 || !independent ||
        !failure_released || !recursive_released || rank != 2 || counter != 8) {
        fprintf(stderr, "named-lock data mismatch try=%d fifo=%.0f/%.0f independent=%d failure=%d recursive=%d rank=%.0f counter=%.0f\n",
                try_result, first, second, independent, failure_released,
                recursive_released, rank, counter);
        return -1;
    }
    if (!check_tasks) return 0;
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 5) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 6) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 7) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 8) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 9) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 10) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "named-lock expected task states mismatch\n");
        return -1;
    }
    a = flat_runtime_task_state(runtime, 11);
    b = flat_runtime_task_state(runtime, 12);
    if (!((a == FLAT_TASK_COMPLETED && b == FLAT_TASK_FAILED) ||
          (a == FLAT_TASK_FAILED && b == FLAT_TASK_COMPLETED))) {
        fprintf(stderr, "named-lock deadlock states mismatch: %d %d\n", (int)a, (int)b);
        return -1;
    }
    for (int i = 13; i <= 20; ++i) {
        if (flat_runtime_task_state(runtime, (FlatTaskId)i) != FLAT_TASK_COMPLETED) {
            fprintf(stderr, "named-lock worker task %d did not complete\n", i);
            return -1;
        }
    }
    return 0;
}

static int run_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    uint64_t turns = 0;
    size_t i;
    FlatTaskId root_id = 0;
    int workers_started = 0, workers_joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root_id) != 0 ||
        root_id != 1 || flat_runtime_task_start(runtime, root_id) != 0) {
        fprintf(stderr, "named-lock runtime setup failed\n");
        goto done;
    }
    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
            fprintf(stderr, "named-lock worker startup failed\n");
            goto done;
        }
        workers_started = 1;
        for (i = 0; i < WAIT_LIMIT &&
             flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i) {
            if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_FAILED ||
                flat_runtime_task_state(runtime, 1) == FLAT_TASK_CANCELLED) break;
            pause_one_ms();
        }
    } else {
        if (flat_runtime_schedule(runtime, 1, 0, &turns) != 0) {
            fprintf(stderr, "named-lock cooperative schedule failed\n");
            goto done;
        }
    }
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        verify_runtime(runtime, 1) != 0) {
        fprintf(stderr, "named-lock program validation failed (worker=%d)\n", worker_mode);
        goto done;
    }
    if (worker_mode) {
        if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(runtime) != 0) {
            fprintf(stderr, "named-lock worker shutdown/join failed\n");
            goto done;
        }
        workers_joined = 1;
    }
    rc = 0;
done:
    cleanup_runtime(runtime, workers_started, workers_joined);
    return rc;
}

static int run_one_shot(const FlatBytecode *bc) {
    FlatVmResult result;
    memset(&result, 0, sizeof result);
    if (!bc || flat_runtime_run_scheduled(bc, NULL, &result) != 0 ||
        result.state != FLAT_VM_COMPLETED || result.exit_code != 0) {
        fprintf(stderr, "named-lock one-shot cleanup failed state=%d exit=%d diagnostic=%s\n",
                (int)result.state, result.exit_code, result.diagnostic);
        return -1;
    }
    return 0;
}

static int run_waiter_cancel(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    int cancel_sent = 0, workers_joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "named-lock waiter-cancel setup failed\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING) {
            if (flat_runtime_task_cancel_request(runtime, 2) != 0) {
                fprintf(stderr, "named-lock waiter-cancel request failed\n");
                goto done;
            }
            cancel_sent = 1;
            break;
        }
        if (flat_runtime_task_state(runtime, root) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, root) == FLAT_TASK_COMPLETED) break;
        pause_one_ms();
    }
    if (!cancel_sent) {
        fprintf(stderr, "named-lock waiter did not reach WAITING for cancellation\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED; ++i)
        pause_one_ms();
    if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED ||
        flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
        fprintf(stderr, "named-lock waiter-cancel states mismatch: %d %d\n",
                (int)flat_runtime_task_state(runtime, root),
                (int)flat_runtime_task_state(runtime, 2));
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    workers_joined = 1;
    rc = 0;
done:
    cleanup_runtime(runtime, 1, workers_joined);
    return rc;
}

static int run_owner_cancel(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    int cancel_sent = 0, workers_joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "named-lock owner-cancel setup failed\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING) {
            if (flat_runtime_task_cancel_request(runtime, root) != 0) {
                fprintf(stderr, "named-lock owner-cancel request failed\n");
                goto done;
            }
            cancel_sent = 1;
            break;
        }
        if (flat_runtime_task_state(runtime, root) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, root) == FLAT_TASK_COMPLETED) break;
        pause_one_ms();
    }
    if (!cancel_sent) {
        fprintf(stderr, "named-lock waiter did not reach WAITING\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED; ++i)
        pause_one_ms();
    if (flat_runtime_task_state(runtime, root) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
        fprintf(stderr, "named-lock owner-cancel handoff states mismatch: %d %d\n",
                (int)flat_runtime_task_state(runtime, root),
                (int)flat_runtime_task_state(runtime, 2));
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    workers_joined = 1;
    rc = 0;
done:
    cleanup_runtime(runtime, 1, workers_joined);
    return rc;
}

static FlatBytecode g_program, g_one_shot, g_owner_cancel, g_example, g_waiter_cancel;

int main(int argc, char **argv) {
    int rc = 0;
    memset(&g_program, 0, sizeof g_program);
    memset(&g_one_shot, 0, sizeof g_one_shot);
    memset(&g_owner_cancel, 0, sizeof g_owner_cancel);
    memset(&g_example, 0, sizeof g_example);
    memset(&g_waiter_cancel, 0, sizeof g_waiter_cancel);
    if (argc != 6 || flat_fb_load_file(argv[1], &g_program) != 0 ||
        flat_fb_load_file(argv[2], &g_one_shot) != 0 ||
        flat_fb_load_file(argv[3], &g_owner_cancel) != 0 ||
        flat_fb_load_file(argv[4], &g_example) != 0 ||
        flat_fb_load_file(argv[5], &g_waiter_cancel) != 0) return 2;
    if (run_program(&g_program, 0) != 0) rc = 1;
    if (rc == 0 && run_program(&g_program, 1) != 0) rc = 1;
    if (rc == 0 && run_owner_cancel(&g_owner_cancel) != 0) rc = 1;
    if (rc == 0 && run_waiter_cancel(&g_waiter_cancel) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&g_one_shot) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&g_example) != 0) rc = 1;
    flat_fb_free(&g_waiter_cancel);
    flat_fb_free(&g_example);
    flat_fb_free(&g_owner_cancel);
    flat_fb_free(&g_one_shot);
    flat_fb_free(&g_program);
    if (rc != 0) return rc;
    puts("runtime-named-lock-ok cooperative=fifo try=busy owner=checked cleanup=released deadlock=detected workers=serialized waiter-cancel=removed owner-cancel=handoff oneshot=cleanup fleditor-example=pass");
    return 0;
}
