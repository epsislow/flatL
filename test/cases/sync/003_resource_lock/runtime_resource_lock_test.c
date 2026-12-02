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
#define TASK_COUNT 28
#define WORKERS 4

static void pause_one_ms(void) {
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
}

static int get_value(FlatRuntime *runtime, const char *name, FlatValue *out,
                     FlatCollectionPool **out_coll, FlatStringPool **out_pool) {
    FlatCollectionPool *coll = flat_coll_create();
    FlatStringPool *pool = flat_pool_create();
    if (!coll || !pool) goto fail;
    memset(out, 0, sizeof *out);
    if (flat_runtime_channel_var(runtime, 1, 0, name, coll, pool, NULL, out) == 0) {
        *out_coll = coll;
        *out_pool = pool;
        return 0;
    }
fail:
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return -1;
}

static int get_number(FlatRuntime *runtime, const char *name, double *out) {
    FlatValue value;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    int rc = -1;
    if (get_value(runtime, name, &value, &coll, &pool) == 0 && value.tag == VAL_NUMBER) {
        *out = flat_number_as_f64(&value);
        rc = 0;
    }
    if (coll && pool) {
        flat_value_release(coll, pool, &value);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    return rc;
}

static int get_bool(FlatRuntime *runtime, const char *name, int *out) {
    FlatValue value;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    int rc = -1;
    if (get_value(runtime, name, &value, &coll, &pool) == 0 && value.tag == VAL_BOOL) {
        *out = value.u.boolean != 0;
        rc = 0;
    }
    if (coll && pool) {
        flat_value_release(coll, pool, &value);
        flat_coll_destroy(coll);
        flat_pool_destroy(pool);
    }
    return rc;
}


static int expect_task_panic(FlatRuntime *runtime, FlatTaskId id, const char *expected) {
    FlatVmResult result;
    if (!runtime || !expected || flat_runtime_task_result(runtime, id, &result) != 0 ||
        result.termination != FLAT_TERM_PANIC || !strstr(result.diagnostic, expected)) {
        fprintf(stderr, "resource-lock task %u expected PANIC %s, got termination=%d diagnostic='%s'\n",
                (unsigned)id, expected,
                runtime && flat_runtime_task_result(runtime, id, &result) == 0 ? (int)result.termination : -1,
                runtime && flat_runtime_task_result(runtime, id, &result) == 0 ? result.diagnostic : "<none>");
        return -1;
    }
    return 0;
}

static void cleanup_runtime(FlatRuntime *runtime, int workers_started, int workers_joined) {
    size_t i;
    if (!runtime) return;
    (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (workers_started && !workers_joined &&
        flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
        (void)flat_runtime_workers_join(runtime);
    for (i = 1; i <= TASK_COUNT; ++i)
        (void)flat_runtime_task_destroy(runtime, (FlatTaskId)i);
    (void)flat_runtime_channel_destroy(runtime, 1);
    (void)flat_runtime_destroy(runtime);
}

static int verify_runtime(FlatRuntime *runtime) {
    int overlap = 0, disjoint = 0, namespace_ok = 0, string_key = 0;
    int queued_try = 1, partial_102 = 0, partial_103 = 1;
    int atomic_busy = 1, atomic_free = 0, cleanup = 0;
    int is_locked_before = 1, has_lock_before = 1, is_locked_held = 0;
    int has_lock_held = 0, other_has_lock = 1, other_sees_locked = 0, is_locked_after = 1;
    double counter = -1;
    if (get_bool(runtime, "overlap_acquired", &overlap) != 0 ||
        get_bool(runtime, "disjoint_ok", &disjoint) != 0 ||
        get_bool(runtime, "namespace_ok", &namespace_ok) != 0 ||
        get_bool(runtime, "string_key_ok", &string_key) != 0 ||
        get_bool(runtime, "queued_try_busy", &queued_try) != 0 ||
        get_bool(runtime, "partial_102_ok", &partial_102) != 0 ||
        get_bool(runtime, "partial_103_busy", &partial_103) != 0 ||
        get_bool(runtime, "atomic_try_busy", &atomic_busy) != 0 ||
        get_bool(runtime, "atomic_second_free", &atomic_free) != 0 ||
        get_bool(runtime, "cleanup_released", &cleanup) != 0 ||
        get_bool(runtime, "is_locked_before", &is_locked_before) != 0 ||
        get_bool(runtime, "has_lock_before", &has_lock_before) != 0 ||
        get_bool(runtime, "is_locked_held", &is_locked_held) != 0 ||
        get_bool(runtime, "has_lock_held", &has_lock_held) != 0 ||
        get_bool(runtime, "other_has_lock", &other_has_lock) != 0 ||
        get_bool(runtime, "other_sees_locked", &other_sees_locked) != 0 ||
        get_bool(runtime, "is_locked_after", &is_locked_after) != 0 ||
        get_number(runtime, "counter", &counter) != 0) return -1;
    if (!overlap || !disjoint || !namespace_ok || !string_key || queued_try ||
        !partial_102 || partial_103 || atomic_busy || !atomic_free ||
        !cleanup || counter != 8 || is_locked_before || has_lock_before ||
        !is_locked_held || !has_lock_held || other_has_lock || !other_sees_locked ||
        is_locked_after) {
        fprintf(stderr, "resource-lock data mismatch overlap=%d disjoint=%d namespace=%d string=%d queuedTry=%d partial=%d/%d atomic=%d/%d cleanup=%d probes=%d/%d/%d/%d/%d/%d/%d counter=%.0f\n",
                overlap, disjoint, namespace_ok, string_key, queued_try,
                partial_102, partial_103, atomic_busy, atomic_free, cleanup,
                is_locked_before, has_lock_before, is_locked_held, has_lock_held,
                other_has_lock, other_sees_locked, is_locked_after, counter);
        return -1;
    }
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 4) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 5) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 6) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 7) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 8) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 9) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 10) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 11) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 12) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 13) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 14) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 15) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 16) != FLAT_TASK_FAILED ||
        flat_runtime_task_state(runtime, 17) != FLAT_TASK_FAILED) {
        fprintf(stderr, "resource-lock expected task states mismatch\n");
        return -1;
    }
    if (expect_task_panic(runtime, 12, "sync.rl.unlock.not-owner") != 0 ||
        expect_task_panic(runtime, 13, "sync.rl.key.duplicate") != 0 ||
        expect_task_panic(runtime, 14, "sync.rl.close.referenced") != 0 ||
        expect_task_panic(runtime, 15, "sync.rl.close.busy") != 0 ||
        expect_task_panic(runtime, 16, "sync.rl.lock.recursive") != 0 ||
        expect_task_panic(runtime, 17, "sync.rl.wait.channel-transaction") != 0) return -1;
    {
        FlatTaskState a = flat_runtime_task_state(runtime, 18);
        FlatTaskState b = flat_runtime_task_state(runtime, 19);
        if (!((a == FLAT_TASK_COMPLETED && b == FLAT_TASK_FAILED) ||
              (a == FLAT_TASK_FAILED && b == FLAT_TASK_COMPLETED))) {
            fprintf(stderr, "resource-lock deadlock states mismatch: %d %d\n", (int)a, (int)b);
            return -1;
        }
        if (expect_task_panic(runtime, a == FLAT_TASK_FAILED ? 18 : 19,
                              "sync.rl.deadlock") != 0) return -1;
    }
    for (int i = 20; i <= 27; ++i) {
        if (flat_runtime_task_state(runtime, (FlatTaskId)i) != FLAT_TASK_COMPLETED) {
            fprintf(stderr, "resource-lock worker %d did not complete\n", i);
            return -1;
        }
    }
    return 0;
}

