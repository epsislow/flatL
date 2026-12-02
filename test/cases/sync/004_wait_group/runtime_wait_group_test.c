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
#define TASK_LIMIT 24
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
    if (coll && pool) {
        flat_value_release(coll, pool, &value);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    } else {
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    return rc;
}

static int expect_panic(FlatRuntime *runtime, FlatTaskId id, const char *reason) {
    FlatVmResult result;
    if (flat_runtime_task_result(runtime, id, &result) != 0 ||
        result.termination != FLAT_TERM_PANIC || !strstr(result.diagnostic, reason)) {
        fprintf(stderr, "WaitGroup task %u expected PANIC %s; got diagnostic='%s'\n",
                (unsigned)id, reason,
                flat_runtime_task_result(runtime, id, &result) == 0 ?
                    result.diagnostic : "<unavailable>");
        return -1;
    }
    return 0;
}

static int wait_root(FlatRuntime *runtime, FlatTaskId root, int worker_mode) {
    size_t i;
    uint64_t turns = 0;
    int started = 0, joined = 0, rc = -1;
    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) return -1;
        started = 1;
        for (i = 0; i < WAIT_LIMIT; ++i) {
            FlatTaskState state = flat_runtime_task_state(runtime, root);
            if (state == FLAT_TASK_COMPLETED) { rc = 0; break; }
            if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) break;
            pause_one_ms();
        }
    } else {
        rc = flat_runtime_schedule(runtime, 1, 0, &turns);
    }
    if (rc == 0 && flat_runtime_task_state(runtime, root) == FLAT_TASK_COMPLETED) {
        if (worker_mode) {
            if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0)
                rc = -1;
            for (i = 0; rc == 0 && i < WAIT_LIMIT &&
                 flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_one_ms();
            if (rc == 0 &&
                (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
                 flat_runtime_workers_join(runtime) != 0)) rc = -1;
            else if (rc == 0) joined = 1;
        }
    } else rc = -1;
    if (started && !joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    return rc;
}

static int run_main_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    double total, completed, failed, cancelled, panicked, terminal, empty;
    double waiter_one, waiter_two, duplicate_count;
    int rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        wait_root(runtime, root, worker_mode) != 0) goto done;
    if (get_number(runtime, "total", &total) != 0 ||
        get_number(runtime, "completed", &completed) != 0 ||
        get_number(runtime, "failed", &failed) != 0 ||
        get_number(runtime, "cancelled", &cancelled) != 0 ||
        get_number(runtime, "panicked", &panicked) != 0 ||
        get_number(runtime, "terminal_completed", &terminal) != 0 ||
        get_number(runtime, "empty_total", &empty) != 0 ||
        get_number(runtime, "waiter_one", &waiter_one) != 0 ||
        get_number(runtime, "waiter_two", &waiter_two) != 0 ||
        get_number(runtime, "duplicate_count", &duplicate_count) != 0) goto done;
    if (total != 3 || completed != 1 || failed != 2 || cancelled != 0 ||
        panicked != 1 || terminal != 1 || empty != 0 ||
        waiter_one != 1 || waiter_two != 1 || duplicate_count != 1) {
        fprintf(stderr, "WaitGroup summary mismatch total=%.0f completed=%.0f failed=%.0f cancelled=%.0f panicked=%.0f terminal=%.0f empty=%.0f waiters=%.0f/%.0f duplicate=%.0f\n",
                total, completed, failed, cancelled, panicked, terminal, empty,
                waiter_one, waiter_two, duplicate_count);
        goto done;
    }
    if (flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 9) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 10) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 12) != FLAT_TASK_FAILED ||
        expect_panic(runtime, 4, "sync.wg.wait.not-closed") != 0 ||
        expect_panic(runtime, 9, "sync.wg.add.closed") != 0 ||
        expect_panic(runtime, 10, "sync.wg.wait.not-closed") != 0 ||
        expect_panic(runtime, 12, "sync.wg.task.duplicate") != 0) goto done;
    rc = 0;
