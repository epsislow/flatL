#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#define TEST_MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0775)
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
    if (flat_dblm_open(&w->runtime, w->path, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "concurrent open failed: %s (%d)\n", err, lmdb);
        w->result = 1;
        return NULL;
    }
    if (flat_dblm_close(&w->runtime, id, err, sizeof err, &lmdb) != 0) {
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
    unsigned i;
#if defined(_WIN32)
    snprintf(root, sizeof root, "dblm-registry-concurrency-%lu", (unsigned long)GetCurrentProcessId());
#else
    snprintf(root, sizeof root, "/tmp/dblm-registry-concurrency-%ld", (long)getpid());
#endif
    (void)TEST_MKDIR(root);
    atomic_init(&go, 0);
    memset(workers, 0, sizeof workers);
    for (i = 0; i < WORKERS; ++i) {
        workers[i].path = root;
        workers[i].go = &go;
        if (flat_thread_create(&workers[i].thread, open_worker, &workers[i]) != 0) {
            fprintf(stderr, "thread create failed at %u\n", i);
            return 1;
        }
    }
    atomic_store_explicit(&go, 1, memory_order_release);
    for (i = 0; i < WORKERS; ++i) {
        if (flat_thread_join(&workers[i].thread) != 0 || workers[i].result) return 1;
    }
    puts("dblm-registry-concurrency-ok");
    return 0;
}
