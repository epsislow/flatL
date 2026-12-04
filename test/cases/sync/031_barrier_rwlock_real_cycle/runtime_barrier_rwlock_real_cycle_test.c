#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_channel.h"
#include "flat_task.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define WAIT_LIMIT 20000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int string_is(FlatRuntime *rt, const char *name, const char *expected) {
    FlatCollectionPool *c = flat_coll_create(); FlatStringPool *p = flat_pool_create();
    FlatValue v; int ok = 0; memset(&v, 0, sizeof v);
    if (c && p && flat_runtime_channel_var(rt, 1, 0, name, c, p, NULL, &v) == 0 &&
        (v.tag == VAL_STR_INLINE || v.tag == VAL_STR_REF))
        ok = flat_value_str_equal_cstr(&v, p, expected, strlen(expected)) == 1;
    if (c && p) flat_value_release(c, p, &v);
    flat_coll_destroy(c); flat_pool_destroy(p);
    return ok ? 0 : -1;
}
static int verify(FlatRuntime *rt) {
    FlatVmResult result;
    if (flat_runtime_task_state(rt, 2) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(rt, 3) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "barrier/rw cycle states mismatch: owner=%d waiter=%d\n",
            (int)flat_runtime_task_state(rt, 2), (int)flat_runtime_task_state(rt, 3));
        return -1;
    }
    memset(&result, 0, sizeof result);
    if (flat_runtime_task_result(rt, 2, &result) != 0 ||
        result.termination != FLAT_TERM_PANIC ||
        !strstr(result.diagnostic, "sync.br.deadlock")) {
        fprintf(stderr, "expected sync.br.deadlock, got '%s'\n", result.diagnostic);
        return -1;
    }
    if (string_is(rt, "barrier_state", "BROKEN") != 0) {
        fprintf(stderr, "barrier did not become BROKEN\n");
        return -1;
    }
    return 0;
}
static int run(const FlatBytecode *bc, int workers) {
    FlatRuntime *rt = flat_runtime_create(NULL); FlatTaskId root = 0;
    uint64_t turns = 0; size_t i; int started = 0, joined = 0, rc = -1;
    if (!rt || flat_runtime_task_create(rt, bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(rt, root) != 0) goto done;
    if (workers) {
        if (flat_runtime_workers_start(rt, WORKERS, 1) != 0) goto done;
        started = 1;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState st = flat_runtime_task_state(rt, 1);
            if (st == FLAT_TASK_FAILED || st == FLAT_TASK_CANCELLED) goto done;
            pause_ms();
        }
    } else {
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i) {
            if (flat_runtime_schedule(rt, 1, 0, &turns) != 0) goto done;
            if (flat_runtime_task_state(rt, 1) == FLAT_TASK_FAILED) goto done;
        }
    }
    if (flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED || verify(rt) != 0) goto done;
    if (workers) {
        if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(rt) != 0) goto done;
        joined = 1;
    }
    rc = 0;
done:
    if (rt) {
        if (started && !joined) {
            (void)flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
            if (flat_runtime_lifecycle(rt) == FLAT_RUNTIME_STOPPED) (void)flat_runtime_workers_join(rt);
        }
        for (i = 1; i <= 3; ++i) (void)flat_runtime_task_destroy(rt, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(rt, 1);
        if (flat_runtime_destroy(rt) != 0) rc = -1;
    }
    return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc; unsigned round; int rc = 0; memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    for (round = 0; round < 10; ++round) {
        if (run(&bc, 0) != 0 || run(&bc, 1) != 0) { rc = 1; break; }
    }
    flat_fb_free(&bc);
    if (rc) return 1;
    puts("barrier-rwlock-real-cycle-ok diagnostic=sync.br.deadlock survivor=completed cooperative=pass workers=pass");
    return 0;
}
