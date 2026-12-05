#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_mq_runtime.h"
#include "flat_task.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static FILE *capture_begin(int *saved) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fflush(stdout); *saved = dup(STDOUT_FILENO);
    if (*saved < 0 || dup2(fileno(f), STDOUT_FILENO) < 0) {
        if (*saved >= 0) close(*saved);
        fclose(f);
        return NULL;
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
    FlatEventSubscriptionOptions options; FlatValue payload; FlatVmResult result;
    FlatTaskId task_id = 0; uint64_t sent_id = 0; FILE *capture = NULL; int saved = -1; uint64_t turns = 0;
    char output[128]; int rc = 0;
    memset(&bc, 0, sizeof bc); memset(&options, 0, sizeof options); memset(&payload, 0, sizeof payload);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    if (!runtime || !coll || !pool) { rc = 3; goto done; }
    options.mode = FLAT_EVENT_DISPATCH_PARALLEL; options.max_active = 4;
    options.queue_capacity = 256; options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    if (flat_runtime_mq_create(runtime, 4, &queue) != 0) { fprintf(stderr, "mq create failed\n"); rc = 4; goto done; }
    if (flat_runtime_event_subscribe_handler_config(runtime, queue, "mq", "message", &bc,
            "#onMessage", NULL, 0, NULL, NULL, NULL, &options, &sub) != 0) { fprintf(stderr, "subscribe failed queue=%llu\n", (unsigned long long)queue); rc = 4; goto done; }
    { int send_rc;
      if (flat_value_set_str_inline(&payload, "created", 7) != 0) { fprintf(stderr, "value set failed\n"); rc = 4; goto done; }
      send_rc = flat_runtime_mq_try_send(runtime, queue, 77, &payload, coll, pool, NULL, &sent_id);
      if (send_rc != 0) { fprintf(stderr, "send failed rc=%d\n", send_rc); rc = 4; goto done; }
    }
    capture = capture_begin(&saved); if (!capture) { rc = 5; goto done; }
    if (flat_runtime_schedule(runtime, 32, 0, &turns) != 0 || turns == 0) rc = 6;
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = 7;
    capture = NULL; saved = -1;
    if (!rc && strcmp(output, "1\ncreated\n") != 0) {
        fprintf(stderr, "unexpected MQ handler output: %s", output); rc = 8;
    }
    /* A completed handler without ACK/NACK is now terminal NO_REPLY.
     * It must remain capacity-owning until explicitly discarded. */
    if (!rc) {
        size_t no_reply = 0;
        if (flat_runtime_mq_no_reply_count(runtime, queue, &no_reply) != 0 || no_reply != 1)
            rc = 9;
    }
    /* The scheduler-created handler is the first child task (root task absent). */
    if (!rc) {
        task_id = 1;
        if (flat_runtime_task_result(runtime, task_id, &result) != 0 || result.termination != FLAT_TERM_OK)
            rc = 10;
        if (!rc && flat_runtime_task_destroy(runtime, task_id) != 0) rc = 11;
    }
    if (!rc && flat_runtime_mq_discard(runtime, queue, sent_id) != 0) rc = 12;
    if (!rc && flat_runtime_event_unsubscribe(runtime, sub) != 0) rc = 13;
    sub = 0;
    if (!rc) {
        size_t dropped = 0;
        if (flat_runtime_mq_drop(runtime, queue, &dropped) != 0 || dropped != 0 ||
            flat_runtime_mq_close(runtime, queue) != 0) rc = 14;
    }
    queue = 0;
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof output);
    if (runtime) {
        if (sub) (void)flat_runtime_event_unsubscribe(runtime, sub);
        if (queue) {
            (void)flat_runtime_mq_release_delivery(runtime, queue, sent_id, 1);
            (void)flat_runtime_mq_close(runtime, queue);
        }
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 15;
    }
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "MQ spawnFor delivery test failed: %d\n", rc); return rc; }
    puts("mq-spawnfor-delivery-ok"); return 0;
}
