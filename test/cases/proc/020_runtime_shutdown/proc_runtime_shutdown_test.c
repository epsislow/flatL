#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WAIT_LIMIT 5000

typedef struct ShutdownRequest {
    FlatRuntime *runtime;
    FlatTaskId root;
    FlatRuntimeShutdownMode mode;
    const char *ready_a;
    const char *ready_b;
    int rc;
} ShutdownRequest;

typedef struct Capture { FILE *file; int saved; } Capture;

static void pause_ms(void) {
    struct timespec ts = {0, 10000000L};
    (void)nanosleep(&ts, NULL);
}

static void *request_shutdown(void *arg) {
    ShutdownRequest *request = (ShutdownRequest *)arg;
    int i;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_task_state(request->runtime, request->root) != FLAT_TASK_COMPLETED; ++i)
        pause_ms();
    if (flat_runtime_task_state(request->runtime, request->root) != FLAT_TASK_COMPLETED) {
        request->rc = -1;
        return NULL;
    }

    /* execve() completion does not mean the child has installed its TERM
     * handler. Wait for an explicit readiness marker written after trap. */
    for (i = 0; i < WAIT_LIMIT; ++i) {
        if (access(request->ready_a, F_OK) == 0 &&
            (!request->ready_b || access(request->ready_b, F_OK) == 0))
            break;
        pause_ms();
    }
    if (i == WAIT_LIMIT) {
        request->rc = -2;
        return NULL;
    }
    request->rc = flat_runtime_shutdown_request(request->runtime, request->mode);
    return NULL;
}

static int capture_begin(Capture *c) {
    memset(c, 0, sizeof(*c));
    c->saved = -1;
    c->file = tmpfile();
    if (!c->file) return -1;
    fflush(stdout);
    c->saved = dup(STDOUT_FILENO);
    if (c->saved < 0 || dup2(fileno(c->file), STDOUT_FILENO) < 0) return -1;
    return 0;
}

static int capture_end(Capture *c, char *out, size_t cap) {
    long n;
    int rc = 0;
    if (!c || !c->file || c->saved < 0) return -1;
    fflush(stdout);
    if (dup2(c->saved, STDOUT_FILENO) < 0) rc = -1;
    close(c->saved);
    c->saved = -1;
    if (fseek(c->file, 0, SEEK_END) != 0 || (n = ftell(c->file)) < 0 ||
        (size_t)n >= cap || fseek(c->file, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)n, c->file) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(c->file);
    c->file = NULL;
    return rc;
}

