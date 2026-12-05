#include "flat_mq.h"
#include "flat_mq_test.h"
#include "flat_sync.h"
#include "flat_vcx.h"
#include "flat_time.h"

#include <stdlib.h>
#include <string.h>

typedef enum FlatMqMessageState {
    FLAT_MQ_READY = 1,
    FLAT_MQ_IN_FLIGHT = 2,
    FLAT_MQ_NO_REPLY = 3,
    FLAT_MQ_DELAYED = 4
} FlatMqMessageState;

typedef struct FlatMqConsumerCounter {
    uint64_t consumer_id;
    FlatMqConsumerStats stats;
    struct FlatMqConsumerCounter *next;
} FlatMqConsumerCounter;

typedef struct FlatMqMessage {
    uint64_t id;
    uint64_t consumer_id;
    uint64_t last_consumer_id;
    uint64_t attempts;
    FlatMqNoReplyReason no_reply_reason;
    uint64_t retry_at_ms;
    FlatMqMessageState state;
    FlatValue payload;
    struct FlatMqMessage *next;
} FlatMqMessage;

struct FlatMq {
    uint64_t id;
    uint64_t next_message_id;
    size_t capacity;
    size_t total;
    size_t ready;
    size_t in_flight;
    size_t no_reply;
    size_t delayed;
    uint64_t retry_max_attempts;
    uint64_t retry_delay_ms;
    uint64_t retry_backoff;
    uint64_t retry_max_delay_ms;
    FlatMqRetryStats retry_stats;
    FlatMqDlqStats dlq_stats;
    uint64_t send_lock_owner;
    FlatMutex mutex;
    int mutex_ready;
    FlatCollectionPool *coll;
    FlatStringPool *pool;
    FlatMqMessage *head;
    FlatMqMessage *tail;
    FlatMqConsumerCounter *consumers;
    FlatMqTestAllocPoint test_fail_alloc_point;
};

static int mq_test_should_fail(FlatMq *q, FlatMqTestAllocPoint point) {
    if (!q || q->test_fail_alloc_point != point) return 0;
    q->test_fail_alloc_point = 0;
    return 1;
}

void flat_mq_test_fail_next_alloc(FlatMq *q, FlatMqTestAllocPoint point) {
    if (!q) return;
    flat_mutex_lock(&q->mutex);
    q->test_fail_alloc_point = point;
    flat_mutex_unlock(&q->mutex);
}

static void mq_counter_increment(uint64_t *value) {
    const uint64_t max_exact = UINT64_C(9007199254740991);
    if (value && *value < max_exact) ++*value;
}

static FlatMqConsumerCounter *mq_consumer_counter(FlatMq *q, uint64_t consumer_id, int create) {
    FlatMqConsumerCounter *c;
    if (!q || !consumer_id) return NULL;
    for (c = q->consumers; c; c = c->next) if (c->consumer_id == consumer_id) return c;
    if (!create) return NULL;
    c = (FlatMqConsumerCounter *)calloc(1, sizeof *c);
    if (!c) return NULL;
    c->consumer_id = consumer_id;
    c->next = q->consumers;
    q->consumers = c;
    return c;
}

static void mq_message_free(FlatMq *q, FlatMqMessage *m) {
    if (!q || !m) return;
    flat_value_release(q->coll, q->pool, &m->payload);
    free(m);
}

static FlatMqMessage *mq_find_ready_index(FlatMq *q, size_t index) {
    FlatMqMessage *m;
    for (m = q ? q->head : NULL; m; m = m->next) {
        if (m->state != FLAT_MQ_READY) continue;
        if (index-- == 0) return m;
    }
    return NULL;
}

FlatMq *flat_mq_create(uint64_t id, size_t capacity) {
    FlatMq *q;
    if (!id || !capacity) return NULL;
    q = (FlatMq *)calloc(1, sizeof *q);
    if (!q) return NULL;
    q->id = id;
    q->capacity = capacity;
    q->next_message_id = 1;
    if (flat_mutex_init(&q->mutex) != 0) { free(q); return NULL; }
    q->mutex_ready = 1;
    q->coll = flat_coll_create();
    q->pool = flat_pool_create();
    if (!q->coll || !q->pool) { flat_mq_destroy(q); return NULL; }
    return q;
}

