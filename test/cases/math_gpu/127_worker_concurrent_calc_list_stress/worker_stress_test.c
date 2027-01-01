#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WORKERS 8
#define CHILDREN 8
#define DISPATCHES_PER_TASK 10
#define OUTPUT_CAPACITY 8192

static const char *const expected[CHILDREN] = {
    "3.5,7,13.5",
    "7,14,23",
    "13.5,22,32.5",
    "22,33,46",
    "32.5,45.5,60.5",
    "45,60,77",
    "59.5,76.5,95.5",
    "76,95,116"
};

static void pause_one_ms(void) {
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 1000000L;
    (void)nanosleep(&ts, NULL);
}

static int capture_begin(FILE **capture, int *saved_stdout) {
    *capture = tmpfile();
    if (!*capture) return -1;
    fflush(stdout);
    *saved_stdout = dup(STDOUT_FILENO);
    if (*saved_stdout < 0 || dup2(fileno(*capture), STDOUT_FILENO) < 0) {
        if (*saved_stdout >= 0) close(*saved_stdout);
        fclose(*capture);
        *capture = NULL;
        return -1;
    }
    return 0;
}

static int capture_end(FILE *capture, int saved_stdout, char *out, size_t out_size) {
    long length;
    int rc = 0;
    fflush(stdout);
    if (dup2(saved_stdout, STDOUT_FILENO) < 0) rc = -1;
    close(saved_stdout);
    if (fseek(capture, 0, SEEK_END) != 0 || (length = ftell(capture)) < 0 ||
        (size_t)length >= out_size || fseek(capture, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)length, capture) != (size_t)length) {
        rc = -1;
    } else {
        out[length] = '\0';
    }
    fclose(capture);
    return rc;
}

static unsigned count_occurrences(const char *text, const char *needle) {
    unsigned count = 0;
    size_t length = strlen(needle);
    const char *at = text;
    while ((at = strstr(at, needle)) != NULL) {
        ++count;
        at += length;
    }
    return count;
}

static int run_once(const FlatBytecode *bc) {
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    FlatVmResult result;
    FILE *capture = NULL;
    int saved_stdout = -1;
    char output[OUTPUT_CAPACITY];
    unsigned i;
    int rc = -1;

    memset(&result, 0, sizeof result);
    if (capture_begin(&capture, &saved_stdout) != 0) {
        fprintf(stderr, "stdout capture setup failed\n");
        return -1;
    }
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "runtime/worker startup failed\n");
        goto done;
    }

    for (i = 0; i < 120000; ++i) {
        FlatTaskState state = flat_runtime_task_state(runtime, root);
        if (state == FLAT_TASK_COMPLETED) break;
        if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) {
            fprintf(stderr, "root terminated state=%d\n", (int)state);
            goto done;
        }
        pause_one_ms();
    }
    if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) {
        fprintf(stderr, "root did not complete\n");
        goto done;
    }

    for (i = 0; i < CHILDREN; ++i) {
        FlatTaskId child = root + 1u + i;
        memset(&result, 0, sizeof result);
        if (flat_runtime_task_state(runtime, child) != FLAT_TASK_COMPLETED ||
            flat_runtime_task_result(runtime, child, &result) != 0 ||
            result.termination != FLAT_TERM_OK) {
            fprintf(stderr, "child %u failed state=%d termination=%d diagnostic=%s\n",
                    i, (int)flat_runtime_task_state(runtime, child),
                    (int)result.termination, result.diagnostic);
            goto done;
        }
    }

    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
        fprintf(stderr, "DRAIN request failed\n");
        goto done;
    }
    for (i = 0; i < 120000 &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) {
        fprintf(stderr, "worker shutdown/join failed\n");
        goto done;
    }

    if (capture_end(capture, saved_stdout, output, sizeof output) != 0) {
        capture = NULL;
        saved_stdout = -1;
        fprintf(stderr, "stdout capture read failed\n");
        goto done;
    }
    capture = NULL;
    saved_stdout = -1;
    for (i = 0; i < CHILDREN; ++i) {
        unsigned found = count_occurrences(output, expected[i]);
        if (found != DISPATCHES_PER_TASK) {
            fprintf(stderr, "result '%s': expected %u occurrences, got %u\noutput:\n%s\n",
                    expected[i], DISPATCHES_PER_TASK, found, output);
            goto done;
        }
    }

    for (i = 0; i < CHILDREN; ++i) {
        if (flat_runtime_task_destroy(runtime, root + 1u + i) != 0) {
            fprintf(stderr, "child %u destroy failed\n", i);
            goto done;
        }
    }
    if (flat_runtime_task_destroy(runtime, root) != 0 || flat_runtime_destroy(runtime) != 0) {
        runtime = NULL;
        fprintf(stderr, "runtime teardown failed\n");
        return -1;
    }
    runtime = NULL;
    rc = 0;

done:
    if (capture) {
        fflush(stdout);
        if (saved_stdout >= 0) {
            (void)dup2(saved_stdout, STDOUT_FILENO);
            close(saved_stdout);
        }
        fclose(capture);
    }
    if (runtime) {
        (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
        for (i = 0; i < 120000 &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
            (void)flat_runtime_workers_join(runtime);
        for (i = 0; i < CHILDREN; ++i)
            if (flat_runtime_task_state(runtime, root + 1u + i) >= 0)
                (void)flat_runtime_task_destroy(runtime, root + 1u + i);
        if (root && flat_runtime_task_state(runtime, root) >= 0)
            (void)flat_runtime_task_destroy(runtime, root);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    if (argc != 2) return 2;
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_file(argv[1], &bc) != 0) return 3;
    if (run_once(&bc) != 0) {
        flat_fb_free(&bc);
        return 1;
    }
    flat_fb_free(&bc);
    puts("math-gpu-worker-stress-ok workers=8 tasks=8 dispatches_per_task=10 total_dispatches=80");
    return 0;
}
