#include "flat_mq.h"
#include "flat_value.h"
#include "flat_time.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x, n) do { if (!(x)) { fprintf(stderr, "mq-retry-validation-fail:%d\n", (n)); rc = (n); goto done; } } while (0)

int main(void) {
    FlatMq *q = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatValue payload, out;
    FlatMqState state;
    uint64_t id = 0, got = 0, delay = 0, now = 0;
    const uint64_t safe = UINT64_C(9007199254740991);
    int rc = 0;
    memset(&payload, 0, sizeof payload); memset(&out, 0, sizeof out);
    coll = flat_coll_create(); pool = flat_pool_create();
    CHECK(coll && pool, 1);
    q = flat_mq_create(194, 2); CHECK(q != NULL, 2);

    /* Invalid backoff values must be rejected without changing the active policy. */
    CHECK(flat_mq_set_retry_policy_ex(q, 3, 10, 2, 0) == 0, 3);
    CHECK(flat_mq_set_retry_policy_ex(q, 3, 10, 0, 0) != 0, 4);
    CHECK(flat_mq_set_retry_policy_ex(q, 3, 10, 1001, 0) != 0, 5);
    CHECK(flat_mq_set_retry_policy_ex(q, safe + 1, 10, 2, 0) != 0, 6);
    CHECK(flat_mq_set_retry_policy_ex(q, 3, safe + 1, 2, 0) != 0, 7);
    CHECK(flat_mq_set_retry_policy_ex(q, 3, 10, 2, safe + 1) != 0, 8);

    /* A capped, very large delay must saturate safely and remain representable. */
    CHECK(flat_mq_set_retry_policy_ex(q, 3, safe, 1000, safe) == 0, 9);
    CHECK(flat_value_set_number(&payload, 42.0) == 0, 10);
    CHECK(flat_mq_send(q, 1, &payload, coll, pool, NULL, &id) == 0, 11);
    CHECK(flat_mq_receive(q, 10, coll, pool, NULL, &got, &out) == 0 && got == id, 12);
    flat_value_release(coll, pool, &out); out.tag = VAL_EMPTY;
    CHECK(flat_mq_no_reply(q, id, 10, FLAT_MQ_NO_REPLY_FAIL) == 0, 13);
    now = (uint64_t)flat_time_monotonic_ms();
    delay = flat_mq_next_retry_delay(q, now);
    CHECK(delay > safe - 1000 && delay <= safe, 14);
    CHECK(flat_mq_state(q, &state) == 0 && state.total == 1 && state.delayed == 1 &&
          state.available == 1 && state.ready == 0, 15);
    CHECK(flat_mq_can_close(q) == -2, 16);
    puts("mq-retry-validation-ok");
done:
    if (out.tag != VAL_EMPTY) flat_value_release(coll, pool, &out);
    if (q) flat_mq_destroy(q);
    if (pool) flat_pool_destroy(pool);
    if (coll) flat_coll_destroy(coll);
    return rc;
}
