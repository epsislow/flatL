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

typedef struct Writer {
    FlatDblmRuntime runtime;
    const char *path;
    atomic_int ready;
    atomic_int proceed;
    int result;
} Writer;

static void *writer_main(void *opaque) {
    Writer *w = (Writer *)opaque;
    uint32_t db = 0, tx = 0;
    char err[128] = {0};
    int lmdb = 0;
    flat_dblm_runtime_init(&w->runtime);
    if (flat_dblm_open(&w->runtime, w->path, 0, 262144, 64u * 1024u * 1024u,
                       0, 0, &db, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&w->runtime, db, 0, 505, &tx, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_set(&w->runtime, tx, 505, "foreign-writer", 14,
                      "committed", 9, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "writer setup failed: %s (%d)\n", err, lmdb);
        w->result = 1;
        atomic_store_explicit(&w->ready, 1, memory_order_release);
        flat_dblm_runtime_destroy(&w->runtime);
        return NULL;
    }
    atomic_store_explicit(&w->ready, 1, memory_order_release);
    while (!atomic_load_explicit(&w->proceed, memory_order_acquire)) test_sleep_ms(1);
    if (flat_dblm_commit(&w->runtime, tx, 505, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "writer commit failed: %s (%d)\n", err, lmdb);
        w->result = 1;
    }
    if (flat_dblm_close(&w->runtime, db, err, sizeof err, &lmdb) != 0) w->result = 1;
    flat_dblm_runtime_destroy(&w->runtime);
    return NULL;
}

int main(void) {
    FlatDblmRuntime runtime;
    Writer writer;
    FlatThread thread;
    uint32_t db = 0;
    FlatDblmStorageStats stats;
    char root[512], err[128] = {0};
    char data_file[sizeof root + 16], lock_file[sizeof root + 16];
    int lmdb = 0, failed = 0, thread_started = 0;
#if defined(_WIN32)
    const char *tmp = getenv("TEMP");
    if (!tmp || !tmp[0]) tmp = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-map-grow-force-writer-%lu", tmp,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) return 1;
#else
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-map-grow-force-writer-%ld", tmp,
                 (long)getpid()) >= (int)sizeof root) return 1;
#endif
    if (TEST_MKDIR(root) != 0 && errno != EEXIST) { perror("mkdir"); return 1; }
    flat_dblm_runtime_init(&runtime);
    if (flat_dblm_open(&runtime, root, 8u * 1024u * 1024u, 262144,
                       64u * 1024u * 1024u, 0, 0, &db, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "main open failed: %s (%d)\n", err, lmdb); failed = 1; goto done;
    }
    memset(&writer, 0, sizeof writer);
    writer.path = root;
    atomic_init(&writer.ready, 0);
    atomic_init(&writer.proceed, 0);
    if (flat_thread_create(&thread, writer_main, &writer) != 0) {
        fprintf(stderr, "writer thread create failed\n"); failed = 1; goto done;
    }
    thread_started = 1;
    while (!atomic_load_explicit(&writer.ready, memory_order_acquire)) test_sleep_ms(1);
    if (writer.result) { failed = 1; goto done; }

    if (flat_dblm_map_grow(&runtime, db, 101, 16u * 1024u * 1024u, 1, 0,
                           err, sizeof err, &lmdb) == 0 ||
        strcmp(err, "dblm.mapGrow.force.thread_busy") != 0) {
        fprintf(stderr, "force should reject a foreign-thread write txn: %s (%d)\n", err, lmdb);
        failed = 1;
    }
    atomic_store_explicit(&writer.proceed, 1, memory_order_release);
    if (thread_started) {
        if (flat_thread_join(&thread) != 0 || writer.result) failed = 1;
        thread_started = 0;
    }
    if (failed) goto done;
    err[0] = 0;
    if (flat_dblm_map_grow(&runtime, db, 101, 16u * 1024u * 1024u, 1, 0,
                           err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "force retry after writer commit failed: %s (%d)\n", err, lmdb);
        failed = 1; goto done;
    }
    if (flat_dblm_storage_stats(&runtime, db, &stats, err, sizeof err, &lmdb) != 0 ||
        stats.map_size < 16u * 1024u * 1024u) {
        fprintf(stderr, "map size not grown: %s (%d)\n", err, lmdb); failed = 1;
    }
    if (!failed) puts("dblm-map-grow-force-writer-ok");
done:
    if (thread_started) {
        atomic_store_explicit(&writer.proceed, 1, memory_order_release);
        (void)flat_thread_join(&thread);
        if (writer.result) failed = 1;
    }
    flat_dblm_runtime_destroy(&runtime);
    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file) (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file) (void)remove(lock_file);
    (void)TEST_RMDIR(root);
    return failed ? 1 : 0;
}
