#include "flat_mq_runtime.h"
#include "flat_runtime.h"
#include "flat_value.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-dlq-runtime-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatRuntime *runtime = NULL; FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatMqId source = 0, dlq = 0, other = 0; FlatValue payload, out;
    FlatMqState state; uint64_t id = 0, got = 0; size_t dropped = 0; int rc = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    runtime = flat_runtime_create(NULL); coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(runtime && coll && pool, 1);
    CHECK(flat_runtime_mq_create(runtime, 2, &source) == 0, 2);
    CHECK(flat_runtime_mq_create(runtime, 2, &dlq) == 0, 3);
    CHECK(flat_runtime_mq_create(runtime, 2, &other) == 0, 4);
    CHECK(flat_runtime_mq_set_dead_letter_queue(runtime, source, source) != 0, 5);
    CHECK(flat_runtime_mq_set_dead_letter_queue(runtime, source, 999999) != 0, 6);
    CHECK(flat_runtime_mq_set_dead_letter_queue(runtime, source, dlq) == 0, 7);
    CHECK(flat_runtime_mq_set_dead_letter_queue(runtime, dlq, source) != 0, 8);
    CHECK(flat_runtime_mq_close(runtime, dlq) != 0, 9); /* Referenced target cannot close. */
    CHECK(flat_runtime_mq_set_retry_policy(runtime, source, 0) == 0, 10);
    CHECK(flat_value_set_str_inline(&payload, "runtime-dlq", 11) == 0, 11);
    CHECK(flat_runtime_mq_send(runtime, source, 1, &payload, coll, pool, NULL, &id) == 0, 12);
    CHECK(flat_runtime_mq_receive(runtime, source, 42, coll, pool, NULL, &got, &out) == 0 && got == id, 13);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_runtime_mq_no_reply(runtime, source, id, 42) == 0, 14);
    CHECK(flat_runtime_mq_state(runtime, source, &state) == 0 && state.total == 0, 15);
    CHECK(flat_runtime_mq_state(runtime, dlq, &state) == 0 && state.ready == 1 && state.total == 1, 16);
    CHECK(flat_runtime_mq_get(runtime, dlq, 0, coll, pool, NULL, &got, &out) == 0 && got == id &&
          out.tag == VAL_STR_INLINE && memcmp(out.u.ins.bytes, "runtime-dlq", 11) == 0, 17);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_runtime_mq_set_dead_letter_queue(runtime, source, 0) == 0, 18);
    CHECK(flat_runtime_mq_drop(runtime, dlq, &dropped) == 0 && dropped == 1, 19);
    CHECK(flat_runtime_mq_close(runtime, dlq) == 0, 20);
    dlq = 0;
    CHECK(flat_runtime_mq_close(runtime, source) == 0, 21); source = 0;
    CHECK(flat_runtime_mq_close(runtime, other) == 0, 22); other = 0;
    puts("mq-dead-letter-runtime-ok");
done:
    if (out.tag != VAL_EMPTY) flat_value_release(coll, pool, &out);
    if (runtime) {
        if (dlq) (void)flat_runtime_mq_drop(runtime, dlq, NULL);
        if (source) (void)flat_runtime_mq_drop(runtime, source, NULL);
        if (other) (void)flat_runtime_mq_close(runtime, other);
        if (dlq) (void)flat_runtime_mq_close(runtime, dlq);
        if (source) (void)flat_runtime_mq_close(runtime, source);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 23;
    }
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    return rc;
}
