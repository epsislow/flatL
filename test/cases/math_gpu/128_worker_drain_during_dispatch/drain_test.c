#define _POSIX_C_SOURCE 200809L
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WORKERS 8
#define TASKS 8
#define DISPATCHES_PER_TASK 10
#define WAIT_LIMIT 120000
#define OUTPUT_CAPACITY 16384

static void pause_one_ms(void) {
    struct timespec delay = {0, 1000000L};
    (void)nanosleep(&delay, NULL);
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

static int capture_snapshot(FILE *capture, char *out, size_t out_size) {
    long length;
    fflush(stdout);
    if (fseek(capture, 0, SEEK_END) != 0 || (length = ftell(capture)) < 0 ||
        (size_t)length >= out_size || fseek(capture, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)length, capture) != (size_t)length) return -1;
    out[length] = '\0';
    return 0;
}

static int capture_end(FILE *capture, int saved_stdout, char *out, size_t out_size) {
    int rc;
    fflush(stdout);
    rc = dup2(saved_stdout, STDOUT_FILENO) < 0 ? -1 : 0;
    close(saved_stdout);
    if (capture_snapshot(capture, out, out_size) != 0) rc = -1;
    fclose(capture);
    return rc;
}

static int run_once(const FlatBytecode *bc) {
    FlatRuntime *runtime = NULL;
    FlatTaskId tasks[TASKS] = {0};
    FILE *capture = NULL;
    int saved_stdout = -1;
    char output[OUTPUT_CAPACITY];
    unsigned i;
    unsigned active = 0;
    int workers_started = 0;
    int rc = -1;

    if (capture_begin(&capture, &saved_stdout) != 0) {
        fprintf(stderr, "DRAIN: stdout capture setup failed\n");
        return -1;
    }
    runtime = flat_runtime_create(NULL);
    if (!runtime) {
        fprintf(stderr, "DRAIN: runtime create failed\n");
        goto done;
    }
    for (i = 0; i < TASKS; ++i) {
        if (flat_runtime_task_create(runtime, bc, NULL, &tasks[i]) != 0 ||
            flat_runtime_task_start(runtime, tasks[i]) != 0) {
            fprintf(stderr, "DRAIN: task %u create/start failed\n", i);
            goto done;
        }
    }
    if (flat_runtime_workers_start(runtime, WORKERS, 1) != 0) {
        fprintf(stderr, "DRAIN: worker start failed\n");
        goto done;
    }
    workers_started = 1;

    /* Wait until every worker task has entered its program immediately before
     * its first GPU call. This makes the DRAIN request overlap active work. */
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (capture_snapshot(capture, output, sizeof output) != 0) {
            fprintf(stderr, "DRAIN: output snapshot failed\n");
            goto done;
        }
        if (count_occurrences(output, "worker-started") >= TASKS) break;
        pause_one_ms();
    }
    if (count_occurrences(output, "worker-started") < TASKS) {
        fprintf(stderr, "DRAIN: only %u/%u tasks reached first dispatch\n",
                count_occurrences(output, "worker-started"), TASKS);
        goto done;
    }
    pause_one_ms();
    for (i = 0; i < TASKS; ++i)
        if (flat_runtime_task_state(runtime, tasks[i]) == FLAT_TASK_RUNNING) ++active;
    if (active == 0) {
        fprintf(stderr, "DRAIN: no task remained active at shutdown request\n");
        goto done;
    }
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) {
        fprintf(stderr, "DRAIN: shutdown request failed\n");
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE) {
        fprintf(stderr, "DRAIN: shutdown did not complete status=%d\n",
                (int)flat_runtime_shutdown_status(runtime));
        goto done;
    }
    if (flat_runtime_workers_join(runtime) != 0) {
        fprintf(stderr, "DRAIN: worker join failed\n");
        goto done;
    }
    workers_started = 0;
    if (capture_end(capture, saved_stdout, output, sizeof output) != 0) {
        capture = NULL;
        saved_stdout = -1;
        fprintf(stderr, "DRAIN: stdout capture read failed\n");
        goto done;
    }
    capture = NULL;
    saved_stdout = -1;

    if (count_occurrences(output, "worker-started") != TASKS ||
        count_occurrences(output, "3.5,7,13.5") != TASKS * DISPATCHES_PER_TASK) {
        fprintf(stderr, "DRAIN: output mismatch markers=%u results=%u expected=%u\n%s\n",
                count_occurrences(output, "worker-started"),
                count_occurrences(output, "3.5,7,13.5"),
                TASKS * DISPATCHES_PER_TASK, output);
        goto done;
    }
    for (i = 0; i < TASKS; ++i) {
        FlatVmResult result;
        memset(&result, 0, sizeof result);
        if (flat_runtime_task_state(runtime, tasks[i]) != FLAT_TASK_COMPLETED ||
            flat_runtime_task_result(runtime, tasks[i], &result) != 0 ||
            result.termination != FLAT_TERM_OK) {
            fprintf(stderr, "DRAIN: task %u failed state=%d termination=%d diagnostic=%s\n",
                    i, (int)flat_runtime_task_state(runtime, tasks[i]),
                    (int)result.termination, result.diagnostic);
            goto done;
        }
    }
    for (i = 0; i < TASKS; ++i) {
        if (flat_runtime_task_destroy(runtime, tasks[i]) != 0) {
            fprintf(stderr, "DRAIN: task %u destroy failed\n", i);
            goto done;
        }
        tasks[i] = 0;
    }
    if (flat_runtime_destroy(runtime) != 0) {
        runtime = NULL;
        fprintf(stderr, "DRAIN: runtime teardown failed\n");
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
        for (i = 0; i < WAIT_LIMIT &&
             flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
            pause_one_ms();
        if (workers_started && flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED &&
            flat_runtime_workers_join(runtime) == 0) workers_started = 0;
        for (i = 0; i < TASKS; ++i)
            if (tasks[i]) (void)flat_runtime_task_destroy(runtime, tasks[i]);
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
    puts("math-gpu-worker-drain-ok workers=8 tasks=8 dispatches_per_task=10 total_dispatches=80");
    return 0;
}
