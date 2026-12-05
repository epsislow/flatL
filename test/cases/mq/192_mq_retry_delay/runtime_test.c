#include "flat_mq.h"
#include "flat_value.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-retry-delay-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, out;
    FlatMqState state;
    FlatMqNoReplyInfo info;
    uint64_t retry_id = 0, fresh_id = 0, got = 0, now_ms = 0, delay_ms = 0;
    int rc = 0;
    memset(&payload, 0, sizeof payload);
    memset(&out, 0, sizeof out);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(coll && pool, 1);
    q = flat_mq_create(192, 2);
    CHECK(q != NULL, 2);
    CHECK(flat_mq_set_retry_policy_ex(q, 3, 25, 2, 40) == 0, 3);
    CHECK(flat_value_set_number(&payload, 1.0) == 0, 4);
    CHECK(flat_mq_send(q, 1, &payload, coll, pool, NULL, &retry_id) == 0, 5);

    /* First failure enters DELAYED: capacity remains occupied, READY stays empty. */
    CHECK(flat_mq_receive(q, 10, coll, pool, NULL, &got, &out) == 0 && got == retry_id, 6);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, retry_id, 10, FLAT_MQ_NO_REPLY_FAIL) == 0, 7);
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 0 && state.delayed == 1 &&
          state.no_reply == 0 && state.total == 1 && state.available == 1, 8);
    now_ms = (uint64_t)flat_time_monotonic_ms();
    delay_ms = flat_mq_next_retry_delay(q, now_ms);
    CHECK(delay_ms >= 20 && delay_ms <= 25, 9);

    /* Fresh READY messages remain dispatchable while the retry is delayed. */
    CHECK(flat_mq_send(q, 2, &payload, coll, pool, NULL, &fresh_id) == 0, 10);
    CHECK(flat_mq_receive(q, 11, coll, pool, NULL, &got, &out) == 0 && got == fresh_id, 11);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_ack(q, fresh_id, 11) == 0, 12);

    /* Force the monotonic deadline due; retry is appended to READY, keeping ID. */
    CHECK(flat_mq_promote_due(q, UINT64_MAX) == 1, 13);
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 1 && state.delayed == 0 && state.total == 1, 14);
    CHECK(flat_mq_receive(q, 12, coll, pool, NULL, &got, &out) == 0 && got == retry_id, 15);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, retry_id, 12, FLAT_MQ_NO_REPLY_PANIC) == 0, 16);
    CHECK(flat_mq_state(q, &state) == 0 && state.delayed == 1 && state.ready == 0, 17);
    now_ms = (uint64_t)flat_time_monotonic_ms();
    delay_ms = flat_mq_next_retry_delay(q, now_ms);
    CHECK(delay_ms >= 35 && delay_ms <= 40, 18);

    /* The second delay is capped at maxRetryDelay; due retry consumes attempt 3. */
    CHECK(flat_mq_promote_due(q, UINT64_MAX) == 1, 19);
    CHECK(flat_mq_receive(q, 13, coll, pool, NULL, &got, &out) == 0 && got == retry_id, 20);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, retry_id, 13, FLAT_MQ_NO_REPLY_FAIL) == 0, 21);
    CHECK(flat_mq_state(q, &state) == 0 && state.no_reply == 1 && state.delayed == 0 &&
          state.ready == 0 && state.total == 1, 22);
    CHECK(flat_mq_copy_no_reply_at(q, 0, &info) == 0 && info.message_id == retry_id &&
          info.attempts == 3 && info.consumer_task_id == 13, 23);
    puts("mq-retry-delay-ok");
done:
    if (q) flat_mq_destroy(q);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