void flat_mq_destroy(FlatMq *q) {
    FlatMqMessage *m, *next;
    if (!q) return;
    FlatMqConsumerCounter *c, *cnext;
    for (m = q->head; m; m = next) { next = m->next; mq_message_free(q, m); }
    for (c = q->consumers; c; c = cnext) { cnext = c->next; free(c); }
    flat_coll_destroy(q->coll);
    flat_pool_destroy(q->pool);
    if (q->mutex_ready) (void)flat_mutex_destroy(&q->mutex);
    free(q);
}

uint64_t flat_mq_id(const FlatMq *q) { return q ? q->id : 0; }

static int mq_send_locked(FlatMq *q, uint64_t sender_id, const FlatValue *payload,
                          FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                          FlatFileTable *source_files, uint64_t *out_id) {
    FlatMqMessage *m;
    if (!q || !payload || !source_coll || !source_pool || !out_id) return -1;
    if (q->send_lock_owner) return -2;
    if (q->total >= q->capacity) return 1;
    if (q->next_message_id == 0 || q->next_message_id > UINT64_C(9007199254740991)) return -1;
    if (mq_test_should_fail(q, FLAT_MQ_TEST_ALLOC_SEND_NODE)) return -1;
    m = (FlatMqMessage *)calloc(1, sizeof *m);
    if (!m) return -1;
    if (mq_test_should_fail(q, FLAT_MQ_TEST_ALLOC_SEND_COPY) ||
        flat_value_deep_copy_between(payload, &m->payload, source_coll, source_pool, source_files,
                                     q->coll, q->pool, NULL) != 0) {
        flat_value_release(q->coll, q->pool, &m->payload);
        free(m);
        return -1;
    }
    flat_value_retain(q->coll, q->pool, &m->payload);
    m->id = q->next_message_id++;
    m->state = FLAT_MQ_READY;
    if (q->tail) q->tail->next = m; else q->head = m;
    q->tail = m;
    q->ready++;
    q->total++;
    *out_id = m->id;
    (void)sender_id;
    return 0;
}

