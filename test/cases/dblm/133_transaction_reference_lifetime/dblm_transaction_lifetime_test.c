#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#include <sys/stat.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_RMDIR(p) _rmdir(p)
static void delay_ms(unsigned ms) { Sleep(ms); }
#else
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define TEST_MKDIR(p) mkdir((p), 0775)
#define TEST_RMDIR(p) rmdir(p)
static void delay_ms(unsigned ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    (void)nanosleep(&ts, NULL);
}
#endif

#define MAP_64M (UINT64_C(64) * 1024u * 1024u)
#define MAP_128M (UINT64_C(128) * 1024u * 1024u)
#define MAP_256M (UINT64_C(256) * 1024u * 1024u)

typedef struct Worker {
    FlatDblmRuntime *runtime;
    uint32_t db_id;
    atomic_int *first_ready;
    atomic_int *release_first;
    atomic_int *first_done;
    atomic_int *start_second;
    atomic_int *second_ready;
    atomic_int *release_second;
    int first_result;
    int second_result;
} Worker;

typedef struct ResizeWorker {
    FlatDblmRuntime *runtime;
    uint32_t db_id;
    atomic_int started;
    int result;
    char error[128];
} ResizeWorker;

static void spin_until(atomic_int *flag) {
    while (!atomic_load_explicit(flag, memory_order_acquire)) { }
}

static void *transaction_worker(void *opaque) {
    Worker *w = (Worker *)opaque;
    uint32_t tx = 0;
    char err[128] = {0};
    int lmdb = 0;

    if (flat_dblm_begin(w->runtime, w->db_id, 1, 11, &tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "first begin failed: %s (%d)\n", err, lmdb);
        w->first_result = 1;
        atomic_store_explicit(w->first_ready, 1, memory_order_release);
        return NULL;
    }
    atomic_store_explicit(w->first_ready, 1, memory_order_release);
    spin_until(w->release_first);
    if (flat_dblm_commit(w->runtime, tx, 11, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "first commit failed: %s (%d)\n", err, lmdb);
        w->first_result = 1;
    }
    atomic_store_explicit(w->first_done, 1, memory_order_release);

    spin_until(w->start_second);
    memset(err, 0, sizeof err);
    lmdb = 0;
    tx = 0;
    if (flat_dblm_begin(w->runtime, w->db_id, 1, 11, &tx, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "second begin failed: %s (%d)\n", err, lmdb);
        w->second_result = 1;
        atomic_store_explicit(w->second_ready, 1, memory_order_release);
        return NULL;
    }
    atomic_store_explicit(w->second_ready, 1, memory_order_release);
    spin_until(w->release_second);
    memset(err, 0, sizeof err);
    lmdb = 0;
    if (flat_dblm_commit(w->runtime, tx, 11, err, sizeof err, &lmdb) == 0) {
        fprintf(stderr, "force-aborted read transaction unexpectedly committed\n");
        w->second_result = 1;
    } else if (strcmp(err, "dblm.resize.force.started") != 0) {
        fprintf(stderr, "unexpected invalidated transaction error: %s (%d)\n", err, lmdb);
        w->second_result = 1;
    }
    return NULL;
}

static void *wait_resize_worker(void *opaque) {
    ResizeWorker *w = (ResizeWorker *)opaque;
    int lmdb = 0;
    atomic_store_explicit(&w->started, 1, memory_order_release);
    w->result = flat_dblm_map_grow(w->runtime, w->db_id, 22, MAP_128M, 2, 5000,
                                   w->error, sizeof w->error, &lmdb);
    if (w->result != 0 && !w->error[0]) snprintf(w->error, sizeof w->error, "LMDB error %d", lmdb);
    return NULL;
}

