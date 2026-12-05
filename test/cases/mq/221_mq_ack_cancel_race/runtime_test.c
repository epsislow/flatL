#include "fb_format.h"
#include "flat_mq.h"
#include "flat_mq_runtime.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define ROUNDS 64
#define WAIT_LIMIT 5000

static void pause_short(void) {
    struct timespec ts = {0, 200000L};
    (void)nanosleep(&ts, NULL);
}

static int run_round(const FlatBytecode *bc, int round) {
    FlatRuntime *runtime = flat_runtime_create(NULL);
    FlatTaskId root = 0;
    FlatMqState state;
    FlatMqConsumerStats cancel_stats, ack_stats;
    FlatMqNoReplyInfo nr;
    size_t i;
    int cancel_sent = 0, ack_sent = 0, rc = -1;
    if (!runtime || flat_runtime_task_create(runtime, bc, NULL, &root) != 0 || root != 1 ||
        flat_runtime_task_start(runtime, root) != 0 ||
        flat_runtime_workers_start(runtime, 4, 1) != 0) goto done;

    /* Task IDs are stable in spawn order: 2 deliberately pauses before ACK;
     * 3 commits ACK and then pauses. Publish cancellation at both sides of
     * the settlement boundary while both tasks are still alive. */
    for (i = 0; i < WAIT_LIMIT && (!cancel_sent || !ack_sent); ++i) {
        memset(&cancel_stats, 0, sizeof cancel_stats);
        memset(&ack_stats, 0, sizeof ack_stats);
        if (flat_runtime_mq_consumer_stats(runtime, 1, 2, &cancel_stats) == 0 &&
            cancel_stats.delivered == 1 && !cancel_sent) {
            if (flat_runtime_task_cancel_request(runtime, 2) != 0) goto done;
            cancel_sent = 1;
        }
        if (flat_runtime_mq_consumer_stats(runtime, 1, 3, &ack_stats) == 0 &&
            ack_stats.acked == 1 && !ack_sent) {
            if (flat_runtime_task_cancel_request(runtime, 3) != 0) goto done;
            ack_sent = 1;
        }
        if (flat_runtime_task_state(runtime, root) == FLAT_TASK_FAILED ||
            flat_runtime_task_state(runtime, root) == FLAT_TASK_CANCELLED) goto done;
        if (!cancel_sent || !ack_sent) pause_short();
    }
    if (!cancel_sent || !ack_sent) {
        fprintf(stderr, "MQ ACK/cancel round %d: did not reach both settlement sides\n", round);
        goto done;
    }
    for (i = 0; i < WAIT_LIMIT; ++i) {
        FlatTaskState task_state = flat_runtime_task_state(runtime, root);
        if (task_state == FLAT_TASK_COMPLETED || task_state == FLAT_TASK_FAILED ||
            task_state == FLAT_TASK_CANCELLED) break;
        pause_short();
    }
    if (flat_runtime_task_state(runtime, root) != FLAT_TASK_COMPLETED ||
        flat_runtime_task_state(runtime, 2) != FLAT_TASK_CANCELLED ||
        flat_runtime_task_state(runtime, 3) != FLAT_TASK_CANCELLED ||
        flat_runtime_mq_state(runtime, 1, &state) != 0 ||
        flat_runtime_mq_consumer_stats(runtime, 1, 2, &cancel_stats) != 0 ||
        flat_runtime_mq_consumer_stats(runtime, 1, 3, &ack_stats) != 0) {
        fprintf(stderr, "MQ ACK/cancel round %d: task or stats finalization mismatch\n", round);
        goto done;
    }
    if (state.ready != 0 || state.in_flight != 0 || state.no_reply != 1 ||
        state.total != 1 || cancel_stats.cancelled != 1 || cancel_stats.acked != 0 ||
        ack_stats.acked != 1 || ack_stats.cancelled != 0) {
        fprintf(stderr, "MQ ACK/cancel round %d: bad final state ready=%zu flight=%zu nr=%zu total=%zu cancel=%llu ack=%llu\n",
                round, state.ready, state.in_flight, state.no_reply, state.total,
                (unsigned long long)cancel_stats.cancelled,
                (unsigned long long)ack_stats.acked);
        goto done;
    }
    memset(&nr, 0, sizeof nr);
    if (flat_runtime_mq_get_no_reply(runtime, 1, 0, &nr) != 0 ||
        nr.reason != FLAT_MQ_NO_REPLY_CANCEL || nr.consumer_task_id != 2) {
        fprintf(stderr, "MQ ACK/cancel round %d: cancellation NO_REPLY metadata mismatch\n", round);
        goto done;
    }
    if (flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
    for (i = 0; i < WAIT_LIMIT &&
         flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
        pause_short();
    if (flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE ||
        flat_runtime_workers_join(runtime) != 0) goto done;
    rc = 0;
done:
    if (rc != 0 && runtime)
        fprintf(stderr, "MQ ACK/cancel round %d failed root=%d c2=%d c3=%d lifecycle=%d\n",
                round, (int)flat_runtime_task_state(runtime, 1),
                (int)flat_runtime_task_state(runtime, 2),
                (int)flat_runtime_task_state(runtime, 3), (int)flat_runtime_lifecycle(runtime));
    if (runtime) {
        if (flat_runtime_lifecycle(runtime) != FLAT_RUNTIME_STOPPED) {
            (void)flat_runtime_shutdown_request(runtime, FLAT_RUNTIME_SHUTDOWN_CANCEL);
            for (i = 0; i < WAIT_LIMIT &&
                 flat_runtime_shutdown_status(runtime) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i)
                pause_short();
            if (flat_runtime_lifecycle(runtime) == FLAT_RUNTIME_STOPPED)
                (void)flat_runtime_workers_join(runtime);
        }
        if (root) (void)flat_runtime_task_destroy(runtime, root);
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
    for (i = 1; i <= ROUNDS; ++i) {
        if (run_round(&bc, i) != 0) {
            flat_fb_free(&bc);
            return 4;
        }
    }
    flat_fb_free(&bc);
    printf("mq-ack-cancel-race-ok rounds=%d ack-before-cancel=1 cancel-before-ack=1\n", ROUNDS);
    return 0;
}