int flat_mq_send(FlatMq *q, uint64_t sender_id, const FlatValue *payload,
                 FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                 FlatFileTable *source_files, uint64_t *out_id) {
    int rc;
    if (!q) return -1;
    flat_mutex_lock(&q->mutex);
    rc = mq_send_locked(q, sender_id, payload, source_coll, source_pool, source_files, out_id);
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_try_send(FlatMq *q, uint64_t sender_id, const FlatValue *payload,
                     FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                     FlatFileTable *source_files, uint64_t *out_id) {
    return flat_mq_send(q, sender_id, payload, source_coll, source_pool, source_files, out_id);
}

static int mq_receive_locked(FlatMq *q, uint64_t consumer_id,
                             FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                             FlatFileTable *destination_files, uint64_t *out_id, FlatValue *out_payload) {
    FlatMqMessage *m;
    if (!q || !consumer_id || !destination_coll || !destination_pool || !out_id || !out_payload)
        return -1;
    for (m = q->head; m; m = m->next) if (m->state == FLAT_MQ_READY) break;
    if (!m) return 1;
    {
        FlatMqConsumerCounter *counter = mq_consumer_counter(q, consumer_id, 0);
        int created_counter = 0;
        if (!counter) {
            if (mq_test_should_fail(q, FLAT_MQ_TEST_ALLOC_RECEIVE_COUNTER)) return -1;
            counter = (FlatMqConsumerCounter *)calloc(1, sizeof *counter);
            if (!counter) return -1;
            counter->consumer_id = consumer_id;
            created_counter = 1;
        }
        memset(out_payload, 0, sizeof *out_payload);
        if (mq_test_should_fail(q, FLAT_MQ_TEST_ALLOC_RECEIVE_COPY) ||
            flat_value_deep_copy_between(&m->payload, out_payload, q->coll, q->pool, NULL,
                                         destination_coll, destination_pool, destination_files) != 0) {
            flat_value_release(destination_coll, destination_pool, out_payload);
            if (created_counter) free(counter);
            return -1;
        }
        flat_value_retain(destination_coll, destination_pool, out_payload);
        if (created_counter) {
            counter->next = q->consumers;
            q->consumers = counter;
        }
        m->state = FLAT_MQ_IN_FLIGHT;
        m->consumer_id = consumer_id;
        m->last_consumer_id = consumer_id;
        m->attempts++;
        mq_counter_increment(&counter->stats.delivered);
    }
    q->ready--;
    q->in_flight++;
    *out_id = m->id;
    return 0;
}

int flat_mq_receive(FlatMq *q, uint64_t consumer_id,
                    FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                    FlatFileTable *destination_files, uint64_t *out_id, FlatValue *out_payload) {
    int rc;
    if (!q) return -1;
    flat_mutex_lock(&q->mutex);
    rc = mq_receive_locked(q, consumer_id, destination_coll, destination_pool,
                           destination_files, out_id, out_payload);
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_try_receive(FlatMq *q, uint64_t consumer_id,
                        FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                        FlatFileTable *destination_files, uint64_t *out_id, FlatValue *out_payload) {
    return flat_mq_receive(q, consumer_id, destination_coll, destination_pool,
                           destination_files, out_id, out_payload);
}

int flat_mq_transfer_consumer(FlatMq *q, uint64_t message_id,
                              uint64_t from_consumer, uint64_t to_consumer) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !message_id || !from_consumer || !to_consumer) return -1;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == from_consumer) {
            FlatMqConsumerCounter *from = mq_consumer_counter(q, from_consumer, 0);
            FlatMqConsumerCounter *to = mq_consumer_counter(q, to_consumer, 1);
            if (!to) break;
            if (from && from->stats.delivered) from->stats.delivered--;
            mq_counter_increment(&to->stats.delivered);
            m->consumer_id = to_consumer;
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_release_delivery(FlatMq *q, uint64_t message_id, uint64_t consumer_id) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !message_id || !consumer_id) return -1;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id) {
            m->state = FLAT_MQ_READY;
            m->consumer_id = 0;
            if (q->in_flight) q->in_flight--;
            q->ready++;
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_ack(FlatMq *q, uint64_t message_id, uint64_t consumer_id) {
    FlatMqMessage **link, *m;
    int rc = -1;
    if (!q || !message_id || !consumer_id) return -1;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id) {
            *link = m->next;
            if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
            if (q->in_flight) q->in_flight--;
            if (q->total) q->total--;
            { FlatMqConsumerCounter *c = mq_consumer_counter(q, consumer_id, 0); if (c) mq_counter_increment(&c->stats.acked); }
            mq_message_free(q, m);
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_nack(FlatMq *q, uint64_t message_id, uint64_t consumer_id, int requeue) {
    FlatMqMessage **link, *m;
    int rc = -1;
    if (!q || !message_id || !consumer_id || (requeue != 0 && requeue != 1)) return -1;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id) {
            if (q->in_flight) q->in_flight--;
            { FlatMqConsumerCounter *c = mq_consumer_counter(q, consumer_id, 0); if (c) mq_counter_increment(&c->stats.nacked); }
            if (requeue) {
                m->state = FLAT_MQ_READY; m->consumer_id = 0;
                /* Requeue at FIFO head while preserving the stable message ID. */
                *link = m->next;
                if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
                m->next = q->head; q->head = m; if (!q->tail) q->tail = m;
                q->ready++;
            } else {
                *link = m->next;
                if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
                if (q->total) q->total--;
                mq_message_free(q, m);
            }
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_set_retry_policy_ex(FlatMq *q, uint64_t max_attempts, uint64_t retry_delay_ms,
                                uint64_t backoff, uint64_t max_retry_delay_ms) {
    if (!q || max_attempts > UINT64_C(9007199254740991) ||
        retry_delay_ms > UINT64_C(9007199254740991) ||
        backoff < 1 || backoff > 1000 ||
        max_retry_delay_ms > UINT64_C(9007199254740991)) return -1;
    flat_mutex_lock(&q->mutex);
    q->retry_max_attempts = max_attempts;
    q->retry_delay_ms = retry_delay_ms;
    q->retry_backoff = backoff;
    q->retry_max_delay_ms = max_retry_delay_ms;
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_set_retry_policy(FlatMq *q, uint64_t max_attempts) {
    return flat_mq_set_retry_policy_ex(q, max_attempts, 0, 2, 0);
}

static uint64_t mq_retry_delay_for_attempt(const FlatMq *q, uint64_t attempts) {
    uint64_t delay = q->retry_delay_ms;
    uint64_t i;
    if (!delay) return 0;
    for (i = 1; i < attempts; ++i) {
        if (q->retry_backoff > 1 && delay > UINT64_MAX / q->retry_backoff) {
            delay = UINT64_MAX;
            break;
        }
        delay *= q->retry_backoff;
        if (q->retry_max_delay_ms && delay >= q->retry_max_delay_ms) {
            delay = q->retry_max_delay_ms;
            break;
        }
    }
    if (q->retry_max_delay_ms && delay > q->retry_max_delay_ms)
        delay = q->retry_max_delay_ms;
    return delay;
}

static uint64_t mq_now_ms(void) {
    double now = flat_time_monotonic_ms();
    return now > 0.0 ? (uint64_t)now : 1u;
}

/* Promote due retries to the READY tail. Fresh READY work is therefore not
 * blocked by delayed messages, and retries do not jump ahead of older READY. */
size_t flat_mq_promote_due(FlatMq *q, uint64_t now_ms) {
    FlatMqMessage **link, *m;
    size_t promoted = 0;
    if (!q || !now_ms) return 0;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL;) {
        if (m->state != FLAT_MQ_DELAYED || m->retry_at_ms > now_ms) {
            link = &m->next;
            continue;
        }
        *link = m->next;
        if (q->tail == m) {
            q->tail = q->head;
            while (q->tail && q->tail->next) q->tail = q->tail->next;
        }
        m->retry_at_ms = 0;
        m->state = FLAT_MQ_READY;
        m->next = NULL;
        if (q->tail) q->tail->next = m; else q->head = m;
        q->tail = m;
        q->delayed--;
        q->ready++;
        mq_counter_increment(&q->retry_stats.promoted);
        promoted++;
    }
    flat_mutex_unlock(&q->mutex);
    return promoted;
}

uint64_t flat_mq_next_retry_delay(FlatMq *q, uint64_t now_ms) {
    FlatMqMessage *m;
    uint64_t nearest = UINT64_MAX;
    if (!q || !now_ms) return nearest;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next) {
        if (m->state == FLAT_MQ_DELAYED) {
            uint64_t remaining = m->retry_at_ms > now_ms ? m->retry_at_ms - now_ms : 0;
            if (remaining < nearest) nearest = remaining;
        }
    }
    flat_mutex_unlock(&q->mutex);
    return nearest;
}

/* Both queue mutexes must be held. The destination gets an independent payload
 * copy because every queue owns its own collection/string pools. */
static int mq_dead_letter_locked(FlatMq *source, FlatMq *destination,
                                 uint64_t message_id) {
    FlatMqMessage **link, *m, *copy;
    if (!source || !destination || source == destination ||
        source->id == destination->id || !message_id) return -1;
    for (link = &source->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state != FLAT_MQ_NO_REPLY) return -1;
        if (destination->total >= destination->capacity || destination->send_lock_owner)
            return 1;
        /* Message IDs are queue-local. Refuse a transfer if preserving the
         * source ID would create an ambiguous duplicate in the destination. */
        {
            FlatMqMessage *existing;
            for (existing = destination->head; existing; existing = existing->next)
                if (existing->id == m->id) return -1;
        }
        if (mq_test_should_fail(destination, FLAT_MQ_TEST_ALLOC_DLQ_NODE)) return -1;
        copy = (FlatMqMessage *)calloc(1, sizeof *copy);
        if (!copy) return -1;
        if (mq_test_should_fail(destination, FLAT_MQ_TEST_ALLOC_DLQ_COPY) ||
            flat_value_deep_copy_between(&m->payload, &copy->payload,
                source->coll, source->pool, NULL,
                destination->coll, destination->pool, NULL) != 0) {
            flat_value_release(destination->coll, destination->pool, &copy->payload);
            free(copy);
            return -1;
        }
        flat_value_retain(destination->coll, destination->pool, &copy->payload);
        copy->id = m->id;
        copy->last_consumer_id = m->last_consumer_id;
        copy->attempts = m->attempts;
        copy->no_reply_reason = m->no_reply_reason;
        copy->state = FLAT_MQ_READY;
        copy->next = NULL;

        /* Publish the destination copy only after every allocation/copy succeeds. */
        if (destination->tail) destination->tail->next = copy;
        else destination->head = copy;
        destination->tail = copy;
        destination->ready++;
        destination->total++;
        mq_counter_increment(&destination->dlq_stats.received);

        *link = m->next;
        if (source->tail == m) {
            source->tail = source->head;
            while (source->tail && source->tail->next) source->tail = source->tail->next;
        }
        if (source->no_reply) source->no_reply--;
        if (source->total) source->total--;
        mq_message_free(source, m);
        return 0;
    }
    return -1;
}

static void mq_lock_pair(FlatMq *a, FlatMq *b) {
    if (a->id < b->id) {
        flat_mutex_lock(&a->mutex); flat_mutex_lock(&b->mutex);
    } else {
        flat_mutex_lock(&b->mutex); flat_mutex_lock(&a->mutex);
    }
}

static void mq_unlock_pair(FlatMq *a, FlatMq *b) {
    /* Unlock order is immaterial; use reverse acquisition order for clarity. */
    if (a->id < b->id) {
        flat_mutex_unlock(&b->mutex); flat_mutex_unlock(&a->mutex);
    } else {
        flat_mutex_unlock(&a->mutex); flat_mutex_unlock(&b->mutex);
    }
}

int flat_mq_dead_letter_no_reply(FlatMq *source, FlatMq *destination,
                                 uint64_t message_id) {
    int rc;
    if (!source || !destination || source == destination ||
        source->id == destination->id || !message_id) return -1;
    mq_lock_pair(source, destination);
    rc = mq_dead_letter_locked(source, destination, message_id);
    mq_unlock_pair(source, destination);
    return rc;
}

int flat_mq_no_reply_with_dlq(FlatMq *q, FlatMq *dead_letter_queue,
                              uint64_t message_id, uint64_t consumer_id,
                              FlatMqNoReplyReason reason) {
    FlatMqMessage *m;
    int rc = -1, pair_locked = 0;
    if (!q || !message_id || !consumer_id ||
        reason < FLAT_MQ_NO_REPLY_OK || reason > FLAT_MQ_NO_REPLY_CANCEL ||
        (dead_letter_queue && (dead_letter_queue == q || dead_letter_queue->id == q->id)))
        return -1;
    if (dead_letter_queue) {
        mq_lock_pair(q, dead_letter_queue);
        pair_locked = 1;
    } else {
        flat_mutex_lock(&q->mutex);
    }
    for (m = q->head; m; m = m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id) {
            FlatMqConsumerCounter *counter = mq_consumer_counter(q, consumer_id, 0);
            if (counter) {
                if (reason == FLAT_MQ_NO_REPLY_FAIL) mq_counter_increment(&counter->stats.failed);
                else if (reason == FLAT_MQ_NO_REPLY_PANIC) mq_counter_increment(&counter->stats.panicked);
                else if (reason == FLAT_MQ_NO_REPLY_CANCEL) mq_counter_increment(&counter->stats.cancelled);
            }
            if (reason == FLAT_MQ_NO_REPLY_FAIL) mq_counter_increment(&q->retry_stats.failed);
            else if (reason == FLAT_MQ_NO_REPLY_PANIC) mq_counter_increment(&q->retry_stats.panicked);
            m->last_consumer_id = consumer_id;
            m->no_reply_reason = reason;
            m->consumer_id = 0;
            if (q->in_flight) q->in_flight--;
            if ((reason == FLAT_MQ_NO_REPLY_FAIL || reason == FLAT_MQ_NO_REPLY_PANIC) &&
                q->retry_max_attempts > 0 && m->attempts < q->retry_max_attempts) {
                uint64_t delay = mq_retry_delay_for_attempt(q, m->attempts);
                m->no_reply_reason = 0;
                mq_counter_increment(&q->retry_stats.scheduled);
                if (delay) {
                    if (counter) mq_counter_increment(&counter->stats.retried);
                    uint64_t now = mq_now_ms();
                    m->state = FLAT_MQ_DELAYED;
                    m->retry_at_ms = (UINT64_MAX - now < delay) ? UINT64_MAX : now + delay;
                    q->delayed++;
                } else {
                    if (counter) mq_counter_increment(&counter->stats.retried);
                    FlatMqMessage **link;
                    m->state = FLAT_MQ_READY;
                    for (link = &q->head; *link && *link != m; link = &(*link)->next) {}
                    if (*link == m) *link = m->next;
                    if (q->tail == m) {
                        q->tail = q->head;
                        while (q->tail && q->tail->next) q->tail = q->tail->next;
                    }
                    m->next = q->head;
                    q->head = m;
                    if (!q->tail) q->tail = m;
                    q->ready++;
                }
            } else {
                if ((reason == FLAT_MQ_NO_REPLY_FAIL || reason == FLAT_MQ_NO_REPLY_PANIC) &&
                    q->retry_max_attempts > 0 && m->attempts >= q->retry_max_attempts)
                    mq_counter_increment(&q->retry_stats.exhausted);
                m->state = FLAT_MQ_NO_REPLY;
                q->no_reply++;
                if (counter) mq_counter_increment(&counter->stats.no_reply);
                /* Only FAIL/PANIC are eligible for automatic dead lettering.
                 * A full/unavailable DLQ leaves the message in NO_REPLY. */
                if (dead_letter_queue &&
                    (reason == FLAT_MQ_NO_REPLY_FAIL || reason == FLAT_MQ_NO_REPLY_PANIC))
                    (void)mq_dead_letter_locked(q, dead_letter_queue, message_id);
            }
            rc = 0;
        }
        break;
    }
    if (pair_locked) mq_unlock_pair(q, dead_letter_queue);
    else flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_inflight_ids(FlatMq *q, uint64_t consumer_id,
                         uint64_t **out_ids, size_t *out_count) {
    FlatMqMessage *m;
    uint64_t *ids = NULL;
    size_t count = 0, index = 0;
    if (out_ids) *out_ids = NULL;
    if (out_count) *out_count = 0;
    if (!q || !consumer_id || !out_ids || !out_count) return -1;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next)
        if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id) count++;
    if (count) {
        ids = (uint64_t *)calloc(count, sizeof *ids);
        if (!ids) { flat_mutex_unlock(&q->mutex); return -1; }
        for (m = q->head; m; m = m->next)
            if (m->state == FLAT_MQ_IN_FLIGHT && m->consumer_id == consumer_id)
                ids[index++] = m->id;
    }
    flat_mutex_unlock(&q->mutex);
    *out_ids = ids;
    *out_count = count;
    return 0;
}