int main(void) {
    FlatDblmRuntime rt_a, rt_b;
    FlatThread txn_thread, resize_thread;
    Worker worker;
    ResizeWorker resize;
    atomic_int first_ready, release_first, first_done, start_second, second_ready, release_second;
    uint32_t db_a = 0, db_b = 0, reopened = 0;
    char root[512], data_file[sizeof root + 16], lock_file[sizeof root + 16];
    const char *temp_root;
    char err[128] = {0};
    int lmdb = 0, failed = 0, wait_resize_ok = 0;
    struct stat st;
#if defined(_WIN32)
    temp_root = getenv("TEMP");
    if (!temp_root || !temp_root[0]) temp_root = getenv("TMP");
    if (!temp_root || !temp_root[0]) temp_root = ".";
    if (snprintf(root, sizeof root, "%s\\dblm-txn-lifetime-%lu", temp_root,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof root) return 1;
#else
    temp_root = getenv("TMPDIR");
    if (!temp_root || !temp_root[0]) temp_root = "/tmp";
    if (snprintf(root, sizeof root, "%s/dblm-txn-lifetime-%ld", temp_root,
                 (long)getpid()) >= (int)sizeof root) return 1;
#endif
    if (TEST_MKDIR(root) != 0) { perror("mkdir"); return 1; }
    if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode)) return 1;

    flat_dblm_runtime_init(&rt_a);
    flat_dblm_runtime_init(&rt_b);
    if (flat_dblm_open(&rt_a, root, MAP_64M, 262144, 64u * 1024u * 1024u,
                       0, 0, &db_a, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_open(&rt_b, root, MAP_64M, 262144, 64u * 1024u * 1024u,
                       0, 0, &db_b, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "open failed: %s (%d)\n", err, lmdb);
        return 1;
    }

    atomic_init(&first_ready, 0); atomic_init(&release_first, 0);
    atomic_init(&first_done, 0); atomic_init(&start_second, 0);
    atomic_init(&second_ready, 0); atomic_init(&release_second, 0);
    memset(&worker, 0, sizeof worker);
    worker.runtime = &rt_a; worker.db_id = db_a;
    worker.first_ready = &first_ready; worker.release_first = &release_first;
    worker.first_done = &first_done; worker.start_second = &start_second;
    worker.second_ready = &second_ready; worker.release_second = &release_second;
    if (flat_thread_create(&txn_thread, transaction_worker, &worker) != 0) return 1;
    spin_until(&first_ready);
    if (worker.first_result) failed = 1;

    /* Drop one DB handle while its read transaction still owns a global ref. */
    if (flat_dblm_close(&rt_a, db_a, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "close with active transaction failed: %s\n", err);
        failed = 1;
    }
    if (flat_dblm_close(&rt_b, db_b, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "last DB handle close with active transaction failed: %s\n", err);
        failed = 1;
    }
    db_b = 0;
    /* The transaction's extra global reference must keep the environment
       published so a fresh runtime handle can reopen the same registry slot. */
    if (flat_dblm_open(&rt_b, root, MAP_64M, 262144, 64u * 1024u * 1024u,
                       0, 0, &db_b, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "reopen while transaction active failed: %s (%d)\n", err, lmdb);
        failed = 1;
    }

    memset(&resize, 0, sizeof resize);
    resize.runtime = &rt_b; resize.db_id = db_b;
    atomic_init(&resize.started, 0);
    if (flat_thread_create(&resize_thread, wait_resize_worker, &resize) != 0) {
        failed = 1;
        atomic_store_explicit(&release_first, 1, memory_order_release);
    } else {
        spin_until(&resize.started);
        delay_ms(40);
        atomic_store_explicit(&release_first, 1, memory_order_release);
        if (flat_thread_join(&resize_thread) != 0) failed = 1;
        if (resize.result != 0) {
            fprintf(stderr, "wait resize failed: %s (%d)\n", resize.error, resize.result);
            failed = 1;
        } else wait_resize_ok = 1;
    }
    spin_until(&first_done);
    if (worker.first_result) failed = 1;

    /* Reopen through the first runtime, then prove force invalidation of a
       foreign-thread read transaction still releases its environment ref. */
    if (flat_dblm_open(&rt_a, root, wait_resize_ok ? MAP_128M : MAP_64M,
                       262144, 64u * 1024u * 1024u, 0, 0,
                       &reopened, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "reopen after wait failed: %s (%d)\n", err, lmdb);
        failed = 1;
    } else {
        worker.db_id = reopened;
        atomic_store_explicit(&start_second, 1, memory_order_release);
        spin_until(&second_ready);
        if (flat_dblm_map_grow(&rt_b, db_b, 22,
                               wait_resize_ok ? MAP_256M : MAP_128M, 1, 0,
                               err, sizeof err, &lmdb) != 0) {
            fprintf(stderr, "force resize failed: %s (%d)\n", err, lmdb);
            failed = 1;
        }
        atomic_store_explicit(&release_second, 1, memory_order_release);
        if (flat_thread_join(&txn_thread) != 0) failed = 1;
        if (worker.second_result) failed = 1;
    }

    if (reopened) (void)flat_dblm_close(&rt_a, reopened, err, sizeof err, &lmdb);
    (void)flat_dblm_close(&rt_b, db_b, err, sizeof err, &lmdb);
    flat_dblm_runtime_destroy(&rt_a);
    flat_dblm_runtime_destroy(&rt_b);

    if (snprintf(data_file, sizeof data_file, "%s/data.mdb", root) < (int)sizeof data_file)
        (void)remove(data_file);
    if (snprintf(lock_file, sizeof lock_file, "%s/lock.mdb", root) < (int)sizeof lock_file)
        (void)remove(lock_file);
    (void)TEST_RMDIR(root);
    if (failed) return 1;
    puts("dblm-transaction-reference-lifetime-ok");
    return 0;
}
