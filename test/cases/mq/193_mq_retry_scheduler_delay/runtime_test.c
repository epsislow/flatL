#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_mq_runtime.h"
#include "flat_value.h"
#include "flat_task.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static FILE *capture_begin(int *saved) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fflush(stdout); *saved = dup(STDOUT_FILENO);
    if (*saved < 0 || dup2(fileno(f), STDOUT_FILENO) < 0) {
        if (*saved >= 0) close(*saved);
        fclose(f); return NULL;
    }
    return f;
}
static int capture_end(FILE *f, int saved, char *out, size_t cap) {
    long n; int rc = 0; fflush(stdout);
    if (dup2(saved, STDOUT_FILENO) < 0) rc = -1;
    close(saved);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || (size_t)n >= cap ||
        fseek(f, 0, SEEK_SET) != 0 || fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f); return rc;
}
int main(int argc, char **argv) {
    FlatBytecode bc; FlatRuntime *runtime = NULL; FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL; FlatMqId queue = 0; FlatEventSubscriptionId sub = 0;
    FlatEventSubscriptionOptions options; FlatValue payload; FlatMqNoReplyInfo info;
    FlatMqState state; uint64_t message_id = 0, turns = 0; size_t no_reply = 0;
    FILE *capture = NULL; int saved = -1, rc = 0; char output[128]; double started_ms = 0.0, elapsed_ms = 0.0;
    memset(&bc, 0, sizeof bc); memset(&options, 0, sizeof options); memset(&payload, 0, sizeof payload);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    if (!runtime || !coll || !pool) { rc = 3; goto done; }
    options.mode = FLAT_EVENT_DISPATCH_SERIAL; options.max_active = 1;
    options.queue_capacity = 8; options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    if (flat_runtime_mq_create(runtime, 2, &queue) != 0) { rc = 4; goto done; }
    if (flat_runtime_mq_set_retry_policy_ex(runtime, queue, 2, 20, 2, 100) != 0) { rc = 5; goto done; }
    if (flat_runtime_event_subscribe_handler_config(runtime, queue, "mq", "message", &bc,
            "#onMessage", NULL, 0, NULL, NULL, NULL, &options, &sub) != 0) { rc = 6; goto done; }
    if (flat_value_set_str_inline(&payload, "retry", 5) != 0 ||
        flat_runtime_mq_try_send(runtime, queue, 7, &payload, coll, pool, NULL, &message_id) != 0) {
        rc = 7; goto done;
    }
    capture = capture_begin(&saved); if (!capture) { rc = 8; goto done; }
    started_ms = flat_time_monotonic_ms();
    if (flat_runtime_schedule(runtime, 32, 0, &turns) != 0 || turns == 0) rc = 9;
    elapsed_ms = flat_time_monotonic_ms() - started_ms;
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = 10;
    capture = NULL; saved = -1;
    if (!rc && strcmp(output, "attempt\nattempt\n") != 0) {
        fprintf(stderr, "unexpected delayed retry handler output: [%s]\n", output); rc = 11;
    }
    if (!rc && elapsed_ms < 15.0) rc = 12;
    if (!rc && (flat_runtime_mq_no_reply_count(runtime, queue, &no_reply) != 0 || no_reply != 1)) rc = 13;
    if (!rc && (flat_runtime_mq_get_no_reply(runtime, queue, 0, &info) != 0 ||
        info.message_id != message_id || info.attempts != 2 || info.reason != FLAT_MQ_NO_REPLY_FAIL)) rc = 14;
    if (!rc && (flat_runtime_mq_state(runtime, queue, &state) != 0 || state.ready != 0 ||
        state.delayed != 0 || state.no_reply != 1 || state.total != 1)) rc = 15;
    if (!rc) {
        FlatVmResult task_result;
        FlatTaskId task_id;
        for (task_id = 1; task_id <= 2; ++task_id) {
            if (flat_runtime_task_result(runtime, task_id, &task_result) != 0 ||
                task_result.termination != FLAT_TERM_FAIL ||
                flat_runtime_task_destroy(runtime, task_id) != 0) { rc = 16; break; }
        }
    }
    if (!rc && flat_runtime_mq_discard(runtime, queue, message_id) != 0) rc = 17;
    if (!rc && flat_runtime_event_unsubscribe(runtime, sub) != 0) rc = 18;
    sub = 0;
    if (!rc && flat_runtime_mq_close(runtime, queue) != 0) rc = 19;
    queue = 0;
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (runtime) {
        if (sub) (void)flat_runtime_event_unsubscribe(runtime, sub);
        if (queue) {
            (void)flat_runtime_mq_drop(runtime, queue, &no_reply);
            (void)flat_runtime_mq_discard(runtime, queue, message_id);
            (void)flat_runtime_mq_close(runtime, queue);
        }
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 20;
    }
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "MQ scheduler delayed retry failed: %d\n", rc); return rc; }
    puts("mq-retry-scheduler-delay-ok"); return 0;
}
