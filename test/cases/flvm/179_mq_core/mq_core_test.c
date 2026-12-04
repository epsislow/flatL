#include "flat_mq.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-core-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *src_coll = NULL, *dst_coll = NULL;
    FlatStringPool *src_pool = NULL, *dst_pool = NULL;
    FlatValue payload, out, item[2];
    FlatMqState state;
    FlatMqNoReplyInfo nr;
    uint64_t id1 = 0, id2 = 0, got = 0, snap = 0;
    uint32_t list_id = 0;
    int rc = 0, len = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    memset(item, 0, sizeof item);
    src_coll = flat_coll_create(); src_pool = flat_pool_create();
    dst_coll = flat_coll_create(); dst_pool = flat_pool_create();
    CHECK(src_coll && src_pool && dst_coll && dst_pool, 1);
    q = flat_mq_create(7, 2);
    CHECK(q && flat_mq_id(q) == 7, 2);

    /* A nested LIST is deep-copied into queue-owned pools. */
    flat_value_set_number(&item[0], 11.0); flat_value_set_number(&item[1], 22.0);
    CHECK(flat_list_build(src_coll, src_pool, item, 2, &list_id) == 0, 3);
    flat_value_set_list(&payload, list_id); flat_value_retain(src_coll, src_pool, &payload);
    CHECK(flat_mq_send(q, 101, &payload, src_coll, src_pool, NULL, &id1) == 0 && id1 == 1, 4);
    flat_value_release(src_coll, src_pool, &payload); payload.tag = VAL_EMPTY;

    flat_value_set_number(&payload, 99.0);
    CHECK(flat_mq_try_send(q, 102, &payload, src_coll, src_pool, NULL, &id2) == 0 && id2 == 2, 5);
    CHECK(flat_mq_try_send(q, 102, &payload, src_coll, src_pool, NULL, &id2) == 1, 6);
    CHECK(flat_mq_count(q) == 2, 7);

    CHECK(flat_mq_copy_ready_at(q, 0, dst_coll, dst_pool, NULL, &snap, &out) == 0 && snap == id1, 8);
    CHECK(out.tag == VAL_LIST && flat_list_len(dst_coll, out.u.coll_id, &len) == 0 && len == 2, 9);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;

    CHECK(flat_mq_receive(q, 201, dst_coll, dst_pool, NULL, &got, &out) == 0 && got == id1, 10);
    CHECK(out.tag == VAL_LIST && flat_list_len(dst_coll, out.u.coll_id, &len) == 0 && len == 2, 11);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_count(q) == 1, 12);
    CHECK(flat_mq_drop_ready(q) == 1, 13); /* IN_FLIGHT is preserved. */
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 0 && state.in_flight == 1 &&
          state.total == 1 && state.available == 1, 14);
    CHECK(flat_mq_can_close(q) == -2, 15);

    CHECK(flat_mq_send_lock(q, 201) == 0, 16);
    CHECK(flat_mq_send_lock(q, 201) == 0, 17); /* owner lock is idempotent */
    CHECK(flat_mq_send_lock(q, 202) == -2, 18);
    CHECK(flat_mq_try_send(q, 201, &payload, src_coll, src_pool, NULL, &id2) == -2, 19);
    CHECK(flat_mq_send_unlock(q, 202) == -2, 20);
    CHECK(flat_mq_send_unlock(q, 201) == 0, 21);
    CHECK(flat_mq_state(q, &state) == 0 && !state.send_locked && state.total == 1, 22);
    CHECK(flat_mq_no_reply(q, got, 201, FLAT_MQ_NO_REPLY_PANIC) == 0, 23);
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 0 && state.in_flight == 0 &&
          state.no_reply == 1 && state.total == 1 && state.available == 1, 24);
    CHECK(flat_mq_no_reply(q, got, 201, FLAT_MQ_NO_REPLY_PANIC) != 0, 25); /* transition is one-shot */
    CHECK(flat_mq_can_close(q) == -2, 26); /* NO_REPLY still owns capacity */
    CHECK(flat_mq_no_reply_count(q) == 1, 27);
    CHECK(flat_mq_copy_no_reply_at(q, 0, &nr) == 0 && nr.message_id == got &&
          nr.consumer_task_id == 201 && nr.attempts == 1 && nr.reason == FLAT_MQ_NO_REPLY_PANIC, 28);
    CHECK(flat_mq_copy_by_id(q, got, dst_coll, dst_pool, NULL, &out) == 0 && out.tag == VAL_LIST, 29);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_requeue_no_reply(q, got) == 0 && flat_mq_count(q) == 1, 30);
    CHECK(flat_mq_receive(q, 202, dst_coll, dst_pool, NULL, &got, &out) == 0, 31);
    CHECK(flat_mq_ack(q, got, 202) == 0, 32);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 0 && state.no_reply == 0, 33);
    puts("mq-core-ok");

done:
    if (out.tag != VAL_EMPTY) flat_value_release(dst_coll, dst_pool, &out);
    if (payload.tag != VAL_EMPTY) flat_value_release(src_coll, src_pool, &payload);
    flat_mq_destroy(q);
    flat_coll_destroy(src_coll); flat_pool_destroy(src_pool);
    flat_coll_destroy(dst_coll); flat_pool_destroy(dst_pool);
    return rc;
}