static int run_program(const FlatBytecode *bc, int worker_mode) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    uint64_t turns = 0;
    size_t i;
    FlatTaskId root = 0;
    int workers_started = 0, workers_joined = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        root != 1 || flat_runtime_task_start(runtime, root) != 0) goto done;
    if (worker_mode) {
        if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) goto done;
        workers_started = 1;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED; ++i) {
            if (flat_runtime_task_state(runtime, 1) == FLAT_TASK_FAILED ||
                flat_runtime_task_state(runtime, 1) == FLAT_TASK_CANCELLED) break;
            pause_one_ms();
        }
    } else if (flat_runtime_schedule(runtime, 1, 0, &turns) != 0) goto done;
    if (flat_runtime_task_state(runtime, 1) != FLAT_TASK_COMPLETED || verify_runtime(runtime) != 0)
        goto done;
    if (worker_mode) {
        if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
            flat_runtime_workers_join(runtime) != 0) goto done;
        workers_joined = 1;
    }
    rc = 0;
done:
    cleanup_runtime(runtime, workers_started, workers_joined);
    return rc;
}

static int run_one_shot(const FlatBytecode *bc) {
    FlatVmResult result;
    memset(&result, 0, sizeof result);
    if (!bc || flat_runtime_run_scheduled(bc, NULL, &result) != 0 ||
        result.state != FLAT_VM_COMPLETED || result.exit_code != 0) {
        fprintf(stderr, "resource-lock one-shot failed state=%d exit=%d diagnostic=%s\n",
                (int)result.state, result.exit_code, result.diagnostic);
        return -1;
    }
    return 0;
}

static FlatBytecode g_program, g_one_shot, g_example;
int main(int argc, char **argv) {
    int rc = 0;
    memset(&g_program, 0, sizeof g_program);
    memset(&g_one_shot, 0, sizeof g_one_shot);
    memset(&g_example, 0, sizeof g_example);
    if (argc != 4 || flat_fb_load_file(argv[1], &g_program) != 0 ||
        flat_fb_load_file(argv[2], &g_one_shot) != 0 ||
        flat_fb_load_file(argv[3], &g_example) != 0) return 2;
    if (run_program(&g_program, 0) != 0) rc = 1;
    if (rc == 0 && run_program(&g_program, 1) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&g_one_shot) != 0) rc = 1;
    if (rc == 0 && run_one_shot(&g_example) != 0) rc = 1;
    flat_fb_free(&g_example);
    flat_fb_free(&g_one_shot);
    flat_fb_free(&g_program);
    if (rc != 0) return rc;
    puts("runtime-resource-lock-ok atomic=all-or-none disjoint=progress namespace=isolated typed-keys=distinct partial-unlock=pass cleanup=handoff workers=serialized oneshot=cleanup fleditor-example=pass");
    return 0;
}
