#define _POSIX_C_SOURCE 200809L
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int capture_begin(int *saved_stdout, FILE **capture) {
    *capture = tmpfile();
    if (!*capture) return -1;
    fflush(stdout);
    *saved_stdout = dup(STDOUT_FILENO);
    if (*saved_stdout < 0 || dup2(fileno(*capture), STDOUT_FILENO) < 0) return -1;
    return 0;
}

static int capture_end(FILE *capture, int saved_stdout, char *out, size_t out_size) {
    size_t n;
    fflush(stdout);
    if (dup2(saved_stdout, STDOUT_FILENO) < 0) return -1;
    close(saved_stdout);
    rewind(capture);
    n = fread(out, 1, out_size - 1, capture);
    out[n] = '\0';
    fclose(capture);
    return 0;
}

static int run_program(const char *path, FlatVmResult *result, char *output, size_t output_size,
                       uint64_t *elapsed_ms) {
    FlatBytecode bc;
    FILE *capture = NULL;
    int saved_stdout = -1;
    uint64_t started;
    int rc;
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_file(path, &bc) != 0) return -1;
    if (capture_begin(&saved_stdout, &capture) != 0) { flat_fb_free(&bc); return -1; }
    started = monotonic_ms();
    memset(result, 0, sizeof *result);
    rc = flat_runtime_run_scheduled(&bc, NULL, result);
    *elapsed_ms = monotonic_ms() - started;
    if (capture_end(capture, saved_stdout, output, output_size) != 0) rc = -1;
    flat_fb_free(&bc);
    return rc;
}

static void pause_one_ms(void) {
    struct timespec delay;
    delay.tv_sec = 0;
    delay.tv_nsec = 1000000L;
    (void)nanosleep(&delay, NULL);
}

static int run_worker_mode(const char *path) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0, child = 0;
    unsigned i;
    int rc = -1;
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_file(path, &bc) != 0) return -1;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, 2, 8) != 0) goto done;
    flat_fb_free(&bc);
    child = root + 1;
    for (i = 0; i < 5000; ++i) {
        FlatTaskState root_state = flat_runtime_task_state(runtime, root);
        FlatTaskState child_state = flat_runtime_task_state(runtime, child);
        if (root_state == FLAT_TASK_COMPLETED && child_state == FLAT_TASK_COMPLETED) break;
        if (root_state == FLAT_TASK_FAILED || root_state == FLAT_TASK_CANCELLED ||
            child_state == FLAT_TASK_FAILED || child_state == FLAT_TASK_CANCELLED) goto done;
        pause_one_ms();
    }
    if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, child) != FLAT_TASK_COMPLETED ||
        flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < 5000 &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0 ||
        flat_runtime_task_destroy(runtime, child) != 0 ||
        flat_runtime_task_destroy(runtime, root) != 0 ||
        flat_runtime_destroy(runtime) != 0) goto done;
    runtime = NULL;
    rc = 0;
done:
    flat_fb_free(&bc);
    if (runtime) {
        (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
        for (i = 0; i < 5000 &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        if (child) (void)flat_runtime_task_destroy(runtime, child);
        if (root) (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

int main(int argc, char **argv) {
    FlatVmResult result;
    char output[2048];
    uint64_t elapsed = 0;
    const char expected[] = "main-start\nworker-start\nworker-woke\nworker-yield\nmain-woke\nmain-done\n";
    int rc;
    if (argc != 4) return 2;
    rc = run_program(argv[1], &result, output, sizeof output, &elapsed);
    if (rc != 0 || result.termination != FLAT_TERM_OK) {
        fprintf(stderr, "task.sleep run failed: rc=%d termination=%d diagnostic=%s\n%s\n",
                rc, (int)result.termination, result.diagnostic, output);
        return 3;
    }
    if (elapsed < 25 || elapsed > 3000 || strcmp(output, expected) != 0) {
        fprintf(stderr, "task.sleep scheduling mismatch elapsed=%llu output:\n%s\n",
                (unsigned long long)elapsed, output);
        return 4;
    }
    rc = run_program(argv[2], &result, output, sizeof output, &elapsed);
    if (rc == 0 || result.termination != FLAT_TERM_PANIC ||
        strstr(result.diagnostic, "task.sleep.range") == NULL) {
        fprintf(stderr, "invalid task.sleep range was not rejected: rc=%d term=%d diag=%s\n",
                rc, (int)result.termination, result.diagnostic);
        return 5;
    }
    if (run_worker_mode(argv[1]) != 0) {
        fprintf(stderr, "task.sleep worker-pool run failed\n");
        return 6;
    }
    rc = run_program(argv[3], &result, output, sizeof output, &elapsed);
    if (rc == 0 || result.termination != FLAT_TERM_PANIC ||
        strstr(result.diagnostic, "task.sleep.failed") == NULL) {
        fprintf(stderr, "task.sleep was allowed while holding a Channel transaction: rc=%d term=%d diag=%s\n",
                rc, (int)result.termination, result.diagnostic);
        return 7;
    }
    puts("task-sleep-ok");
    return 0;
}
