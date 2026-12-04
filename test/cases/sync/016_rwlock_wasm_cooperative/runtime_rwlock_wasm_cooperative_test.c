#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_channel.h"
#include "flat_value.h"
#include "flat_number.h"

#include <stdio.h>
#include <string.h>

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

int main(int argc, char **argv) {
    FlatBytecode bytecode;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    uint64_t turns = 0;
    double total = -1;
    size_t i;
    int rc = 1;

    memset(&bytecode, 0, sizeof bytecode);
    if (argc != 2 || flat_fb_load_file(argv[1], &bytecode) != 0) return 2;

    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bytecode, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, root, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "single-thread RWLock integration task failed\n");
        goto done;
    }
    if (get_number(runtime, "total", &total) != 0 || total != 13) {
        fprintf(stderr, "single-thread RWLock accounting mismatch: %.0f\n", total);
        goto done;
    }
    rc = 0;

done:
    if (runtime) {
        for (i = 1; i <= 14; ++i) (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        if (flat_runtime_destroy(runtime) != 0) {
            fprintf(stderr, "single-thread RWLock runtime teardown failed\n");
            rc = 1;
        }
    }
    flat_fb_free(&bytecode);
    if (rc == 0)
        puts("rwlock-wasm-cooperative-ok readers=12 writers=1 operations=13 workers=none teardown=pass");
    return rc;
}
