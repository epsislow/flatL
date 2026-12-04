#include "flat_runtime.h"
#include "flat_mq_runtime.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-runtime-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatRuntime *rt = NULL;
    FlatCollectionPool *src_coll = NULL, *dst_coll = NULL;
    FlatStringPool *src_pool = NULL, *dst_pool = NULL;
    FlatValue payload, out;
    FlatMqId q = 0;
    FlatMqState state;
    uint64_t message_id = 0, received_id = 0;
    size_t count = 0, dropped = 0;
    int rc = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    rt = flat_runtime_create(NULL);
    src_coll = flat_coll_create(); src_pool = flat_pool_create();
    dst_coll = flat_coll_create(); dst_pool = flat_pool_create();
    CHECK(rt && src_coll && src_pool && dst_coll && dst_pool, 1);
    CHECK(flat_runtime_mq_create(rt, 2, &q) == 0 && q != 0, 2);
    flat_value_set_number(&payload, 42.0);
    CHECK(flat_runtime_mq_send(rt, q, 10, &payload, src_coll, src_pool, NULL, &message_id) == 0 && message_id == 1, 3);
    CHECK(flat_runtime_mq_count(rt, q, &count) == 0 && count == 1, 4);
    CHECK(flat_runtime_mq_get(rt, q, 0, dst_coll, dst_pool, NULL, &received_id, &out) == 0 &&
          received_id == message_id && out.tag == VAL_NUMBER && flat_number_as_f64(&out) == 42.0, 5);
    flat_value_release(dst_coll, dst_pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_runtime_mq_drop(rt, q, &dropped) == 0 && dropped == 1, 6);
    CHECK(flat_runtime_mq_state(rt, q, &state) == 0 && state.ready == 0 &&
          state.in_flight == 0 && state.total == 0 && state.available == 2, 7);
    CHECK(flat_runtime_mq_close(rt, q) == 0, 8);
    CHECK(flat_runtime_mq_count(rt, q, &count) != 0, 9); /* closed handle invalid */
    CHECK(flat_runtime_mq_create(rt, 1, &q) == 0, 10);
    CHECK(flat_runtime_mq_send_lock(rt, q, 77) == 0, 11);
    CHECK(flat_runtime_mq_send_unlock(rt, q, 77) == 0, 12);
    CHECK(flat_runtime_mq_close(rt, q) == 0, 13);
    CHECK(flat_runtime_destroy(rt) == 0, 14);
    rt = NULL;
    puts("mq-runtime-registry-ok");
done:
    if (out.tag != VAL_EMPTY) flat_value_release(dst_coll, dst_pool, &out);
    if (rt) {
        if (q) (void)flat_runtime_mq_drop(rt, q, &dropped);
        if (q) (void)flat_runtime_mq_close(rt, q);
        (void)flat_runtime_destroy(rt);
    }
    flat_coll_destroy(src_coll); flat_pool_destroy(src_pool);
    flat_coll_destroy(dst_coll); flat_pool_destroy(dst_pool);
    return rc;
}
