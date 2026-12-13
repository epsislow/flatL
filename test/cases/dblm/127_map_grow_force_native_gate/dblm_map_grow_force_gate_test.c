#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#include <sys/stat.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_RMDIR(p) _rmdir(p)
static void test_sleep_ms(unsigned ms) { Sleep(ms); }
#else
#include <sys/stat.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0775)
#define TEST_RMDIR(p) rmdir(p)
static void test_sleep_ms(unsigned ms) { usleep((useconds_t)ms * 1000u); }
#endif

typedef struct GateHolder {
    atomic_int entered;
    atomic_int release;
    int result;
} GateHolder;

typedef struct ForceCall {
    FlatDblmRuntime *runtime;
    uint32_t db;
    int result;
    char err[128];
    int lmdb;
} ForceCall;

static void *gate_holder_main(void *opaque) {
    GateHolder *holder = (GateHolder *)opaque;
    char err[128] = {0};
    if (flat_dblm_native_enter(err, sizeof err) != 0) {
        fprintf(stderr, "gate holder enter failed: %s\n", err);
        holder->result = 1;
        atomic_store_explicit(&holder->entered, 1, memory_order_release);
        return NULL;
    }
    atomic_store_explicit(&holder->entered, 1, memory_order_release);
    while (!atomic_load_explicit(&holder->release, memory_order_acquire)) test_sleep_ms(1);
    flat_dblm_native_leave();
    return NULL;
}

static void *force_call_main(void *opaque) {
    ForceCall *call = (ForceCall *)opaque;
    call->result = flat_dblm_map_grow(call->runtime, call->db, 404,
                                     16u * 1024u * 1024u, 1, 0,
                                     call->err, sizeof call->err, &call->lmdb);
    return NULL;
}

int main(void) {
    FlatDblmRuntime a, b;
    uint32_t db_a = 0, db_b = 0, tx = 0;
    GateHolder holder;
    ForceCall force;
    FlatThread holder_thread, force_thread;
    char root[512], err[128] = {0};
    char data_file[sizeof root + 16], lock_file[sizeof root + 16];
    int lmdb = 0, failed = 0, holder_started = 0, force_started = 0, gate_rejected = 0;
#if defined(_WIN32)
    const char *tmp = getenv("TEMP");
    if (!tmp || !tmp[0]) tmp = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-map-grow-gate-%lu", tmp,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) return 1;
#else
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-map-grow-gate-%ld", tmp,
                 (long)getpid()) >= (int)sizeof root) return 1;
#endif
    if (TEST_MKDIR(root) != 0 && errno != EEXIST) { perror("mkdir"); return 1; }
    flat_dblm_runtime_init(&a);
    flat_dblm_runtime_init(&b);
    if (flat_dblm_open(&a, root, 8u * 1024u * 1024u, 262144,
                       64u * 1024u * 1024u, 0, 0, &db_a, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_open(&b, root, 0, 262144, 64u * 1024u * 1024u,
                       0, 0, &db_b, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&a, db_a, 1, 101, &tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "setup failed: %s (%d)\n", err, lmdb); failed = 1; goto done;
    }
    memset(&holder, 0, sizeof holder);
    atomic_init(&holder.entered, 0);
    atomic_init(&holder.release, 0);
    if (flat_thread_create(&holder_thread, gate_holder_main, &holder) != 0) {
        fprintf(stderr, "holder thread create failed\n"); failed = 1; goto done;
    }
    holder_started = 1;
    while (!atomic_load_explicit(&holder.entered, memory_order_acquire)) test_sleep_ms(1);
    if (holder.result) { failed = 1; goto done; }

    memset(&force, 0, sizeof force);
    force.runtime = &b;
    force.db = db_b;
    if (flat_thread_create(&force_thread, force_call_main, &force) != 0) {
        fprintf(stderr, "force thread create failed\n"); failed = 1; goto done;
    }
    force_started = 1;
    for (unsigned i = 0; i < 2000; ++i) {
        err[0] = 0;
        if (flat_dblm_native_enter(err, sizeof err) != 0) {
            if (strcmp(err, "dblm.resize.force.started") == 0) gate_rejected = 1;
            break;
        }
        flat_dblm_native_leave();
        test_sleep_ms(1);
    }
    if (!gate_rejected) {
        fprintf(stderr, "new native DBLM call was not rejected during force gate\n");
        failed = 1;
    }
    if (holder_started) atomic_store_explicit(&holder.release, 1, memory_order_release);
    if (holder_started) { if (flat_thread_join(&holder_thread) != 0) failed = 1; holder_started = 0; }
    if (force_started) { if (flat_thread_join(&force_thread) != 0) failed = 1; force_started = 0; }
    if (force.result != 0) {
        fprintf(stderr, "force mapGrow failed: %s (%d)\n", force.err, force.lmdb);
        failed = 1;
    }
    if (!failed) {
        if (flat_dblm_commit(&a, tx, 101, err, sizeof err, &lmdb) == 0 ||
            strcmp(err, "dblm.resize.force.started") != 0) {
            fprintf(stderr, "transaction was not invalidated after force: %s\n", err);
            failed = 1;
        }
    }
    if (!failed) puts("dblm-map-grow-force-gate-ok");
done:
    if (holder_started) atomic_store_explicit(&holder.release, 1, memory_order_release);
    if (holder_started) (void)flat_thread_join(&holder_thread);
    if (force_started) (void)flat_thread_join(&force_thread);
    flat_dblm_runtime_destroy(&a);
    flat_dblm_runtime_destroy(&b);
    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file) (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file) (void)remove(lock_file);
    (void)TEST_RMDIR(root);
    return failed ? 1 : 0;
}
