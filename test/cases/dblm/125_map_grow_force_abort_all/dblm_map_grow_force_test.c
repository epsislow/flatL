#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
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


typedef struct ForceWorker {
    FlatDblmRuntime runtime;
    const char *path;
    atomic_int ready;
    atomic_int proceed;
    int result;
} ForceWorker;

static void *force_worker_main(void *opaque) {
    ForceWorker *w = (ForceWorker *)opaque;
    uint32_t db = 0, tx = 0;
    char err[128] = {0};
    int lmdb = 0, rc;
    flat_dblm_runtime_init(&w->runtime);
    if (flat_dblm_open(&w->runtime, w->path, 0, 262144, 64u * 1024u * 1024u,
                       0, 0, &db, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&w->runtime, db, 1, 303, &tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "worker setup failed: %s (%d)\n", err, lmdb);
        w->result = 1;
        atomic_store_explicit(&w->ready, 1, memory_order_release);
        flat_dblm_runtime_destroy(&w->runtime);
        return NULL;
    }
    w->result = 0;
    w->runtime.transactions[0].owner_task_id = 303;
    atomic_store_explicit(&w->ready, 1, memory_order_release);
    while (!atomic_load_explicit(&w->proceed, memory_order_acquire)) test_sleep_ms(1);
    rc = flat_dblm_commit(&w->runtime, tx, 303, err, sizeof err, &lmdb);
    if (rc == 0 || strcmp(err, "dblm.resize.force.started") != 0) {
        fprintf(stderr, "worker transaction was not invalidated: rc=%d err=%s\n", rc, err);
        w->result = 1;
    }
    if (flat_dblm_close(&w->runtime, db, err, sizeof err, &lmdb) != 0) w->result = 1;
    flat_dblm_runtime_destroy(&w->runtime);
    return NULL;
}

static int expect_reason(int rc, const char *err, const char *where) {
    if (rc == 0 || strcmp(err, "dblm.resize.force.started") != 0) {
        fprintf(stderr, "%s: expected dblm.resize.force.started, got rc=%d err=%s\n",
                where, rc, err ? err : "(null)");
        return -1;
    }
    return 0;
}

int main(void) {
    FlatDblmRuntime a, b;
    ForceWorker worker;
    FlatThread worker_thread;
    uint32_t db_a = 0, db_b = 0, read_tx = 0, write_tx = 0;
    uint32_t explicit_cursor = 0, owned_cursor = 0;
    FlatDblmStorageStats stats;
    int found = 0, lmdb = 0, failed = 0, worker_started = 0;
    char root[512], err[128] = {0};
    char data_file[sizeof root + 16], lock_file[sizeof root + 16];
#if defined(_WIN32)
    const char *tmp = getenv("TEMP");
    if (!tmp || !tmp[0]) tmp = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-map-grow-force-%lu", tmp,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) return 1;
#else
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-map-grow-force-%ld", tmp,
                 (long)getpid()) >= (int)sizeof root) return 1;
#endif
    if (TEST_MKDIR(root) != 0 && errno != EEXIST) { perror("mkdir"); return 1; }
    flat_dblm_runtime_init(&a);
    flat_dblm_runtime_init(&b);
    if (flat_dblm_open(&a, root, 8u * 1024u * 1024u, 262144,
                       64u * 1024u * 1024u, 0, 0, &db_a, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_open(&b, root, 0, 262144, 64u * 1024u * 1024u,
                       0, 0, &db_b, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "open failed: %s (%d)\n", err, lmdb); return 1;
    }
    if (flat_dblm_begin(&a, db_a, 1, 101, &read_tx, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_cursor_open(&a, read_tx, 101, &explicit_cursor, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_cursor_open(&a, db_a, 101, &owned_cursor, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&a, db_a, 0, 101, &write_tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "transaction setup failed: %s (%d)\n", err, lmdb); failed = 1; goto done;
    }
    if (flat_dblm_set(&a, write_tx, 101, "force-rollback", 14,
                      "must-not-commit", 15, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "write setup failed: %s (%d)\n", err, lmdb); failed = 1; goto done;
    }
    memset(&worker, 0, sizeof worker);
    worker.path = root;
    atomic_init(&worker.ready, 0);
    atomic_init(&worker.proceed, 0);
    if (flat_thread_create(&worker_thread, force_worker_main, &worker) != 0) {
        fprintf(stderr, "worker thread create failed\n"); failed = 1; goto done;
    }
    worker_started = 1;
    while (!atomic_load_explicit(&worker.ready, memory_order_acquire)) test_sleep_ms(1);
    if (worker.result) { failed = 1; atomic_store_explicit(&worker.proceed, 1, memory_order_release); goto done; }
    if (flat_dblm_map_grow(&b, db_b, 202, 16u * 1024u * 1024u, 1, 0,
                           err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "force mapGrow failed: %s (%d)\n", err, lmdb); failed = 1;
    }
    atomic_store_explicit(&worker.proceed, 1, memory_order_release);
    if (worker_started) {
        if (flat_thread_join(&worker_thread) != 0 || worker.result) failed = 1;
        worker_started = 0;
    }
    if (failed) goto done;
    if (expect_reason(flat_dblm_commit(&a, read_tx, 101, err, sizeof err, &lmdb), err, "commit invalidated read txn") != 0) failed = 1;
    err[0] = 0;
    if (expect_reason(flat_dblm_cursor_close(&a, explicit_cursor, 101, err, sizeof err, &lmdb), err, "close invalidated explicit cursor") != 0) failed = 1;
    if (expect_reason(flat_dblm_commit(&a, write_tx, 101, err, sizeof err, &lmdb), err,
                      "commit invalidated write txn") != 0) failed = 1;
    err[0] = 0;
    if (flat_dblm_has(&b, db_b, 202, "force-rollback", 14,
                      &found, err, sizeof err, &lmdb) != 0 || found) {
        fprintf(stderr, "force did not roll back write transaction: %s (%d) found=%d\n",
                err, lmdb, found); failed = 1;
    }
    if (flat_dblm_storage_stats(&b, db_b, &stats, err, sizeof err, &lmdb) != 0 ||
        stats.map_size < 16u * 1024u * 1024u) {
        fprintf(stderr, "map size not grown: %s (%d)\n", err, lmdb); failed = 1;
    }
    if (!failed) puts("dblm-map-grow-force-ok");
done:
    if (worker_started) {
        atomic_store_explicit(&worker.proceed, 1, memory_order_release);
        (void)flat_thread_join(&worker_thread);
        if (worker.result) failed = 1;
    }
    flat_dblm_runtime_destroy(&a);
    flat_dblm_runtime_destroy(&b);
    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file) (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file) (void)remove(lock_file);
    (void)TEST_RMDIR(root);
    return failed ? 1 : 0;
}
