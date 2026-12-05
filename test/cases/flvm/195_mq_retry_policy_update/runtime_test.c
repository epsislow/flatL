#include "flat_mq.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-retry-policy-update-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, out;
    FlatMqState state;
    FlatMqNoReplyInfo info;
    uint64_t id = 0, got = 0;
    int rc = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(coll && pool, 1);
    q = flat_mq_create(195, 1); CHECK(q != NULL, 2);
    CHECK(flat_mq_set_retry_policy_ex(q, 4, 100000, 2, 0) == 0, 3);
    CHECK(flat_value_set_number(&payload, 7.0) == 0, 4);
    CHECK(flat_mq_send(q, 1, &payload, coll, pool, NULL, &id) == 0, 5);
    CHECK(flat_mq_receive(q, 10, coll, pool, NULL, &got, &out) == 0 && got == id, 6);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 10, FLAT_MQ_NO_REPLY_FAIL) == 0, 7);

    /* A policy update does not cancel an already scheduled retry/deadline. */
    CHECK(flat_mq_set_retry_policy_ex(q, 1, 0, 2, 0) == 0, 8);
    CHECK(flat_mq_state(q, &state) == 0 && state.delayed == 1 && state.total == 1, 9);
    CHECK(flat_mq_drop_ready(q) == 0, 10); /* DELAYED is not READY and is not dropped. */
    CHECK(flat_mq_ack(q, id, 10) != 0 && flat_mq_nack(q, id, 10, 1) != 0, 11);
    CHECK(flat_mq_copy_by_id(q, id, coll, pool, NULL, &out) == 0 && out.tag == VAL_NUMBER, 12);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_can_close(q) == -2, 13);

    /* Once promoted, the in-progress retry is allowed; the new limit applies
       when that delivery terminates, so it goes straight to NO_REPLY. */
    CHECK(flat_mq_promote_due(q, UINT64_MAX) == 1, 14);
    CHECK(flat_mq_receive(q, 11, coll, pool, NULL, &got, &out) == 0 && got == id, 15);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 11, FLAT_MQ_NO_REPLY_PANIC) == 0, 16);
    CHECK(flat_mq_state(q, &state) == 0 && state.no_reply == 1 && state.delayed == 0 &&
          state.ready == 0 && state.total == 1 && state.available == 0, 17);
    CHECK(flat_mq_copy_no_reply_at(q, 0, &info) == 0 && info.message_id == id &&
          info.attempts == 2 && info.consumer_task_id == 11 &&
          info.reason == FLAT_MQ_NO_REPLY_PANIC, 18);
    CHECK(flat_mq_requeue_no_reply(q, id) == 0, 19);
    CHECK(flat_mq_receive(q, 12, coll, pool, NULL, &got, &out) == 0 && got == id, 20);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_ack(q, id, 12) == 0, 21);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 0 && state.available == 1, 22);
    puts("mq-retry-policy-update-ok");
done:
    if (out.tag != VAL_EMPTY) flat_value_release(coll, pool, &out);
    if (q) flat_mq_destroy(q);
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    return rc;
}
