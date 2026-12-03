#include "flat_channel.h"
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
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
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    uint64_t turns = 0;
    double ids[5] = {0}, wg_total = 0, wg_completed = 0, once_calls = 0, atomic_total = 0;
    const char *names[] = {"mutex_id", "resource_id", "group_id", "once_id", "atomic_id"};
    size_t i;
    int rc = 1;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, root, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "single-thread sync integration task failed\n");
        goto done;
    }
    for (i = 0; i < 5; ++i) {
        size_t j;
        if (get_number(runtime, names[i], &ids[i]) != 0 || ids[i] <= 0) goto done;
        for (j = 0; j < i; ++j) if (ids[j] == ids[i]) goto done;
    }
    if (get_number(runtime, "wg_total", &wg_total) != 0 ||
        get_number(runtime, "wg_completed", &wg_completed) != 0 ||
        get_number(runtime, "once_calls", &once_calls) != 0 ||
        get_number(runtime, "atomic_total", &atomic_total) != 0 ||
        wg_total != 4 || wg_completed != 4 || once_calls != 1 || atomic_total != 5) {
        fprintf(stderr, "single-thread sync integration values mismatch\n");
        goto done;
    }
    rc = 0;
done:
    if (runtime) {
        for (i = 1; i <= 5; ++i) (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        if (flat_runtime_destroy(runtime) != 0) rc = 1;
    }
    flat_fb_free(&bc);
    if (rc == 0) puts("sync-wasm-cooperative-ok primitives=mx,nl,rl,wg,oc,at tasks=4 workers=none");
    return rc;
}
