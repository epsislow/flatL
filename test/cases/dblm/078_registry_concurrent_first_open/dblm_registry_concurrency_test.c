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
#else
#include <sys/stat.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0775)
#define TEST_RMDIR(p) rmdir(p)
#endif

#define WORKERS 8
typedef struct {
    FlatDblmRuntime runtime;
    FlatThread thread;
    const char *path;
    atomic_int *go;
    int result;
} Worker;

static void *open_worker(void *opaque) {
    Worker *w = (Worker *)opaque;
    uint32_t id = 0;
    char err[128] = {0};
    int lmdb = 0;
    flat_dblm_runtime_init(&w->runtime);
    while (!atomic_load_explicit(w->go, memory_order_acquire)) { }
    if (flat_dblm_open(&w->runtime, w->path, 0, 262144, 64u * 1024u * 1024u, 0, 0, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "concurrent open failed: %s (%d)\n", err, lmdb);
        w->result = 1;
    } else if (flat_dblm_close(&w->runtime, id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "concurrent close failed: %s (%d)\n", err, lmdb);
        w->result = 1;
    }
    flat_dblm_runtime_destroy(&w->runtime);
    return NULL;
}

int main(void) {
    Worker workers[WORKERS];
    atomic_int go;
    char root[512];
    char data_file[sizeof root + 16];
    char lock_file[sizeof root + 16];
    const char *temp_root;
    unsigned i, created = 0;
    int failed = 0;
    struct stat st;
#if defined(_WIN32)
    temp_root = getenv("TEMP");
    if (!temp_root || !temp_root[0]) temp_root = getenv("TMP");
    if (!temp_root || !temp_root[0]) temp_root = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-registry-concurrency-%lu",
                 temp_root, (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) {
        fprintf(stderr, "temporary path too long\n");
        return 1;
    }
#else
    temp_root = getenv("TMPDIR");
    if (!temp_root || !temp_root[0]) temp_root = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-registry-concurrency-%ld",
                 temp_root, (long)getpid()) >= (int)sizeof root) {
        fprintf(stderr, "temporary path too long\n");
        return 1;
    }
#endif
    if (TEST_MKDIR(root) != 0 && errno != EEXIST) {
        perror("create test directory");
        return 1;
    }
    if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode)) {
        fprintf(stderr, "test path is not a directory: %s\n", root);
        return 1;
    }

    atomic_init(&go, 0);
    memset(workers, 0, sizeof workers);
    for (i = 0; i < WORKERS; ++i) {
        workers[i].path = root;
        workers[i].go = &go;
        if (flat_thread_create(&workers[i].thread, open_worker, &workers[i]) != 0) {
            fprintf(stderr, "thread create failed at %u\n", i);
            failed = 1;
            break;
        }
        created++;
    }
    atomic_store_explicit(&go, 1, memory_order_release);
    for (i = 0; i < created; ++i) {
        if (flat_thread_join(&workers[i].thread) != 0) {
            fprintf(stderr, "thread join failed at %u\n", i);
            failed = 1;
        }
        if (workers[i].result) failed = 1;
    }

    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file)
        (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file)
        (void)remove(lock_file);
    (void)TEST_RMDIR(root);

    if (failed) return 1;
    puts("dblm-registry-concurrency-ok");
    return 0;
}
