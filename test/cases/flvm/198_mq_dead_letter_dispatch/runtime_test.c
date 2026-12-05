#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_mq_runtime.h"
#include "flat_value.h"
#include "flat_task.h"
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
    FlatStringPool *pool = NULL; FlatMqId source = 0, dlq = 0;
    FlatEventSubscriptionId sub = 0; FlatEventSubscriptionOptions options;
    FlatValue payload, out; FlatMqState source_state, dlq_state;
    uint64_t message_id = 0, got = 0, turns = 0; size_t dropped = 0;
    FILE *capture = NULL; int saved = -1, rc = 0; char output[128];
    memset(&bc, 0, sizeof bc); memset(&options, 0, sizeof options);
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    if (!runtime || !coll || !pool) { rc = 3; goto done; }
    options.mode = FLAT_EVENT_DISPATCH_SERIAL; options.max_active = 1;
    options.queue_capacity = 8; options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    if (flat_runtime_mq_create(runtime, 2, &source) != 0 ||
        flat_runtime_mq_create(runtime, 2, &dlq) != 0) { rc = 4; goto done; }
    if (flat_runtime_mq_set_dead_letter_queue(runtime, source, dlq) != 0) { rc = 5; goto done; }
    if (flat_runtime_event_subscribe_handler_config(runtime, source, "mq", "message", &bc,
            "#onMessage", NULL, 0, NULL, NULL, NULL, &options, &sub) != 0) { rc = 6; goto done; }
    if (flat_value_set_str_inline(&payload, "automatic", 9) != 0 ||
        flat_runtime_mq_try_send(runtime, source, 7, &payload, coll, pool, NULL, &message_id) != 0) {
        rc = 7; goto done;
    }
    capture = capture_begin(&saved); if (!capture) { rc = 8; goto done; }
    if (flat_runtime_schedule(runtime, 32, 0, &turns) != 0 || turns == 0) rc = 9;
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = 10;
    capture = NULL; saved = -1;
    if (!rc && strcmp(output, "failed-handler\n") != 0) rc = 11;
    if (!rc && (flat_runtime_mq_state(runtime, source, &source_state) != 0 ||
        source_state.total != 0 || source_state.no_reply != 0)) rc = 12;
    if (!rc && (flat_runtime_mq_state(runtime, dlq, &dlq_state) != 0 ||
        dlq_state.total != 1 || dlq_state.ready != 1)) rc = 13;
    if (!rc && (flat_runtime_mq_get(runtime, dlq, 0, coll, pool, NULL, &got, &out) != 0 ||
        got != message_id || out.tag != VAL_STR_INLINE ||
        memcmp(out.u.ins.bytes, "automatic", 9) != 0)) rc = 14;
    if (out.tag != VAL_EMPTY) { flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY; }
    if (!rc) {
        FlatVmResult result;
        if (flat_runtime_task_result(runtime, 1, &result) != 0 ||
            result.termination != FLAT_TERM_FAIL || flat_runtime_task_destroy(runtime, 1) != 0) rc = 15;
    }
    if (!rc && flat_runtime_event_unsubscribe(runtime, sub) != 0) rc = 16;
    sub = 0;
    if (!rc && (flat_runtime_mq_drop(runtime, dlq, &dropped) != 0 || dropped != 1)) rc = 17;
    if (!rc && flat_runtime_mq_set_dead_letter_queue(runtime, source, 0) != 0) rc = 18;
    if (!rc && flat_runtime_mq_close(runtime, dlq) != 0) rc = 19; else if (!rc) dlq = 0;
    if (!rc && flat_runtime_mq_close(runtime, source) != 0) rc = 20; else if (!rc) source = 0;
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (out.tag != VAL_EMPTY) flat_value_release(coll, pool, &out);
    if (runtime) {
        if (sub) (void)flat_runtime_event_unsubscribe(runtime, sub);
        if (source && dlq) (void)flat_runtime_mq_set_dead_letter_queue(runtime, source, 0);
        if (dlq) { (void)flat_runtime_mq_drop(runtime, dlq, &dropped); (void)flat_runtime_mq_close(runtime, dlq); }
        if (source) (void)flat_runtime_mq_close(runtime, source);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 21;
    }
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "MQ automatic dead-letter dispatch failed: %d\n", rc); return rc; }
    puts("mq-dead-letter-dispatch-ok"); return 0;
}
