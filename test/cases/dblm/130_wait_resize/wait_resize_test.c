#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_dblm_runtime.h"
#include "flat_sync.h"
#include <stdatomic.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#define TEST_MKDIR(p) _mkdir(p)
#define TEST_CHDIR(p) _chdir(p)
#define TEST_RMDIR(p) _rmdir(p)
static void test_sleep_ms(unsigned ms) { Sleep(ms); }
#else
#define TEST_MKDIR(p) mkdir((p), 0775)
#define TEST_CHDIR(p) chdir(p)
#define TEST_RMDIR(p) rmdir(p)
static void test_sleep_ms(unsigned ms) { usleep((useconds_t)ms * 1000u); }
#endif

static FILE *capture_begin(int *saved) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fflush(stdout);
    *saved = dup(STDOUT_FILENO);
    if (*saved < 0 || dup2(fileno(f), STDOUT_FILENO) < 0) {
        if (*saved >= 0) close(*saved);
        fclose(f);
        return NULL;
    }
    return f;
}

static int capture_end(FILE *f, int saved, char *out, size_t cap) {
    long n;
    int rc = 0;
    fflush(stdout);
    if (dup2(saved, STDOUT_FILENO) < 0) rc = -1;
    close(saved);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        (size_t)n >= cap || fseek(f, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
}

typedef struct {
    FlatDblmRuntime runtime;
    FlatThread thread;
    atomic_int ready;
    int result;
} ResizeHolder;

static void *hold_resize_transaction(void *opaque) {
    ResizeHolder *holder = (ResizeHolder *)opaque;
    uint32_t db = 0, tx = 0;
    char err[128] = {0};
    int lmdb = 0;
    flat_dblm_runtime_init(&holder->runtime);
    if (flat_dblm_open(&holder->runtime, "store", 8u * 1024u * 1024u,
                       262144, 64u * 1024u * 1024u, 0, 0,
                       &db, err, sizeof err, &lmdb) != 0 ||
        flat_dblm_begin(&holder->runtime, db, 1, 202, &tx,
                        err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "resize holder setup failed: %s (%d)\n", err, lmdb);
        holder->result = 1;
        atomic_store_explicit(&holder->ready, 1, memory_order_release);
        flat_dblm_runtime_destroy(&holder->runtime);
        return NULL;
    }
    atomic_store_explicit(&holder->ready, 1, memory_order_release);
    test_sleep_ms(260);
    if (flat_dblm_commit(&holder->runtime, tx, 202, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "resize holder commit failed: %s (%d)\n", err, lmdb);
        holder->result = 1;
    }
    if (flat_dblm_close(&holder->runtime, db, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "resize holder close failed: %s (%d)\n", err, lmdb);
        holder->result = 1;
    }
    flat_dblm_runtime_destroy(&holder->runtime);
    return NULL;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    ResizeHolder holder;
    FILE *capture = NULL;
    int saved = -1, rc = 0;
    char output[1024], temp_root[512];
#if defined(_WIN32)
    const char *temp = getenv("TEMP");
    if (!temp || !temp[0]) temp = ".";
    if (snprintf(temp_root, sizeof temp_root, "%s\\dblm-wait-resize-%lu", temp,
                 (unsigned long)GetCurrentProcessId()) >= (int)sizeof temp_root) return 2;
#else
    const char *temp = getenv("TMPDIR");
    if (!temp || !temp[0]) temp = "/tmp";
    if (snprintf(temp_root, sizeof temp_root, "%s/dblm-wait-resize-%ld", temp,
                 (long)getpid()) >= (int)sizeof temp_root) return 2;
#endif
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    if (TEST_MKDIR(temp_root) != 0 && errno != EEXIST) return 2;
    if (TEST_CHDIR(temp_root) != 0) return 2;
    memset(&holder, 0, sizeof holder);
    atomic_init(&holder.ready, 0);
    if (flat_thread_create(&holder.thread, hold_resize_transaction, &holder) != 0) return 2;
    while (!atomic_load_explicit(&holder.ready, memory_order_acquire)) test_sleep_ms(1);
    if (holder.result) rc = 3;
    runtime = flat_runtime_create(NULL);
    if (rc || !runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) { rc = 4; goto done; }
    capture = capture_begin(&saved);
    if (!capture) { rc = 4; goto done; }
    if (flat_runtime_workers_start(runtime, 4, 1000) != 0) { rc = 4; goto done; }
    {
        unsigned waited = 0;
        while (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED && waited < 15000) {
            test_sleep_ms(1);
            waited++;
        }
        if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) rc = 5;
    }
    (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN);
    if (flat_runtime_workers_join(runtime) != 0 && !rc) rc = 6;
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = 7;
    capture = NULL; saved = -1;
    if (!rc && (!strstr(output, "idle\n") || !strstr(output, "timeout\n") ||
                !strstr(output, "null\n") || !strstr(output, "finished\n"))) {
        fprintf(stderr, "unexpected DBLM waitResize output: %s", output);
        rc = 8;
    }
    if (!rc && flat_runtime_task_destroy(runtime, root) != 0) rc = 9;
    if (!rc && flat_runtime_task_destroy(runtime, 2) != 0) rc = 10;
    if (!rc && flat_runtime_task_destroy(runtime, 3) != 0) rc = 11;
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (runtime) {
        (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_task_destroy(runtime, 2);
        (void)flat_runtime_task_destroy(runtime, 3);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 13;
    }
    if (flat_thread_join(&holder.thread) != 0 || holder.result) if (!rc) rc = 14;
    (void)remove("store/data.mdb");
    (void)remove("store/lock.mdb");
    (void)TEST_RMDIR("store");
    (void)TEST_CHDIR(temp);
    (void)TEST_RMDIR(temp_root);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "DBLM waitResize test failed: %d\n", rc); return rc; }
    puts("dblm-wait-resize-ok");
    return 0;
}
