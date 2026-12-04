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

static int get_bool(FlatRuntime *runtime, const char *name, int expected) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool &&
        flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_BOOL && value.u.boolean == expected)
        rc = 0;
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
    double generation = -1;
    size_t i;
    const char *keys[] = {"first_1", "first_2", "second_1", "second_2"};
    int rc = 1;

    memset(&bytecode, 0, sizeof bytecode);
    if (argc != 2 || flat_fb_load_file(argv[1], &bytecode) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bytecode, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, root, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "single-thread Barrier integration task failed\n");
        goto done;
    }
    if (get_number(runtime, "generation", &generation) != 0 || generation != 2) {
        fprintf(stderr, "single-thread Barrier generation/state mismatch: %.0f\n", generation);
        goto done;
    }
    for (i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        if (get_bool(runtime, keys[i], 1) != 0) {
            fprintf(stderr, "single-thread Barrier arrival result mismatch for %s\n", keys[i]);
            goto done;
        }
    }
    rc = 0;

done:
    if (runtime) {
        for (i = 1; i <= 4; ++i) (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        if (flat_runtime_destroy(runtime) != 0) {
            fprintf(stderr, "single-thread Barrier runtime teardown failed\n");
            rc = 1;
        }
    }
    flat_fb_free(&bytecode);
    if (rc == 0)
        puts("barrier-wasm-cooperative-ok participants=2 generations=2 arrivals=4 workers=none teardown=pass");
    return rc;
}
