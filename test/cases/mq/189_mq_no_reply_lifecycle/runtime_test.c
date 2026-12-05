#include "flat_mq.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-no-reply-lifecycle-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *src_coll = NULL, *dst_coll = NULL;
    FlatStringPool *src_pool = NULL, *dst_pool = NULL;
    FlatValue payload, out;
    FlatMqState state;
    FlatMqNoReplyInfo info;
    uint64_t first = 0, second = 0, third = 0, got = 0, snap = 0;
    size_t i;
    int rc = 0;
    memset(&payload, 0, sizeof payload);
    memset(&out, 0, sizeof out);
    src_coll = flat_coll_create(); src_pool = flat_pool_create();
    dst_coll = flat_coll_create(); dst_pool = flat_pool_create();
    CHECK(src_coll && src_pool && dst_coll && dst_pool, 1);
    q = flat_mq_create(19, 2);
    CHECK(q != NULL, 2);

    flat_value_set_number(&payload, 41.0);
    CHECK(flat_mq_send(q, 100, &payload, src_coll, src_pool, NULL, &first) == 0 && first == 1, 3);
    flat_value_set_number(&payload, 99.0);
    CHECK(flat_mq_send(q, 100, &payload, src_coll, src_pool, NULL, &second) == 0 && second == 2, 4);
    CHECK(flat_mq_send(q, 100, &payload, src_coll, src_pool, NULL, &third) == 1, 5);

    /* First delivery ends without reply; NO_REPLY remains capacity-owning. */
    CHECK(flat_mq_receive(q, 201, dst_coll, dst_pool, NULL, &got, &out) == 0 && got == first, 6);
    CHECK(out.tag == VAL_NUMBER && flat_number_as_f64(&out) == 41.0, 7);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, first, 201, FLAT_MQ_NO_REPLY_OK) == 0, 8);
    CHECK(flat_mq_no_reply_count(q) == 1, 9);
    CHECK(flat_mq_copy_no_reply_at(q, 1, &info) != 0, 10); /* Out-of-range metadata index. */
    CHECK(flat_mq_copy_no_reply_at(q, 0, &info) == 0 && info.message_id == first &&
          info.consumer_task_id == 201 && info.attempts == 1 && info.reason == FLAT_MQ_NO_REPLY_OK, 11);
    CHECK(flat_mq_copy_by_id(q, first, dst_coll, dst_pool, NULL, &out) == 0 &&
          out.tag == VAL_NUMBER && flat_number_as_f64(&out) == 41.0, 12);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_copy_by_id(q, second, dst_coll, dst_pool, NULL, &out) == 0 &&
          out.tag == VAL_NUMBER && flat_number_as_f64(&out) == 99.0, 13);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_copy_by_id(q, UINT64_C(999), dst_coll, dst_pool, NULL, &out) != 0, 14);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 2 && state.no_reply == 1 &&
          state.ready == 1 && state.available == 0, 15);

    /* Requeue keeps ID and payload, and places the message at FIFO head. */
    CHECK(flat_mq_requeue_no_reply(q, first) == 0, 16);
    CHECK(flat_mq_requeue_no_reply(q, first) != 0, 17); /* A second transition is rejected. */
    CHECK(flat_mq_copy_ready_at(q, 0, dst_coll, dst_pool, NULL, &snap, &out) == 0 && snap == first, 18);
    CHECK(out.tag == VAL_NUMBER && flat_number_as_f64(&out) == 41.0, 19);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_state(q, &state) == 0 && state.ready == 2 && state.no_reply == 0 && state.total == 2, 20);

    /* A second delivery increments attempts; metadata reports latest consumer. */
    CHECK(flat_mq_receive(q, 202, dst_coll, dst_pool, NULL, &got, &out) == 0 && got == first, 21);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, first, 202, FLAT_MQ_NO_REPLY_FAIL) == 0, 22);
    CHECK(flat_mq_copy_no_reply_at(q, 0, &info) == 0 && info.message_id == first &&
          info.consumer_task_id == 202 && info.attempts == 2 && info.reason == FLAT_MQ_NO_REPLY_FAIL, 23);
    CHECK(flat_mq_requeue_no_reply(q, first) == 0, 24);
    CHECK(flat_mq_requeue_no_reply(q, first) != 0, 25);

    /* Discard is terminal, rejects repeats, and frees exactly one capacity slot. */
    CHECK(flat_mq_receive(q, 203, dst_coll, dst_pool, NULL, &got, &out) == 0 && got == first, 26);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, first, 203, FLAT_MQ_NO_REPLY_CANCEL) == 0, 27);
    CHECK(flat_mq_discard_no_reply(q, first) == 0, 28);
    CHECK(flat_mq_discard_no_reply(q, first) != 0, 29);
    CHECK(flat_mq_no_reply_count(q) == 0, 30);
    CHECK(flat_mq_copy_by_id(q, first, dst_coll, dst_pool, NULL, &out) != 0, 31);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 1 && state.ready == 1 &&
          state.no_reply == 0 && state.available == 1, 32);
    CHECK(flat_mq_send(q, 100, &payload, src_coll, src_pool, NULL, &third) == 0 && third == 3, 33);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 2 && state.available == 0, 34);

    /* Zero/large metadata iteration boundaries are safe at the core API. */
    for (i = 0; i < flat_mq_no_reply_count(q); ++i) CHECK(flat_mq_copy_no_reply_at(q, i, &info) == 0, 35);
    puts("mq-no-reply-lifecycle-ok");

done:
    if (out.tag != VAL_EMPTY) flat_value_release(dst_coll, dst_pool, &out);
    flat_mq_destroy(q);
    flat_coll_destroy(src_coll); flat_pool_destroy(src_pool);
    flat_coll_destroy(dst_coll); flat_pool_destroy(dst_pool);
    return rc;
}
