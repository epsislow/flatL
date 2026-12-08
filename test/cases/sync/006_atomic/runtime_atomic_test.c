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
    if (coll && pool && flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_NUMBER) { *out = flat_number_as_f64(&value); rc = 0; }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll); flat_pool_destroy(pool); return rc;
}

static int get_bool(FlatRuntime *runtime, const char *name, int *out) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    FlatValue value;
    int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, &value) == 0 &&
        value.tag == VAL_BOOL) { *out = value.u.boolean != 0; rc = 0; }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll); flat_pool_destroy(pool); return rc;
}

static int run_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    size_t i;
    FlatTaskId root = 0;
    uint64_t turns = 0;
    int rc = -1, joined = 0;
    double stored = 0, added = 0, swapped = 0, final_value = 0, concurrent_total = 0;
    int swap_if_ok = 0, swap_if_miss = 1;
    FlatVmResult result;
    memset(&result, 0, sizeof result);
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0) goto done;
    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState state = flat_runtime_task_state(runtime, 1);
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) break;
            pause_one_ms();
        }
        if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED) goto done;
        if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_one_ms();
        if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(runtime) != 0) goto done;
        joined = 1;
    } else if (flat_runtime_schedule(runtime, 1, 0, &turns) != 0 ||
               flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED) goto done;
    if (get_number(runtime, "stored", &stored) != 0 || get_number(runtime, "added", &added) != 0 ||
        get_number(runtime, "swapped", &swapped) != 0 || get_number(runtime, "final_value", &final_value) != 0 ||
        get_number(runtime, "concurrent_total", &concurrent_total) != 0 ||
        get_bool(runtime, "swap_if_ok", &swap_if_ok) != 0 ||
        get_bool(runtime, "swap_if_miss", &swap_if_miss) != 0 ||
        stored != 5 || added != 3 || swapped != 3 || !swap_if_ok || swap_if_miss ||
        final_value != 20 || concurrent_total != 1000) {
        fprintf(stderr, "Atomic result mismatch worker=%d stored=%.0f added=%.0f swapped=%.0f swap_if_ok=%d swap_if_miss=%d final=%.0f concurrent=%.0f\n",
                worker_mode, stored, added, swapped, swap_if_ok, swap_if_miss, final_value, concurrent_total);
        goto done;
    }
    rc = 0;
done:
    if (runtime) {
        if (worker_mode && !joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        (void)flat_runtime_task_destroy(runtime, 1);
        for (i = 2; i <= 5; ++i) (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int expect_panic(const FlatBytecode *bc, const char *diagnostic) {
    FlatVmResult result;
    int rc;
    memset(&result, 0, sizeof result);
    rc = flat_runtime_run_scheduled(bc, NULL, &result);
    if (result.termination != FLAT_TERM_PANIC || !strstr(result.diagnostic, diagnostic)) {
        fprintf(stderr, "Expected PANIC %s; rc=%d term=%d diagnostic=%s\n",
                diagnostic, rc, (int)result.termination, result.diagnostic);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    FlatBytecode main_bc, overflow_bc, type_bc;
    int rc = 0;
    memset(&main_bc, 0, sizeof main_bc); memset(&overflow_bc, 0, sizeof overflow_bc);
    memset(&type_bc, 0, sizeof type_bc);
    if (argc != 4 || flat_fb_load_file(argv[1], &main_bc) != 0 ||
        flat_fb_load_file(argv[2], &overflow_bc) != 0 || flat_fb_load_file(argv[3], &type_bc) != 0) return 2;
    if (run_program(&main_bc, 0) != 0 || run_program(&main_bc, 1) != 0 ||
        expect_panic(&overflow_bc, "sync.atAdd.overflow") != 0 ||
        expect_panic(&type_bc, "sync.atCreate.args") != 0) rc = 1;
    flat_fb_free(&type_bc); flat_fb_free(&overflow_bc); flat_fb_free(&main_bc);
    if (rc != 0) return rc;
    puts("runtime-atomic-ok cooperative=pass workers=pass linearizable=pass overflow=checked integer-domain=checked");
    return 0;
}
