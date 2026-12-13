#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

typedef struct {
    FlatDblmRuntime runtime;
    FlatThread thread;
    const char *path;
    atomic_int ready;
    atomic_int started_before_resize;
    atomic_int *resize_done;
    unsigned delay_ms;
    unsigned hold_ms;
    int result;
} Worker;

static void *hold_read_transaction(void *opaque) {
    Worker *w = (Worker *)opaque;
    uint32_t db = 0, tx = 0;
    char err[128] = {0};
    int lmdb = 0;
    flat_dblm_runtime_init(&w->runtime);
    if (flat_dblm_open(&w->runtime, w->path, 0, 262144, 64u * 1024u * 1024u,
                       0, 0, &db, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&w->runtime, db, 1, 202, &tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "worker setup failed: %s (%d)\n", err, lmdb);
        w->result = 1;
        atomic_store_explicit(&w->ready, 1, memory_order_release);
        flat_dblm_runtime_destroy(&w->runtime);
        return NULL;
    }
    if (w->resize_done && !atomic_load_explicit(w->resize_done, memory_order_acquire))
        atomic_store_explicit(&w->started_before_resize, 1, memory_order_release);
    atomic_store_explicit(&w->ready, 1, memory_order_release);
    if (w->delay_ms) test_sleep_ms(w->delay_ms);
    test_sleep_ms(w->hold_ms);
    if (flat_dblm_commit(&w->runtime, tx, 202, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "worker commit failed: %s (%d)\n", err, lmdb);
        w->result = 1;
    }
    if (flat_dblm_close(&w->runtime, db, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "worker close failed: %s (%d)\n", err, lmdb);
        w->result = 1;
    }
    flat_dblm_runtime_destroy(&w->runtime);
    return NULL;
}

int main(void) {
    FlatDblmRuntime runtime;
    Worker worker, late_worker;
    uint32_t db = 0;
    FlatDblmStorageStats stats;
    char root[512], err[128] = {0};
    char data_file[sizeof root + 16], lock_file[sizeof root + 16];
    const char *temp_root;
    int lmdb = 0, failed = 0, late_created = 0;
    atomic_int resize_done;
    struct stat st;
#if defined(_WIN32)
    temp_root = getenv("TEMP");
    if (!temp_root || !temp_root[0]) temp_root = getenv("TMP");
    if (!temp_root || !temp_root[0]) temp_root = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-map-grow-wait-%lu", temp_root,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) return 1;
#else
    temp_root = getenv("TMPDIR");
    if (!temp_root || !temp_root[0]) temp_root = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-map-grow-wait-%ld", temp_root,
                 (long)getpid()) >= (int)sizeof root) return 1;
#endif
    if (TEST_MKDIR(root) != 0 && errno != EEXIST) { perror("mkdir"); return 1; }
    if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode)) return 1;
    flat_dblm_runtime_init(&runtime);
    if (flat_dblm_open(&runtime, root, 8u * 1024u * 1024u, 262144,
                       64u * 1024u * 1024u, 0, 0, &db, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "main open failed: %s (%d)\n", err, lmdb); return 1;
    }
    memset(&worker, 0, sizeof worker);
    worker.path = root;
    atomic_init(&worker.ready, 0);
    atomic_init(&resize_done, 0);
    worker.delay_ms = 0;
    worker.hold_ms = 180;
    if (flat_thread_create(&worker.thread, hold_read_transaction, &worker) != 0) {
        fprintf(stderr, "worker thread create failed\n"); return 1;
    }
    while (!atomic_load_explicit(&worker.ready, memory_order_acquire)) test_sleep_ms(1);
    if (worker.result) failed = 1;
    memset(&late_worker, 0, sizeof late_worker);
    late_worker.path = root;
    late_worker.delay_ms = 50;
    late_worker.hold_ms = 220;
    late_worker.resize_done = &resize_done;
    atomic_init(&late_worker.ready, 0);
    atomic_init(&late_worker.started_before_resize, 0);
    if (flat_thread_create(&late_worker.thread, hold_read_transaction, &late_worker) != 0) {
        fprintf(stderr, "late worker thread create failed\n"); failed = 1;
    } else late_created = 1;

    /* The first wait must time out without changing the map. */
    if (!failed && flat_dblm_map_grow(&runtime, db, 101, 16u * 1024u * 1024u,
                                     2, 10, err, sizeof err, &lmdb) == 0) {
        fprintf(stderr, "expected mapGrow timeout\n"); failed = 1;
    } else if (!failed && strcmp(err, "dblm.mapGrow.timeout") != 0) {
        fprintf(stderr, "unexpected timeout result: %s (%d)\n", err, lmdb); failed = 1;
    }
    err[0] = 0;
    if (!failed && (flat_dblm_storage_stats(&runtime, db, &stats, err, sizeof err, &lmdb) != 0 ||
                    stats.map_size != 8u * 1024u * 1024u)) {
        fprintf(stderr, "timeout changed map size: %s (%d, size=%llu)\n",
                err, lmdb, (unsigned long long)stats.map_size); failed = 1;
    }
    if (!failed && flat_dblm_map_grow(&runtime, db, 101, 16u * 1024u * 1024u,
                                     2, 3000, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "wait mapGrow failed: %s (%d)\n", err, lmdb); failed = 1;
    }
    atomic_store_explicit(&resize_done, 1, memory_order_release);
    if (!failed && !atomic_load_explicit(&late_worker.started_before_resize, memory_order_acquire)) {
        fprintf(stderr, "new transaction did not start while wait mode was waiting\n"); failed = 1;
    }
    if (flat_thread_join(&worker.thread) != 0 || worker.result) failed = 1;
    if (late_created &&
        (flat_thread_join(&late_worker.thread) != 0 || late_worker.result)) failed = 1;
    if (!failed && flat_dblm_close(&runtime, db, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "main close failed: %s (%d)\n", err, lmdb); failed = 1;
    }
    flat_dblm_runtime_destroy(&runtime);
    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file) (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file) (void)remove(lock_file);
    (void)TEST_RMDIR(root);
    if (failed) return 1;
    puts("dblm-map-grow-wait-ok");
    return 0;
}
