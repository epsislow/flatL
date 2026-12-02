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

#define TASK_COUNT 10
#define WORKERS 4
#define WAIT_LIMIT 10000

static void pause_one_ms(void) {
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 1000000L;
    (void)nanosleep(&ts, NULL);
}

static int get_number(FlatRuntime *runtime, const char *name, double *out) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (!coll || !pool) goto done;
    if (flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_NUMBER) {
        *out = flat_number_as_f64(&value);
        rc = 0;
    }
done:
    flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}

static int get_string(FlatRuntime *runtime, const char *name, char *out, size_t out_size) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (!coll || !pool) goto done;
    if (flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        flat_value_get_cstr(&value, pool, out, out_size) == 0) rc = 0;
done:
    flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}

static int verify_channel(FlatRuntime *runtime, int fifo, int cancelled_second) {
    double rank1 = -1, rank2 = -1, rank = -1;
    char poison[32], recovering[32], healthy[32], recursive[32];
    if (get_number(runtime, "worker1_rank", &rank1) != 0 ||
        get_number(runtime, "worker2_rank", &rank2) != 0 ||
        get_number(runtime, "rank", &rank) != 0 ||
        get_string(runtime, "poison_state", poison, sizeof poison) != 0 ||
        get_string(runtime, "recovering_state", recovering, sizeof recovering) != 0 ||
        get_string(runtime, "healthy_state", healthy, sizeof healthy) != 0 ||
        get_string(runtime, "recursive_state", recursive, sizeof recursive) != 0) return -1;
    if ((cancelled_second ? (rank != 1 || rank1 != 1 || rank2 != 0) :
                            (rank != 2 || rank1 < 1 || rank1 > 2 ||
                             rank2 < 1 || rank2 > 2 || rank1 == rank2)) ||
        (fifo && (rank1 != 1 || rank2 != 2)) ||
        strcmp(poison, "POISONED") != 0 || strcmp(recovering, "RECOVERING") != 0 ||
        strcmp(healthy, "UNLOCKED") != 0 || strcmp(recursive, "POISONED") != 0) {
        fprintf(stderr, "mutex channel mismatch rank=%.0f worker1=%.0f worker2=%.0f states=%s/%s/%s\n",
                rank, rank1, rank2, poison, recovering, healthy);
        return -1;
    }
    return 0;
}

static void cleanup_runtime(FlatRuntime *runtime, FlatTaskId *ids, size_t count,
                            int workers_started) {
    size_t i;
    if (!runtime) return;
    (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (workers_started && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    for (i = 0; i < count; ++i)
        if (ids[i]) (void)flat_runtime_task_destroy(runtime, ids[i]);
    (void)flat_runtime_channel_destroy(runtime, 1);
    (void)flat_runtime_destroy(runtime);
}



static int run_owner_cancel(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId ids[3] = {0, 0, 0};
    size_t i;
    int cancel_sent = 0;
    int rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &ids[0]) != 0 ||
        ids[0] != 1 || flat_runtime_task_start(runtime, ids[0]) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "owner-cancel mutex setup failed\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING &&
            flat_runtime_task_state(runtime, 3) == FLAT_TASK_WAITING) {
            if (flat_runtime_task_cancel_request(runtime, 2) != 0) {
                fprintf(stderr, "owner-cancel request failed\n");
                goto done;
            }
            cancel_sent = 1;
            break;
        }
        if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, 1) == FLAT_TASK_CANCELLED) break;
        pause_one_ms();
    }
    if (!cancel_sent) {
        fprintf(stderr, "owner-cancel tasks did not reach expected WAITING states\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i)
        pause_one_ms();
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_COMPLETED ||
        flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
        fprintf(stderr, "owner-cancel task states mismatch: %d %d %d\n",
                (int)flat_runtime_task_state(runtime, 1),
                (int)flat_runtime_task_state(runtime, 2),
                (int)flat_runtime_task_state(runtime, 3));
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    rc = 0;
done:
    cleanup_runtime(runtime, ids, 3, 1);
    return rc;
}

static int run_one_shot(const FlatBytecode *bc) {
    FlatVmResult result;
    memset(&result, 0, sizeof result);
    if (!bc || flat_runtime_run_scheduled(bc, NULL, &result) != 0 ||
        result.state != FLAT_VM_COMPLETED || result.exit_code != 0) {
        fprintf(stderr, "one-shot scheduled mutex cleanup failed state=%d exit=%d diagnostic=%s\n",
                (int)result.state, result.exit_code, result.diagnostic);
        return -1;
    }
    return 0;
}

static int run_cooperative(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId ids[TASK_COUNT] = {0};
    uint64_t turns = 0;
    size_t i;
    int rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &ids[0]) != 0 ||
        ids[0] != 1 || flat_runtime_task_start(runtime, ids[0]) != 0 ||
        flat_runtime_schedule(runtime, 1, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, ids[0]) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "cooperative mutex run failed\n");
        goto done;
    }
    for (i = 1; i < TASK_COUNT; ++i) ids[i] = (FlatTaskId)(i + 1);
    if (flat_runtime_task_state(runtime, ids[1]) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, ids[2]) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, ids[3]) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, ids[4]) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, ids[5]) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, ids[6]) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, ids[7]) != FLAT_TASK_FAILED ||
        !((flat_runtime_task_state(runtime, ids[8]) == FLAT_TASK_COMPLETED &&
           flat_runtime_task_state(runtime, ids[9]) == FLAT_TASK_FAILED) ||
          (flat_runtime_task_state(runtime, ids[8]) == FLAT_TASK_FAILED &&
           flat_runtime_task_state(runtime, ids[9]) == FLAT_TASK_COMPLETED)) ||
        verify_channel(runtime, 1, 0) != 0) {
        fprintf(stderr, "cooperative mutex task/result checks failed\n");
        goto done;
    }
    rc = 0;
