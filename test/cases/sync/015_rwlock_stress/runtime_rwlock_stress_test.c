#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_channel.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define WAIT_LIMIT 30000
#define WORKERS 4
#define ROUNDS 10
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int get_number(FlatRuntime *rt, const char *name, double *out) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_runtime_channel_var(rt, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_NUMBER) { *out = flat_number_as_f64(&value); rc = 0; }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll); flat_pool_destroy(pool);
    return rc;
}
static int run_once(const FlatBytecode *bc, int workers, unsigned round) {
    FlatRuntime *rt = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    uint64_t turns = 0;
    size_t i;
    int started = 0, joined = 0, rc = -1;
    double total = -1;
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
    if (flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED ||
        get_number(rt, "total", &total) != 0 || total != 13) {
        fprintf(stderr, "rwlock stress mismatch round=%u workers=%d root=%d total=%.0f\n",
                round, workers, (int)flat_runtime_task_state(rt, root), total);
        goto done;
    }
    if (workers) {
        if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(rt) != 0) goto done;
        joined = 1;
    }
    rc = 0;
done:
    if (rt) {
        if (started && !joined) {
            (void)flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_ms();
            if (flat_runtime_lifecycle(rt) == FLAT_RUNTIME_STOPPED) (void)flat_runtime_workers_join(rt);
        }
        for (i = 1; i <= 14; ++i) (void)flat_runtime_task_destroy(rt, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(rt, 1);
        if (flat_runtime_destroy(rt) != 0) {
            fprintf(stderr, "rwlock stress runtime teardown failed round=%u workers=%d\n", round, workers);
            rc = -1;
        }
    }
    return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc;
    unsigned round;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    for (round = 1; round <= ROUNDS; ++round) {
        if (run_once(&bc, 0, round) != 0 || run_once(&bc, 1, round) != 0) {
            flat_fb_free(&bc);
            return 1;
        }
    }
    flat_fb_free(&bc);
    puts("runtime-rwlock-stress-ok rounds=10 operations=260 cooperative=pass workers=pass teardown=pass");
    return 0;
}