done:
    if (runtime) {
        for (i = 1; i <= TASK_LIMIT; ++i)
            (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int run_cancel_program(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    double cancelled = -1, completed = -1;
    int started = 0, joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) goto done;
    started = 1;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_WAITING &&
            flat_runtime_task_state(runtime, 2) == FLAT_TASK_WAITING &&
            flat_runtime_task_state(runtime, 3) == FLAT_TASK_WAITING) break;
        pause_one_ms();
    }
    if (i == WAIT_LIMIT ||
        flat_runtime_task_cancel(runtime, 3) != 0 ||
        flat_runtime_task_cancel(runtime, 2) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i) pause_one_ms();
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_CANCELLED ||
        get_number(runtime, "cancelled", &cancelled) != 0 ||
        get_number(runtime, "completed", &completed) != 0 ||
        cancelled != 1 || completed != 0) goto done;
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    joined = 1; rc = 0;
done:
    if (runtime) {
        if (started && !joined && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        for (i = 1; i <= TASK_LIMIT; ++i)
            (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int run_edge_program(const FlatBytecode *bc) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    size_t i;
    uint64_t turns = 0;
    double unknown_total, unknown_completed, duplicate_total, close_total;
    double self_failed, self_panicked, channel_failed, channel_panicked;
    int rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_schedule(runtime, 1, 0, &turns) != 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) goto done;
    if (get_number(runtime, "unknown_total", &unknown_total) != 0 ||
        get_number(runtime, "unknown_completed", &unknown_completed) != 0 ||
        get_number(runtime, "duplicate_total", &duplicate_total) != 0 ||
        get_number(runtime, "close_total", &close_total) != 0 ||
        get_number(runtime, "self_failed", &self_failed) != 0 ||
        get_number(runtime, "self_panicked", &self_panicked) != 0 ||
        get_number(runtime, "channel_failed", &channel_failed) != 0 ||
        get_number(runtime, "channel_panicked", &channel_panicked) != 0) goto done;
    if (unknown_total != 1 || unknown_completed != 1 || duplicate_total != 1 ||
        close_total != 0 || self_failed != 1 || self_panicked != 1 ||
        channel_failed != 1 || channel_panicked != 1) goto done;
    if (flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 5) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 6) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 7) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 8) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 9) != FLAT_TASK_FAILED ||
        expect_panic(runtime, 3, "sync.wg.task.invalid") != 0 ||
        expect_panic(runtime, 5, "sync.wg.task.duplicate") != 0 ||
        expect_panic(runtime, 6, "sync.wg.close.already-closed") != 0 ||
        expect_panic(runtime, 7, "sync.wg.wait.self") != 0 ||
        expect_panic(runtime, 8, "sync.wg.wait.channel-transaction") != 0 ||
        expect_panic(runtime, 9, "sync.wg.handle.invalid") != 0) goto done;
    rc = 0;
done:
    if (runtime) {
        for (i = 1; i <= TASK_LIMIT; ++i)
            (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
        (void)flat_runtime_channel_destroy(runtime, 1);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

static int run_one_shot(const FlatBytecode *bc) {
    FlatVmResult result;
    memset(&result, 0, sizeof result);
    if (!bc || flat_runtime_run_scheduled(bc, NULL, &result) != 0 ||
        result.state != FLAT_VM_COMPLETED || result.exit_code != 0) {
        fprintf(stderr, "WaitGroup example failed state=%d exit=%d diagnostic=%s\n",
                (int)result.state, result.exit_code, result.diagnostic);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    static FlatBytecode main_program, cancel_program, edge_program, source_example, editor_example;
    int rc = 0;
    memset(&main_program, 0, sizeof main_program);
    memset(&cancel_program, 0, sizeof cancel_program);
    memset(&edge_program, 0, sizeof edge_program);
    memset(&source_example, 0, sizeof source_example);
    memset(&editor_example, 0, sizeof editor_example);
    if (argc != 6 || flat_fb_load_file(argv[1], &main_program) != 0 ||
        flat_fb_load_file(argv[2], &cancel_program) != 0 ||
        flat_fb_load_file(argv[3], &edge_program) != 0 ||
        flat_fb_load_file(argv[4], &source_example) != 0 ||
        flat_fb_load_file(argv[5], &editor_example) != 0) return 2;
    if (run_main_program(&main_program, 0) != 0) rc = 1;
    if (rc == 0 && run_main_program(&main_program, 1) != 0) rc = 1;
    if (rc == 0 && run_cancel_program(&cancel_program) != 0) rc = 1;
    if (rc == 0 && run_edge_program(&edge_program) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&source_example) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&editor_example) != 0) rc = 1;
    flat_fb_free(&editor_example);
    flat_fb_free(&source_example);
    flat_fb_free(&edge_program);
    flat_fb_free(&cancel_program);
    flat_fb_free(&main_program);
    if (rc != 0) return rc;
    puts("runtime-wait-group-ok terminal=all outcomes=reported add=atomic close=sealed empty=immediate multi-waiter=woken workers=pass cancel=waiter-removed+task-counted edge-panics=pass examples=pass");
    return 0;
}