static int run_case(const FlatBytecode *bc, FlatRuntimeShutdownMode mode,
                    const char *marker_a, const char *marker_b,
                    const char *ready_a, const char *ready_b,
                    int expect_graceful_marker) {
    FlatRuntime *runtime = NULL;
    FlatTaskId root = 0;
    uint64_t turns = 0;
    Capture capture;
    ShutdownRequest request;
    pthread_t shutdown_thread;
    int shutdown_thread_started = 0;
    char output[256];
    char *cursor, *end = NULL;
    long pids[2] = {0, 0};
    int pid_count = marker_b ? 2 : 1;
    int rc = 1, i, marker_a_exists, marker_b_exists = 0;
    memset(&capture, 0, sizeof(capture));
    capture.saved = -1;
    unlink(marker_a);
    if (marker_b) unlink(marker_b);
    unlink(ready_a);
    if (ready_b) unlink(ready_b);

    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) goto done;
    if (capture_begin(&capture) != 0) goto done;
    memset(&request, 0, sizeof(request));
    request.runtime = runtime;
    request.root = root;
    request.mode = mode;
    request.ready_a = ready_a;
    request.ready_b = ready_b;
    if (pthread_create(&shutdown_thread, NULL, request_shutdown, &request) != 0) goto done;
    shutdown_thread_started = 1;
    if (flat_runtime_schedule(runtime, 256, 0, &turns) != 0 || turns == 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) goto done;
    pthread_join(shutdown_thread, NULL);
    shutdown_thread_started = 0;
    if (request.rc != 0 || capture_end(&capture, output, sizeof(output)) != 0) goto done;

    cursor = output;
    for (i = 0; i < pid_count; ++i) {
        pids[i] = strtol(cursor, &end, 10);
        if (end == cursor || pids[i] <= 0) {
            fprintf(stderr, "invalid child PID output: %s\n", output);
            goto done;
        }
        cursor = end;
        while (*cursor == '\n' || *cursor == '\r' || *cursor == ' ' || *cursor == '\t') cursor++;
    }

    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE) {
        fprintf(stderr, "runtime shutdown did not complete (mode=%d)\n", (int)mode);
        goto done;
    }
    marker_a_exists = access(marker_a, F_OK) == 0;
    if (marker_b) marker_b_exists = access(marker_b, F_OK) == 0;
    if (marker_a_exists != expect_graceful_marker ||
        (marker_b && marker_b_exists != expect_graceful_marker)) {
        fprintf(stderr, "unexpected TERM marker(s) (mode=%d a=%d b=%d expected=%d)\n",
                (int)mode, marker_a_exists, marker_b_exists, expect_graceful_marker);
        goto done;
    }
    for (i = 0; i < pid_count; ++i) {
        errno = 0;
        if (kill((pid_t)pids[i], 0) == 0 || errno != ESRCH) {
            fprintf(stderr, "child process still exists after shutdown: %ld errno=%d\n", pids[i], errno);
            goto done;
        }
    }
    rc = 0;

done:
    if (shutdown_thread_started) pthread_join(shutdown_thread, NULL);
    if (capture.file) {
        if (capture.saved >= 0) (void)dup2(capture.saved, STDOUT_FILENO);
        if (capture.saved >= 0) close(capture.saved);
        fclose(capture.file);
    }
    if (runtime) {
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_STOPPED) {
            (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT &&
                 flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_ms();
        }
        if (root) (void)flat_runtime_task_destroy(runtime, root);
        if (flat_runtime_destroy(runtime) != 0 && rc == 0) rc = 1;
    }
    unlink(marker_a);
    if (marker_b) unlink(marker_b);
    unlink(ready_a);
    if (ready_b) unlink(ready_b);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode individual_bc, group_bc;
    int rc;
    memset(&individual_bc, 0, sizeof(individual_bc));
    memset(&group_bc, 0, sizeof(group_bc));
    if (argc != 3 || flat_fb_load_file(argv[1], &individual_bc) != 0 ||
        flat_fb_load_file(argv[2], &group_bc) != 0) return 2;

    rc = run_case(&individual_bc, FLAT_RUNTIME_SHUTDOWN_DRAIN,
                  "proc-shutdown.marker", NULL,
                  "proc-shutdown.ready", NULL, 1);
    if (!rc) rc = run_case(&individual_bc, FLAT_RUNTIME_SHUTDOWN_CANCEL,
                           "proc-shutdown.marker", NULL,
                           "proc-shutdown.ready", NULL, 0);
    if (!rc) rc = run_case(&group_bc, FLAT_RUNTIME_SHUTDOWN_DRAIN,
                           "proc-group-a.marker", "proc-group-b.marker",
                           "proc-group-a.ready", "proc-group-b.ready", 1);
    if (!rc) rc = run_case(&group_bc, FLAT_RUNTIME_SHUTDOWN_CANCEL,
                           "proc-group-a.marker", "proc-group-b.marker",
                           "proc-group-a.ready", "proc-group-b.ready", 0);

    flat_fb_free(&group_bc);
    flat_fb_free(&individual_bc);
    if (rc) {
        fprintf(stderr, "proc runtime shutdown integration failed\n");
        return 1;
    }
    puts("proc-runtime-shutdown-ok");
    return 0;
}