int flat_mq_no_reply(FlatMq *q, uint64_t message_id, uint64_t consumer_id,
                     FlatMqNoReplyReason reason) {
    return flat_mq_no_reply_with_dlq(q, NULL, message_id, consumer_id, reason);
}

size_t flat_mq_no_reply_count(FlatMq *q) {
    size_t n = 0;
    if (!q) return 0;
    flat_mutex_lock(&q->mutex); n = q->no_reply; flat_mutex_unlock(&q->mutex);
    return n;
}

int flat_mq_copy_no_reply_at(FlatMq *q, size_t index, FlatMqNoReplyInfo *out) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !out) return -1;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next) {
        if (m->state != FLAT_MQ_NO_REPLY) continue;
        if (index-- != 0) continue;
        out->message_id = m->id;
        out->consumer_task_id = m->last_consumer_id;
        out->attempts = m->attempts;
        out->reason = m->no_reply_reason;
        rc = 0; break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_copy_by_id(FlatMq *q, uint64_t message_id,
                       FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                       FlatFileTable *destination_files, FlatValue *out_payload) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !message_id || !destination_coll || !destination_pool || !out_payload) return -1;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_READY || m->state == FLAT_MQ_DELAYED || m->state == FLAT_MQ_NO_REPLY) {
            memset(out_payload, 0, sizeof *out_payload);
            if (flat_value_deep_copy_between(&m->payload, out_payload, q->coll, q->pool, NULL,
                                             destination_coll, destination_pool, destination_files) == 0) {
                flat_value_retain(destination_coll, destination_pool, out_payload);
                rc = 0;
            }
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_requeue_no_reply(FlatMq *q, uint64_t message_id) {
    FlatMqMessage **link, *m;
    int rc = -1;
    if (!q || !message_id) return -1;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_NO_REPLY) {
            *link = m->next;
            if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
            m->state = FLAT_MQ_READY;
            m->consumer_id = 0;
            m->no_reply_reason = 0;
            m->next = q->head; q->head = m; if (!q->tail) q->tail = m;
            q->no_reply--; q->ready++;
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_discard_no_reply(FlatMq *q, uint64_t message_id) {
    FlatMqMessage **link, *m;
    int rc = -1;
    if (!q || !message_id) return -1;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_NO_REPLY) {
            *link = m->next;
            if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
            q->no_reply--; if (q->total) q->total--;
            mq_message_free(q, m);
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

size_t flat_mq_count(FlatMq *q) {
    size_t n = 0;
    if (!q) return 0;
    flat_mutex_lock(&q->mutex); n = q->ready; flat_mutex_unlock(&q->mutex);
    return n;
}

int flat_mq_copy_ready_info_at(FlatMq *q, size_t index, FlatMqNoReplyInfo *out_info) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !out_info) return -1;
    flat_mutex_lock(&q->mutex);
    m = mq_find_ready_index(q, index);
    if (m) {
        out_info->message_id = m->id;
        out_info->consumer_task_id = m->last_consumer_id;
        out_info->attempts = m->attempts;
        out_info->reason = m->no_reply_reason;
        rc = 0;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

static int mq_move_ready_locked(FlatMq *source, FlatMq *destination, uint64_t message_id) {
    FlatMqMessage **link, *m, *copy, *existing;
    if (!source || !destination || source == destination || source->id == destination->id || !message_id)
        return -1;
    for (link = &source->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state != FLAT_MQ_READY) return -1;
        if (destination->total >= destination->capacity || destination->send_lock_owner) return 1;
        for (existing = destination->head; existing; existing = existing->next)
            if (existing->id == m->id) return -1;
        if (mq_test_should_fail(destination, FLAT_MQ_TEST_ALLOC_MOVE_NODE)) return -1;
        copy = (FlatMqMessage *)calloc(1, sizeof *copy);
        if (!copy) return -1;
        if (mq_test_should_fail(destination, FLAT_MQ_TEST_ALLOC_MOVE_COPY) ||
            flat_value_deep_copy_between(&m->payload, &copy->payload,
                source->coll, source->pool, NULL, destination->coll, destination->pool, NULL) != 0) {
            flat_value_release(destination->coll, destination->pool, &copy->payload);
            free(copy); return -1;
        }
        flat_value_retain(destination->coll, destination->pool, &copy->payload);
        copy->id = m->id;
        copy->last_consumer_id = m->last_consumer_id;
        copy->attempts = m->attempts;
        copy->no_reply_reason = m->no_reply_reason;
        copy->state = FLAT_MQ_READY;
        copy->next = NULL;
        if (destination->tail) destination->tail->next = copy; else destination->head = copy;
        destination->tail = copy; destination->ready++; destination->total++;
        *link = m->next;
        if (source->tail == m) {
            source->tail = source->head;
            while (source->tail && source->tail->next) source->tail = source->tail->next;
        }
        source->ready--; source->total--;
        mq_counter_increment(&source->dlq_stats.requeued);
        mq_message_free(source, m);
        return 0;
    }
    return -1;
}

int flat_mq_requeue_ready_to(FlatMq *source, FlatMq *destination, uint64_t message_id) {
    int rc;
    if (!source || !destination || source == destination || source->id == destination->id) return -1;
    mq_lock_pair(source, destination);
    rc = mq_move_ready_locked(source, destination, message_id);
    mq_unlock_pair(source, destination);
    return rc;
}

int flat_mq_discard_ready(FlatMq *q, uint64_t message_id) {
    FlatMqMessage **link, *m;
    int rc = -1;
    if (!q || !message_id) return -1;
    flat_mutex_lock(&q->mutex);
    for (link = &q->head; (m = *link) != NULL; link = &m->next) {
        if (m->id != message_id) continue;
        if (m->state == FLAT_MQ_READY) {
            *link = m->next;
            if (q->tail == m) { q->tail = q->head; while (q->tail && q->tail->next) q->tail = q->tail->next; }
            q->ready--; q->total--;
            mq_counter_increment(&q->dlq_stats.discarded);
            mq_message_free(q, m);
            rc = 0;
        }
        break;
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_copy_ready_at(FlatMq *q, size_t index, FlatCollectionPool *destination_coll,
                          FlatStringPool *destination_pool, FlatFileTable *destination_files,
                          uint64_t *out_id, FlatValue *out_payload) {
    FlatMqMessage *m;
    int rc = -1;
    if (!q || !destination_coll || !destination_pool || !out_id || !out_payload) return -1;
    flat_mutex_lock(&q->mutex);
    m = mq_find_ready_index(q, index);
    if (m) {
        memset(out_payload, 0, sizeof *out_payload);
        if (flat_value_deep_copy_between(&m->payload, out_payload, q->coll, q->pool, NULL,
                                         destination_coll, destination_pool, destination_files) == 0) {
            flat_value_retain(destination_coll, destination_pool, out_payload);
            *out_id = m->id;
            rc = 0;
        }
    }
    flat_mutex_unlock(&q->mutex);
    return rc;
}

size_t flat_mq_drop_ready(FlatMq *q) {
    FlatMqMessage *m, *prev = NULL, *next;
    size_t dropped = 0;
    if (!q) return 0;
    flat_mutex_lock(&q->mutex);
    for (m = q->head; m; m = next) {
        next = m->next;
        if (m->state == FLAT_MQ_READY) {
            if (prev) prev->next = next; else q->head = next;
            if (q->tail == m) q->tail = prev;
            mq_message_free(q, m);
            q->ready--; q->total--; dropped++;
        } else prev = m;
    }
    flat_mutex_unlock(&q->mutex);
    return dropped;
}

int flat_mq_state(FlatMq *q, FlatMqState *out) {
    if (!q || !out) return -1;
    flat_mutex_lock(&q->mutex);
    memset(out, 0, sizeof *out);
    out->capacity = q->capacity; out->ready = q->ready; out->in_flight = q->in_flight;
    out->no_reply = q->no_reply; out->delayed = q->delayed;
    out->total = q->total; out->available = q->capacity - q->total;
    out->send_locked = q->send_lock_owner != 0; out->send_lock_owner = q->send_lock_owner;
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_consumer_stats(FlatMq *q, uint64_t consumer_id, FlatMqConsumerStats *out_stats) {
    FlatMqConsumerCounter *counter;
    if (!q || !consumer_id || !out_stats) return -1;
    flat_mutex_lock(&q->mutex);
    memset(out_stats, 0, sizeof *out_stats);
    counter = mq_consumer_counter(q, consumer_id, 0);
    if (counter) *out_stats = counter->stats;
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_consumer_stats_total(FlatMq *q, FlatMqConsumerStats *out_stats) {
    FlatMqConsumerCounter *counter;
    if (!q || !out_stats) return -1;
    memset(out_stats, 0, sizeof *out_stats);
    flat_mutex_lock(&q->mutex);
    for (counter = q->consumers; counter; counter = counter->next) {
#define MQ_SUM(field) do { uint64_t v = counter->stats.field; out_stats->field = UINT64_MAX - out_stats->field < v ? UINT64_MAX : out_stats->field + v; } while (0)
        MQ_SUM(delivered); MQ_SUM(acked); MQ_SUM(nacked); MQ_SUM(failed);
        MQ_SUM(panicked); MQ_SUM(cancelled); MQ_SUM(no_reply); MQ_SUM(retried);
#undef MQ_SUM
    }
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_retry_stats(FlatMq *q, FlatMqRetryStats *out_stats) {
    if (!q || !out_stats) return -1;
    flat_mutex_lock(&q->mutex);
    *out_stats = q->retry_stats;
    out_stats->pending = q->delayed;
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_dlq_stats(FlatMq *q, FlatMqDlqStats *out_stats) {
    if (!q || !out_stats) return -1;
    flat_mutex_lock(&q->mutex);
    *out_stats = q->dlq_stats;
    out_stats->pending = (uint64_t)q->ready;
    flat_mutex_unlock(&q->mutex);
    return 0;
}

int flat_mq_send_lock(FlatMq *q, uint64_t owner_id) {
    int rc = 0;
    if (!q || !owner_id) return -1;
    flat_mutex_lock(&q->mutex);
    if (q->send_lock_owner && q->send_lock_owner != owner_id) rc = -2;
    else q->send_lock_owner = owner_id;
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_send_unlock(FlatMq *q, uint64_t owner_id) {
    int rc = 0;
    if (!q || !owner_id) return -1;
    flat_mutex_lock(&q->mutex);
    if (q->send_lock_owner != owner_id) rc = -2;
    else q->send_lock_owner = 0;
    flat_mutex_unlock(&q->mutex);
    return rc;
}

int flat_mq_can_close(FlatMq *q) {
    int rc;
    if (!q) return -1;
    flat_mutex_lock(&q->mutex);
    rc = (q->total == 0 && q->send_lock_owner == 0) ? 0 : -2;
    flat_mutex_unlock(&q->mutex);
    return rc;
}