done:
    cleanup_runtime(runtime, ids, TASK_COUNT, 0);
    return rc;
}

static int run_workers(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId ids[TASK_COUNT] = {0};
    size_t i;
    int cancel_sent = 0;
    int rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &ids[0]) != 0 ||
        ids[0] != 1 || flat_runtime_task_start(runtime, ids[0]) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "worker mutex setup failed\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        FlatTaskState first = flat_runtime_task_state(runtime, 2);
        FlatTaskState second = flat_runtime_task_state(runtime, 3);
        if (first == FLAT_TASK_WAITING && second == FLAT_TASK_WAITING) {
            if (flat_runtime_task_cancel_request(runtime, 3) != 0) {
                fprintf(stderr, "mutex waiter cancellation request failed\n");
                goto done;
            }
            cancel_sent = 1;
            break;
        }
        if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, 1) == FLAT_TASK_CANCELLED) break;
        pause_one_ms();
    }
    if (!cancel_sent) {
        fprintf(stderr, "mutex waiters did not both reach WAITING\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i)
        pause_one_ms();
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 5) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 6) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 7) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 8) != FLAT_TASK_FAILED ||
        !((flat_runtime_task_state(runtime, 9) == FLAT_TASK_COMPLETED &&
           flat_runtime_task_state(runtime, 10) == FLAT_TASK_FAILED) ||
          (flat_runtime_task_state(runtime, 9) == FLAT_TASK_FAILED &&
           flat_runtime_task_state(runtime, 10) == FLAT_TASK_COMPLETED))) {
        fprintf(stderr, "worker mutex task states mismatch: %d %d %d %d %d\n",
                (int)flat_runtime_task_state(runtime, 1),
                (int)flat_runtime_task_state(runtime, 2),
                (int)flat_runtime_task_state(runtime, 3),
                (int)flat_runtime_task_state(runtime, 4),
                (int)flat_runtime_task_state(runtime, 5));
        goto done;
    }
    if (verify_channel(runtime, 0, 1) != 0 ||
        flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) {
        fprintf(stderr, "worker mutex shutdown/join failed\n");
        goto done;
    }
    rc = 0;
done:
    cleanup_runtime(runtime, ids, TASK_COUNT, 1);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatBytecode one_shot_bc;
    FlatBytecode example_bc;
    FlatBytecode owner_cancel_bc;
    int rc = 0;
    memset(&bc, 0, sizeof bc);
    memset(&one_shot_bc, 0, sizeof one_shot_bc);
    memset(&example_bc, 0, sizeof example_bc);
    memset(&owner_cancel_bc, 0, sizeof owner_cancel_bc);
    if (argc != 5 || flat_fb_load_file(argv[1], &bc) != 0 ||
        flat_fb_load_file(argv[2], &one_shot_bc) != 0 ||
        flat_fb_load_file(argv[3], &example_bc) != 0 ||
        flat_fb_load_file(argv[4], &owner_cancel_bc) != 0) return 2;
    if (run_cooperative(&bc) != 0) rc = 1;
    if (rc == 0 && run_workers(&bc) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&one_shot_bc) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&example_bc) != 0) rc = 1;
    if (rc == 0 && run_owner_cancel(&owner_cancel_bc) != 0) rc = 1;
    flat_fb_free(&owner_cancel_bc);
    flat_fb_free(&example_bc);
    flat_fb_free(&one_shot_bc);
    flat_fb_free(&bc);
    if (rc != 0) return rc;
    puts("runtime-mutex-ok cooperative=fifo worker=contention poison=recovered cancel=clean oneshot=cleanup fleditor-example=pass owner-cancel=recovered");
    return 0;
}
