#ifndef FLAT_MQ_H
#define FLAT_MQ_H

#include "flat_value.h"
#include <stddef.h>
#include <stdint.h>

typedef struct FlatFileTable FlatFileTable;
typedef struct FlatMq FlatMq;

typedef enum FlatMqNoReplyReason {
    FLAT_MQ_NO_REPLY_OK = 1,
    FLAT_MQ_NO_REPLY_FAIL = 2,
    FLAT_MQ_NO_REPLY_PANIC = 3,
    FLAT_MQ_NO_REPLY_CANCEL = 4
} FlatMqNoReplyReason;

typedef struct FlatMqNoReplyInfo {
    uint64_t message_id;
    uint64_t consumer_task_id;
    uint64_t attempts;
    FlatMqNoReplyReason reason;
} FlatMqNoReplyInfo;

typedef struct FlatMqRetryStats {
    uint64_t scheduled;
    uint64_t pending;
    uint64_t promoted;
    uint64_t exhausted;
    uint64_t failed;
    uint64_t panicked;
} FlatMqRetryStats;

typedef struct FlatMqDlqStats {
    uint64_t received;
    uint64_t pending;
    uint64_t requeued;
    uint64_t discarded;
} FlatMqDlqStats;

typedef struct FlatMqConsumerStats {
    uint64_t delivered;
    uint64_t acked;
    uint64_t nacked;
    uint64_t failed;
    uint64_t panicked;
    uint64_t cancelled;
    uint64_t no_reply;
    uint64_t retried;
} FlatMqConsumerStats;

typedef struct FlatMqState {
    size_t capacity;
    size_t ready;
    size_t in_flight;
    size_t no_reply;
    size_t delayed;
    size_t total;
    size_t available;
    size_t send_waiters;
    size_t receive_waiters;
    int send_locked;
    uint64_t send_lock_owner;
} FlatMqState;

/* Internal bounded queue storage. Runtime registry/scheduler integration is
 * deliberately kept outside this storage primitive. */
FlatMq *flat_mq_create(uint64_t id, size_t capacity);
void flat_mq_destroy(FlatMq *queue);
uint64_t flat_mq_id(const FlatMq *queue);
int flat_mq_send(FlatMq *queue, uint64_t sender_id, const FlatValue *payload,
                 FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                 FlatFileTable *source_files, uint64_t *out_message_id);
int flat_mq_try_send(FlatMq *queue, uint64_t sender_id, const FlatValue *payload,
                     FlatCollectionPool *source_coll, FlatStringPool *source_pool,
                     FlatFileTable *source_files, uint64_t *out_message_id);
/* receive copies payload to destination pools and records an in-flight owner.
 * Returns 0=delivered, 1=empty, -1=invalid/allocation failure. */
int flat_mq_receive(FlatMq *queue, uint64_t consumer_id,
                    FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                    FlatFileTable *destination_files, uint64_t *out_message_id,
                    FlatValue *out_payload);
int flat_mq_try_receive(FlatMq *queue, uint64_t consumer_id,
                        FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                        FlatFileTable *destination_files, uint64_t *out_message_id,
                        FlatValue *out_payload);
/* Internal dispatcher ownership transfer/rollback for a claimed delivery. */
int flat_mq_transfer_consumer(FlatMq *queue, uint64_t message_id,
                              uint64_t from_consumer, uint64_t to_consumer);
int flat_mq_release_delivery(FlatMq *queue, uint64_t message_id, uint64_t consumer_id);
/* ACK deletes an owned in-flight delivery; NACK requeues at FIFO head or discards. */
int flat_mq_ack(FlatMq *queue, uint64_t message_id, uint64_t consumer_id);
int flat_mq_nack(FlatMq *queue, uint64_t message_id, uint64_t consumer_id, int requeue);
/* A terminal consumer without ACK/NACK moves its delivery to NO_REPLY. */
/* max_attempts=0 disables automatic retries. When enabled, FAIL/PANIC
 * terminal outcomes are requeued at FIFO head while attempts < max_attempts.
 * OK and CANCEL always remain NO_REPLY. */
