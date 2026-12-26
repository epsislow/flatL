#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_task.h"
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct CancelRequest { FlatRuntime *runtime; int rc; } CancelRequest;
static void *cancel_runtime(void *arg) {
    CancelRequest *request = (CancelRequest *)arg;
    struct timespec delay = {0, 100000000};
    nanosleep(&delay, NULL);
    request->rc = flat_runtime_shutdown_request(request->runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
    return NULL;
}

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
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || (size_t)n >= cap ||
        fseek(f, 0, SEEK_SET) != 0 || fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc, cancel_bc;
    FlatRuntime *runtime = NULL, *cancel_runtime_owner = NULL;
    FlatTaskId root = 0, cancel_root = 0;
    pthread_t cancel_thread;
    int cancel_thread_started = 0;
    CancelRequest cancel_request;
    uint64_t turns = 0;
    FILE *capture = NULL;
    int saved = -1, rc = 0;
    char output[4096];
    memset(&bc, 0, sizeof bc);
    memset(&cancel_bc, 0, sizeof cancel_bc);
    memset(&cancel_request, 0, sizeof cancel_request);
    if (argc != 3 || flat_fb_load_file(argv[1], &bc) != 0 ||
        flat_fb_load_file(argv[2], &cancel_bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root) != 0 ||
        flat_runtime_task_start(runtime, root) != 0) { rc = 3; goto done; }
    capture = capture_begin(&saved);
    if (!capture) { rc = 4; goto done; }
    if (flat_runtime_schedule(runtime, 256, 0, &turns) != 0 || turns == 0 ||
        flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED) rc = 5;
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = 6;
    capture = NULL; saved = -1;
    if (!rc && (!strstr(output, "proc-event-stdout") || !strstr(output, "proc-event-stderr") ||
                !strstr(output, "proc-pipe-event-output") || !strstr(output, "proc-async-events-ok") ||
                !strstr(output, "7") || !strstr(output, "0,0"))) {
        fprintf(stderr, "missing proc async event output:\n%s", output);
        rc = 7;
    }
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (runtime) {
        uint64_t id;
        if (root) (void)flat_runtime_task_destroy(runtime, root);
        for (id = 2; id <= 6; ++id) (void)flat_runtime_task_destroy(runtime, id);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 8;
    }
    runtime = NULL;
    cancel_runtime_owner = flat_runtime_create(NULL);
    if (!cancel_runtime_owner || flat_runtime_task_create(cancel_runtime_owner, &cancel_bc, NULL, &cancel_root) != 0 ||
        flat_runtime_task_start(cancel_runtime_owner, cancel_root) != 0) { if (!rc) rc = 9; goto cancel_done; }
    cancel_request.runtime = cancel_runtime_owner;
    if (pthread_create(&cancel_thread, NULL, cancel_runtime, &cancel_request) != 0) { if (!rc) rc = 10; goto cancel_done; }
    cancel_thread_started = 1;
    { int sched_rc = flat_runtime_schedule(cancel_runtime_owner, 64, 0, &turns);
      int retries = 0;
      struct timespec pause = {0, 10000000};
      while (flat_runtime_activity_pending(cancel_runtime_owner) != 0 && retries++ < 200)
          nanosleep(&pause, NULL);
      if (sched_rc != 0 || turns == 0 || cancel_request.rc != 0 ||
          flat_runtime_activity_pending(cancel_runtime_owner) != 0) { if (!rc) rc = 11; }
    }
    pthread_join(cancel_thread, NULL);
    cancel_thread_started = 0;
    if (flat_runtime_task_state(cancel_runtime_owner, cancel_root) != FLAT_TASK_CANCELLED && !rc) rc = 12;
cancel_done:
    if (cancel_thread_started) pthread_join(cancel_thread, NULL);
    if (cancel_runtime_owner) {
        uint64_t id;
        if (cancel_root) (void)flat_runtime_task_destroy(cancel_runtime_owner, cancel_root);
        for (id = 2; id <= 6; ++id) (void)flat_runtime_task_destroy(cancel_runtime_owner, id);
        (void)flat_runtime_event_unsubscribe(cancel_runtime_owner, 1);
        /* Re-evaluate the terminal lifecycle after removing the cancelled task. */
        if (flat_runtime_shutdown_request(cancel_runtime_owner, FLAT_RUNTIME_SHUTDOWN_CANCEL) != 0 && !rc) rc = 13;
        if (flat_runtime_destroy(cancel_runtime_owner) != 0 && !rc) rc = 14;
    }
    flat_fb_free(&cancel_bc);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "proc async event test failed: %d\n", rc); return rc; }
    puts("proc-async-events-ok");
    return 0;
}
