#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_channel.h"
#include "flat_task.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define WAIT_LIMIT 10000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; nanosleep(&ts, NULL); }
static int getv(FlatRuntime *rt, const char *name, FlatValue *v, FlatCollectionPool **c, FlatStringPool **p) {
    *c = flat_coll_create(); *p = flat_pool_create();
    if (!*c || !*p) return -1;
    memset(v, 0, sizeof *v);
    return flat_runtime_channel_var(rt, 1, 0, name, *c, *p, NULL, v);
}
static int number_is(FlatRuntime *rt, const char *name, double expected) {
    FlatValue v; FlatCollectionPool *c = NULL; FlatStringPool *p = NULL; int ok = 0;
    if (getv(rt, name, &v, &c, &p) == 0 && v.tag == VAL_NUMBER)
        ok = flat_number_as_f64(&v) == expected;
    if (c && p) { flat_value_release(c, p, &v); flat_coll_destroy(c); flat_pool_destroy(p); }
    return ok ? 0 : -1;
}
static int bool_is(FlatRuntime *rt, const char *name, int expected) {
    FlatValue v; FlatCollectionPool *c = NULL; FlatStringPool *p = NULL; int ok = 0;
    if (getv(rt, name, &v, &c, &p) == 0 && v.tag == VAL_BOOL) ok = (!!v.u.boolean) == expected;
    if (c && p) { flat_value_release(c, p, &v); flat_coll_destroy(c); flat_pool_destroy(p); }
    return ok ? 0 : -1;
}
static int string_is(FlatRuntime *rt, const char *name, const char *expected) {
    FlatValue v; FlatCollectionPool *c = NULL; FlatStringPool *p = NULL; int ok = 0;
    if (getv(rt, name, &v, &c, &p) == 0 && (v.tag == VAL_STR_INLINE || v.tag == VAL_STR_REF))
        ok = flat_value_str_equal_cstr(&v, p, expected, strlen(expected)) == 1;
    if (c && p) { flat_value_release(c, p, &v); flat_coll_destroy(c); flat_pool_destroy(p); }
    return ok ? 0 : -1;
}
static int run(const FlatBytecode *bc, int workers) {
    FlatRuntime *rt = flat_runtime_create(NULL); FlatTaskId root = 0; uint64_t turns = 0;
    size_t i; int started = 0, joined = 0, rc = -1;
    if (!rt || flat_runtime_task_create(rt, bc, NULL, &root) || root != 1 || flat_runtime_task_start(rt, root)) goto done;
    if (workers) {
        if (flat_runtime_workers_start(rt, WORKERS, 1)) goto done;
        started = 1;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState st = flat_runtime_task_state(rt, root);
            if (st == FLAT_TASK_FAILED || st == FLAT_TASK_CANCELLED) goto done;
            pause_ms();
        }
    } else if (flat_runtime_schedule(rt, root, 0, &turns)) goto done;
    if (flat_runtime_task_state(rt, root) != FLAT_TASK_COMPLETED) goto done;
    if (bool_is(rt, "concurrent_reader_ok", 1) || bool_is(rt, "writer_acquired", 1) ||
        bool_is(rt, "reader_after_writer", 1) || number_is(rt, "final_writer_order", 1) ||
        number_is(rt, "final_reader_order", 2) ||
        bool_is(rt, "try_read", 1) || bool_is(rt, "try_write", 0) ||
        string_is(rt, "poison_state", "POISONED") ||
        string_is(rt, "recovering_state", "RECOVERING") ||
        string_is(rt, "recovered_state", "UNLOCKED") ||
        string_is(rt, "abandoned_read_state", "UNLOCKED")) {
        fprintf(stderr, "rwlock assertions failed (workers=%d): poison=%d recovering=%d recovered=%d read=%d concurrent=%d writer=%d later=%d tryread=%d trywrite=%d order=%.0f/%.0f\n", workers,
                string_is(rt, "poison_state", "POISONED"),
                string_is(rt, "recovering_state", "RECOVERING"),
                string_is(rt, "recovered_state", "UNLOCKED"),
                string_is(rt, "abandoned_read_state", "UNLOCKED"),
                bool_is(rt, "concurrent_reader_ok", 1), bool_is(rt, "writer_acquired", 1),
                bool_is(rt, "reader_after_writer", 1), bool_is(rt, "try_read", 1),
                bool_is(rt, "try_write", 0),
                number_is(rt, "final_writer_order", 1), number_is(rt, "final_reader_order", 2)); goto done;
    }
    if (workers) {
        if (flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN)) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(rt)) goto done;
        joined = 1;
    }
    rc = 0;
done:
    if (rt) {
        if (started && !joined && flat_runtime_lifecycle(rt) == FLAT_RUNTIME_STOPPED) (void)flat_runtime_workers_join(rt);
        (void)flat_runtime_task_destroy(rt, 1);
        (void)flat_runtime_destroy(rt);
    }
    return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc; int rc;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc)) return 2;
    rc = run(&bc, 0) || run(&bc, 1);
    flat_fb_free(&bc);
    if (rc) return 1;
    puts("runtime-rwlock-ok readers=concurrent writer=fifo try=nonblocking state=verified cooperative=pass workers=pass");
    return 0;
}
