#include "flat_mq.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-retry-policy-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, out;
    FlatMqState state;
    FlatMqNoReplyInfo info;
    uint64_t id = 0, got = 0;
    int rc = 0;
    memset(&payload, 0, sizeof payload);
    memset(&out, 0, sizeof out);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(coll && pool, 1);
    q = flat_mq_create(190, 2);
    CHECK(q != NULL, 2);
    CHECK(flat_mq_set_retry_policy(q, 2) == 0, 3);
    CHECK(flat_value_set_number(&payload, 77.0) == 0, 4);
    CHECK(flat_mq_send(q, 1, &payload, coll, pool, NULL, &id) == 0 && id == 1, 5);

    /* First FAIL is retried automatically, preserving the original ID. */
    CHECK(flat_mq_receive(q, 10, coll, pool, NULL, &got, &out) == 0 && got == id, 6);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 10, FLAT_MQ_NO_REPLY_FAIL) == 0, 7);
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 1 && state.no_reply == 0 && state.total == 1, 8);
    CHECK(flat_mq_receive(q, 11, coll, pool, NULL, &got, &out) == 0 && got == id, 9);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;

    /* The configured second attempt is the limit; it becomes NO_REPLY. */
    CHECK(flat_mq_no_reply(q, id, 11, FLAT_MQ_NO_REPLY_PANIC) == 0, 10);
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 0 && state.no_reply == 1 && state.total == 1, 11);
    CHECK(flat_mq_copy_no_reply_at(q, 0, &info) == 0 && info.message_id == id &&
          info.attempts == 2 && info.consumer_task_id == 11 && info.reason == FLAT_MQ_NO_REPLY_PANIC, 12);
    CHECK(flat_mq_requeue_no_reply(q, id) == 0, 13);
    CHECK(flat_mq_receive(q, 12, coll, pool, NULL, &got, &out) == 0 && got == id, 14);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 12, FLAT_MQ_NO_REPLY_FAIL) == 0, 15);
    CHECK(flat_mq_state(q, &state) == 0 && state.no_reply == 1 && state.ready == 0, 16);

    /* OK and CANCEL are never automatically retried, even with attempts remaining. */
    CHECK(flat_mq_set_retry_policy(q, 5) == 0, 17);
    CHECK(flat_mq_requeue_no_reply(q, id) == 0, 18);
    CHECK(flat_mq_receive(q, 13, coll, pool, NULL, &got, &out) == 0 && got == id, 19);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 13, FLAT_MQ_NO_REPLY_CANCEL) == 0, 20);
    CHECK(flat_mq_state(q, &state) == 0 && state.no_reply == 1 && state.ready == 0, 21);
    CHECK(flat_mq_set_retry_policy(q, 0) == 0, 22);
    CHECK(flat_mq_requeue_no_reply(q, id) == 0, 23);
    CHECK(flat_mq_receive(q, 14, coll, pool, NULL, &got, &out) == 0 && got == id, 24);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 14, FLAT_MQ_NO_REPLY_FAIL) == 0, 25);
    CHECK(flat_mq_state(q, &state) == 0 && state.no_reply == 1 && state.total == 1, 26);
    puts("mq-retry-policy-ok");
done:
    if (q) flat_mq_destroy(q);
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
