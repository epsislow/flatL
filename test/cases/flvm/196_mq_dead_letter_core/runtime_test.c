#include "flat_mq.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-dlq-core-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *source = NULL, *dlq = NULL;
    FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue payload, out; FlatMqState a, b;
    uint64_t id = 0, got = 0; int rc = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(coll && pool, 1);
    source = flat_mq_create(1961, 2); dlq = flat_mq_create(1962, 1);
    CHECK(source && dlq, 2);
    CHECK(flat_mq_set_retry_policy(source, 0) == 0, 3);
    CHECK(flat_value_set_str_inline(&payload, "quarantine", 10) == 0, 4);
    CHECK(flat_mq_send(source, 1, &payload, coll, pool, NULL, &id) == 0, 5);
    CHECK(flat_mq_receive(source, 10, coll, pool, NULL, &got, &out) == 0 && got == id, 6);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 10, FLAT_MQ_NO_REPLY_FAIL) == 0, 7);
    CHECK(flat_mq_state(source, &a) == 0 && a.total == 0 && a.no_reply == 0 && a.available == 2, 8);
    CHECK(flat_mq_state(dlq, &b) == 0 && b.total == 1 && b.ready == 1 && b.available == 0, 9);
    CHECK(flat_mq_copy_ready_at(dlq, 0, coll, pool, NULL, &got, &out) == 0 && got == id &&
          out.tag == VAL_STR_INLINE && out.u.ins.len == 10 && memcmp(out.u.ins.bytes, "quarantine", 10) == 0, 10);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;

    /* A full DLQ never loses the source message: it remains NO_REPLY. */
    CHECK(flat_mq_send(source, 1, &payload, coll, pool, NULL, &id) == 0, 11);
    CHECK(flat_mq_receive(source, 11, coll, pool, NULL, &got, &out) == 0 && got == id, 12);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 11, FLAT_MQ_NO_REPLY_PANIC) == 0, 13);
    CHECK(flat_mq_state(source, &a) == 0 && a.total == 1 && a.no_reply == 1, 14);
    CHECK(flat_mq_dead_letter_no_reply(source, dlq, id) == 1, 15);
    CHECK(flat_mq_state(source, &a) == 0 && a.no_reply == 1 && a.total == 1, 16);

    /* A successful manual transfer preserves the message ID and frees capacity. */
    CHECK(flat_mq_ack(dlq, got, 99) != 0, 17);
    CHECK(flat_mq_receive(dlq, 20, coll, pool, NULL, &got, &out) == 0, 18);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_ack(dlq, got, 20) == 0, 19);
    CHECK(flat_mq_dead_letter_no_reply(source, dlq, id) == 0, 20);
    CHECK(flat_mq_state(source, &a) == 0 && a.total == 0 && a.available == 2, 21);
    CHECK(flat_mq_state(dlq, &b) == 0 && b.total == 1 && b.ready == 1, 22);
    CHECK(flat_mq_copy_ready_at(dlq, 0, coll, pool, NULL, &got, &out) == 0 && got == id, 23);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_receive(dlq, 30, coll, pool, NULL, &got, &out) == 0 && got == id, 24);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_ack(dlq, id, 30) == 0, 25);

    /* Exhausting a configured retry budget sends FAIL/PANIC to the DLQ. */
    CHECK(flat_mq_set_retry_policy(source, 2) == 0, 26);
    CHECK(flat_mq_send(source, 1, &payload, coll, pool, NULL, &id) == 0, 27);
    CHECK(flat_mq_receive(source, 31, coll, pool, NULL, &got, &out) == 0 && got == id, 28);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 31, FLAT_MQ_NO_REPLY_FAIL) == 0, 29);
    CHECK(flat_mq_state(source, &a) == 0 && a.ready == 1 && a.total == 1, 30);
    CHECK(flat_mq_receive(source, 32, coll, pool, NULL, &got, &out) == 0 && got == id, 31);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 32, FLAT_MQ_NO_REPLY_PANIC) == 0, 32);
    CHECK(flat_mq_state(source, &a) == 0 && a.total == 0, 33);
    CHECK(flat_mq_state(dlq, &b) == 0 && b.ready == 1 && b.total == 1, 34);
    CHECK(flat_mq_receive(dlq, 33, coll, pool, NULL, &got, &out) == 0 && got == id, 35);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_ack(dlq, id, 33) == 0, 36);

    /* OK/CANCEL are not failures and therefore stay in source NO_REPLY. */
    CHECK(flat_mq_send(source, 1, &payload, coll, pool, NULL, &id) == 0, 37);
    CHECK(flat_mq_receive(source, 34, coll, pool, NULL, &got, &out) == 0, 38);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 34, FLAT_MQ_NO_REPLY_OK) == 0, 39);
    CHECK(flat_mq_send(source, 1, &payload, coll, pool, NULL, &got) == 0, 40);
    CHECK(flat_mq_receive(source, 35, coll, pool, NULL, &id, &out) == 0, 41);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply_with_dlq(source, dlq, id, 35, FLAT_MQ_NO_REPLY_CANCEL) == 0, 42);
    CHECK(flat_mq_state(source, &a) == 0 && a.no_reply == 2 && a.total == 2, 43);
    CHECK(flat_mq_state(dlq, &b) == 0 && b.total == 0, 44);
    puts("mq-dead-letter-core-ok");
done:
    if (out.tag != VAL_EMPTY) flat_value_release(coll, pool, &out);
    if (dlq) flat_mq_destroy(dlq);
    if (source) flat_mq_destroy(source);
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    return rc;
}
