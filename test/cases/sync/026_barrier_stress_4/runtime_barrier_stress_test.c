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

#define WAIT_LIMIT 30000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int number_var(FlatRuntime *rt, const char *name, double *out) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_runtime_channel_var(rt, 1, 0, name, coll, pool, NULL, &value) == 0 && value.tag == VAL_NUMBER) {
        *out = flat_number_as_f64(&value);
        rc = 0;
    }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}
static int run(const FlatBytecode *bc, int workers, size_t participants, size_t generations) {
    FlatRuntime *rt = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    uint64_t turns = 0;
    size_t i;
    int started = 0, joined = 0, rc = -1;
    double generation = -1, total = -1;
    if (!rt || flat_runtime_task_create(rt, bc, NULL, &root) != 0 || root != 1 || flat_runtime_task_start(rt, root) != 0) goto done;
    if (workers) {
        if (flat_runtime_workers_start(rt, WORKERS, 1) != 0) goto done;
        started = 1;
        for (i = 0; i < WAIT_LIMIT; ++i) {
            FlatTaskState state = flat_runtime_task_state(rt, root);
            if (state == FLAT_TASK_COMPLETED) break;
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) {
                FlatVmResult result; memset(&result, 0, sizeof result);
                (void)flat_runtime_task_result(rt, root, &result);
                fprintf(stderr, "barrier stress root failed: %s\n", result.diagnostic);
                goto done;
            }
            pause_ms();
        }
        if (flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED || flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(rt) != 0) goto done;
        joined = 1;
    } else {
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED; ++i) {
            if (flat_runtime_schedule(rt, root, 0, &turns) != 0) goto done;
            if (flat_runtime_task_state(rt, root) == FLAT_TASK_FAILED || flat_runtime_task_state(rt, root) == FLAT_TASK_CANCELLED) {
                FlatVmResult result; memset(&result, 0, sizeof result);
                (void)flat_runtime_task_result(rt, root, &result);
                fprintf(stderr, "barrier stress cooperative root failed: %s\n", result.diagnostic);
                goto done;
            }
        }
        if (flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED) goto done;
    }
    for (i = 2; i <= participants + 1; ++i) {
        FlatTaskState state = flat_runtime_task_state(rt, (FlatTaskId)i);
        if (state != FLAT_TASK_COMPLETED) {
            fprintf(stderr, "barrier stress child %zu state=%d workers=%d\n", i, (int)state, workers);
            goto done;
        }
    }
    if (number_var(rt, "generation", &generation) != 0 || number_var(rt, "total", &total) != 0 ||
        generation != (double)generations || total != (double)(participants * generations)) {
        fprintf(stderr, "barrier stress mismatch workers=%d generation=%.0f expected=%zu total=%.0f expected=%zu\n",
                workers, generation, generations, total, participants * generations);
        goto done;
    }
    rc = 0;
done:
    if (rt) {
        if (started && !joined) {
            (void)flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
            if (flat_runtime_lifecycle(rt) == FLAT_RUNTIME_STOPPED) (void)flat_runtime_workers_join(rt);
        }
        for (i = 1; i <= participants + 1; ++i) (void)flat_runtime_task_destroy(rt, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(rt, 1);
        if (flat_runtime_destroy(rt) != 0) { fprintf(stderr, "barrier stress runtime cleanup failed workers=%d\n", workers); rc = -1; }
    }
    return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc; size_t participants, generations; unsigned round; int rc = 0;
    memset(&bc, 0, sizeof bc);
    if (argc != 4) return 2;
    participants = (size_t)strtoul(argv[2], NULL, 10);
    generations = (size_t)strtoul(argv[3], NULL, 10);
    if (!participants || !generations || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    for (round = 0; round < 5; ++round) {
        if (run(&bc, 0, participants, generations) != 0 ||
            run(&bc, 1, participants, generations) != 0) { rc = 1; break; }
    }
    flat_fb_free(&bc);
    if (rc) return 1;
    printf("barrier-stress-ok participants=%zu generations=%zu total=%zu repetitions=5 cooperative=pass workers=pass\n",
           participants, generations, participants * generations);
    return 0;
}
