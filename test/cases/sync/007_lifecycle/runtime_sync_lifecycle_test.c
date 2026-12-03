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

static int run_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    uint64_t turns = 0;
    size_t i;
    int rc = -1, joined = 0;
    double ids[5] = {0}, wg_total = 0, wg_completed = 0, once_calls = 0, atomic_total = 0;
    const char *names[] = {"mutex_id", "resource_id", "group_id", "once_id", "atomic_id"};
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0) goto done;

    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT; ++i) {
            FlatTaskState state = flat_runtime_task_state(runtime, root);
            if (state == FLAT_TASK_COMPLETED) break;
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) goto done;
            pause_one_ms();
        }
        if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED ||
            flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(runtime) != 0) goto done;
        joined = 1;
    } else if (flat_runtime_schedule(runtime, root, 0, &turns) != 0 ||
               flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) {
        FlatVmResult failed;
        memset(&failed, 0, sizeof failed);
        (void)flat_runtime_task_result(runtime, root, &failed);
        fprintf(stderr, "sync lifecycle root failed state=%d termination=%d diagnostic=%s\\n",
                (int)failed.state, (int)failed.termination, failed.diagnostic);
        goto done;
    }

    for (i = 0; i < 5; ++i)
        if (get_number(runtime, names[i], &ids[i]) != 0 || ids[i] <= 0) goto done;
    for (i = 0; i < 5; ++i) {
        size_t j;
        for (j = i + 1; j < 5; ++j) {
            if (ids[i] == ids[j]) {
                fprintf(stderr, "sync handle ID collision: %s=%.0f %s=%.0f\n",
                        names[i], ids[i], names[j], ids[j]);
                goto done;
            }
        }
    }
    if (get_number(runtime, "wg_total", &wg_total) != 0 ||
        get_number(runtime, "wg_completed", &wg_completed) != 0 ||
        get_number(runtime, "once_calls", &once_calls) != 0 ||
        get_number(runtime, "atomic_total", &atomic_total) != 0 ||
        wg_total != 4 || wg_completed != 4 || once_calls != 1 || atomic_total != 5) {
        fprintf(stderr, "sync lifecycle result mismatch worker=%d wg=%.0f/%.0f once=%.0f atomic=%.0f\n",
                worker_mode, wg_completed, wg_total, once_calls, atomic_total);
        goto done;
    }
    rc = 0;
done:
    if (runtime) {
        if (worker_mode && !joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        (void)flat_runtime_task_destroy(runtime, 1);
        for (i = 2; i <= 5; ++i)
            (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        /* The program intentionally leaves WaitGroup, Once and Atomic handles
         * open. Runtime destruction owns their final reclamation. */
        if (flat_runtime_destroy(runtime) != 0) {
            fprintf(stderr, "flat_runtime_destroy rejected sync lifecycle cleanup worker=%d\n",
                    worker_mode);
            rc = -1;
        }
    }
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    unsigned long rounds = 1, round;
    const char *rounds_env = getenv("FLAT_SYNC_STRESS_ROUNDS");
    char *end = NULL;
    int rc = 0;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    if (rounds_env && rounds_env[0]) {
        rounds = strtoul(rounds_env, &end, 10);
        if (!end || *end || rounds < 1 || rounds > 100) {
            fprintf(stderr, "FLAT_SYNC_STRESS_ROUNDS must be an integer from 1 to 100\n");
            flat_fb_free(&bc);
            return 2;
        }
    }
    for (round = 0; round < rounds; ++round) {
        if (run_program(&bc, 0) != 0 || run_program(&bc, 1) != 0) {
            fprintf(stderr, "sync lifecycle stress failed at round %lu\n", round + 1);
            rc = 1;
            break;
        }
    }
    flat_fb_free(&bc);
    if (rc != 0) return rc;
    printf("runtime-sync-lifecycle-ok rounds=%lu cooperative=pass workers=pass ids=unique mixed-primitives=pass wg=terminal once=shared atomic=shared teardown=direct+workers\n", rounds);
    return 0;
}
