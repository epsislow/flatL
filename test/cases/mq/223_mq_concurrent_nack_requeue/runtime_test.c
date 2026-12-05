#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WAIT_LIMIT 15000
#define WORKER_ROUNDS 10

static void pause_one_ms(void) {
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 1000000L;
    (void)nanosleep(&ts, NULL);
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
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        (size_t)n >= cap || fseek(f, 0, SEEK_SET) != 0 ||
        fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
}

static int verify_output(const char *output, const char *mode, int round) {
    if (strcmp(output, "9\n8\n1\n9\n8\n1\n9\n8\n1\n9\n8\n1\n0\n0\n0\n0\nmq-concurrent-nack-requeue-ok\n") != 0) {
        fprintf(stderr, "MQ concurrent NACK/requeue stress %s round %d output mismatch: [%s]\n", mode, round, output);
        return -1;
    }
    return 0;
}

static int run_cooperative(const FlatBytecode *bc) {
    FlatVmResult result;
    FILE *capture;
    int saved = -1, rc;
    char output[256] = {0};
    memset(&result, 0, sizeof result);
    capture = capture_begin(&saved);
    if (!capture) return -1;
    rc = flat_runtime_run_scheduled(bc, NULL, &result);
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = -1;
    if (rc != 0 || result.exit_code != 0 || result.termination != FLAT_TERM_OK ||
        result.state != FLAT_VM_COMPLETED || verify_output(output, "cooperative", 1) != 0) {
        fprintf(stderr, "MQ concurrent-settlement-stress cooperative runtime failed rc=%d exit=%d term=%d state=%d diagnostic=%s\n",
                rc, result.exit_code, (int)result.termination, (int)result.state, result.diagnostic);
        return -1;
    }
    return 0;
}

static int run_worker_pool(const FlatBytecode *bc, int round) {
    FlatRuntime *runtime = NULL;
    FlatTaskId root_id = 0;
    FlatVmResult result;
    FILE *capture = NULL;
    char output[256] = {0};
    int saved = -1, rc = -1, started = 0, joined = 0;
    size_t i;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root_id) != 0 ||
        flat_runtime_task_start(runtime, root_id) != 0 ||
        flat_runtime_workers_start(runtime, 4, 1) != 0) goto done;
    started = 1;
    capture = capture_begin(&saved);
    if (!capture) goto done;
    for (i = 0; i < WAIT_LIMIT; ++i) {
        FlatTaskState state = flat_runtime_task_state(runtime, root_id);
        if (state == FLAT_TASK_COMPLETED || state == FLAT_TASK_FAILED ||
            state == FLAT_TASK_CANCELLED) break;
        pause_one_ms();
    }
    if (flat_runtime_task_state(runtime, root_id) != FLAT_TASK_COMPLETED) goto done;
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_one_ms();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    joined = 1;
    if (capture_end(capture, saved, output, sizeof output) != 0) {
        capture = NULL; saved = -1; goto done;
    }
    capture = NULL; saved = -1;
    if (verify_output(output, "worker-pool", round) != 0) goto done;
    memset(&result, 0, sizeof result);
    if (flat_runtime_task_result(runtime, root_id, &result) != 0 ||
        result.termination != FLAT_TERM_OK || result.state != FLAT_VM_COMPLETED) goto done;
    rc = 0;
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (runtime) {
        if (started && !joined) {
            (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT &&
                 flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_one_ms();
            if (flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
                (void)flat_runtime_workers_join(runtime);
        }
        if (root_id) (void)flat_runtime_task_destroy(runtime, root_id);
        (void)flat_runtime_destroy(runtime);
    }
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    int i;
    if (argc != 2) return 2;
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_file(argv[1], &bc) != 0) return 3;
    if (run_cooperative(&bc) != 0) {
        flat_fb_free(&bc);
        return 4;
    }
    for (i = 1; i <= WORKER_ROUNDS; ++i) {
        if (run_worker_pool(&bc, i) != 0) {
            flat_fb_free(&bc);
            return 5;
        }
    }
    flat_fb_free(&bc);
    puts("mq-concurrent-nack-requeue-ok cooperative=1 worker_pool=10 messages=32 producers=4 consumers=4 nacked=4 acked=32 queue_empty=1");
    return 0;
}