int flat_mq_set_retry_policy(FlatMq *queue, uint64_t max_attempts);
int flat_mq_set_retry_policy_ex(FlatMq *queue, uint64_t max_attempts, uint64_t retry_delay_ms,
                                uint64_t backoff, uint64_t max_retry_delay_ms);
size_t flat_mq_promote_due(FlatMq *queue, uint64_t now_ms);
uint64_t flat_mq_next_retry_delay(FlatMq *queue, uint64_t now_ms);
int flat_mq_no_reply(FlatMq *queue, uint64_t message_id, uint64_t consumer_id, FlatMqNoReplyReason reason);
/* Like flat_mq_no_reply, but atomically transfers terminal FAIL/PANIC messages
 * to dead_letter_queue when retry is disabled/exhausted. If the DLQ is full or
 * copying fails, the message remains safely in source NO_REPLY. */
int flat_mq_no_reply_with_dlq(FlatMq *queue, FlatMq *dead_letter_queue,
                              uint64_t message_id, uint64_t consumer_id,
                              FlatMqNoReplyReason reason);
/* Snapshot every IN_FLIGHT message currently owned by consumer_id. The caller frees out_ids. */
int flat_mq_inflight_ids(FlatMq *queue, uint64_t consumer_id, uint64_t **out_ids, size_t *out_count);
/* Atomically move an existing NO_REPLY message to another queue. Returns
 * 0=transferred, 1=destination full, -1=invalid/not NO_REPLY/copy failure. */
int flat_mq_dead_letter_no_reply(FlatMq *source, FlatMq *destination,
                                 uint64_t message_id);
size_t flat_mq_no_reply_count(FlatMq *queue);
int flat_mq_copy_no_reply_at(FlatMq *queue, size_t index, FlatMqNoReplyInfo *out_info);
int flat_mq_copy_by_id(FlatMq *queue, uint64_t message_id, FlatCollectionPool *destination_coll, FlatStringPool *destination_pool, FlatFileTable *destination_files, FlatValue *out_payload);
int flat_mq_requeue_no_reply(FlatMq *queue, uint64_t message_id);
int flat_mq_discard_no_reply(FlatMq *queue, uint64_t message_id);
size_t flat_mq_count(FlatMq *queue);
int flat_mq_copy_ready_info_at(FlatMq *queue, size_t index, FlatMqNoReplyInfo *out_info);
/* Atomically move a READY message from source to destination, preserving its
 * message ID, payload, attempts, consumer and terminal reason. */
int flat_mq_requeue_ready_to(FlatMq *source, FlatMq *destination, uint64_t message_id);
/* Remove one READY message by ID (used for explicit DLQ discard). */
int flat_mq_discard_ready(FlatMq *queue, uint64_t message_id);
int flat_mq_copy_ready_at(FlatMq *queue, size_t index, FlatCollectionPool *destination_coll,
                          FlatStringPool *destination_pool, FlatFileTable *destination_files,
                          uint64_t *out_message_id, FlatValue *out_payload);
size_t flat_mq_drop_ready(FlatMq *queue);
int flat_mq_state(FlatMq *queue, FlatMqState *out_state);
int flat_mq_consumer_stats(FlatMq *queue, uint64_t consumer_id, FlatMqConsumerStats *out_stats);
int flat_mq_consumer_stats_total(FlatMq *queue, FlatMqConsumerStats *out_stats);
int flat_mq_retry_stats(FlatMq *queue, FlatMqRetryStats *out_stats);
int flat_mq_dlq_stats(FlatMq *queue, FlatMqDlqStats *out_stats);
int flat_mq_send_lock(FlatMq *queue, uint64_t owner_id);
int flat_mq_send_unlock(FlatMq *queue, uint64_t owner_id);
/* Close succeeds only for an empty queue with no send-lock owner. */
int flat_mq_can_close(FlatMq *queue);

#endif
