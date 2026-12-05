#ifndef FLAT_MQ_RUNTIME_H
#define FLAT_MQ_RUNTIME_H

#include "flat_runtime.h"
#include "flat_mq.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t FlatMqId;

/* Runtime-owned bounded MQ registry. Queue operations are serialized with the
 * scheduler while payload copies remain owned by the queue/VM pools. */
int flat_runtime_mq_create(FlatRuntime *runtime, size_t capacity, FlatMqId *out_id);
int flat_runtime_mq_send(FlatRuntime *runtime, FlatMqId id, uint64_t sender_id,
                         const FlatValue *payload, FlatCollectionPool *source_coll,
                         FlatStringPool *source_pool, FlatFileTable *source_files,
                         uint64_t *out_message_id);
int flat_runtime_mq_try_send(FlatRuntime *runtime, FlatMqId id, uint64_t sender_id,
                             const FlatValue *payload, FlatCollectionPool *source_coll,
                             FlatStringPool *source_pool, FlatFileTable *source_files,
                             uint64_t *out_message_id);
int flat_runtime_mq_receive(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id,
                            FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                            FlatFileTable *destination_files, uint64_t *out_message_id,
                            FlatValue *out_payload);
int flat_runtime_mq_try_receive(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id,
                                FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                FlatFileTable *destination_files, uint64_t *out_message_id,
                                FlatValue *out_payload);
int flat_runtime_mq_transfer_consumer(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                                      uint64_t from_consumer, uint64_t to_consumer);
int flat_runtime_mq_release_delivery(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                                     uint64_t consumer_id);
int flat_runtime_mq_ack(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id);
int flat_runtime_mq_nack(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id, int requeue);
int flat_runtime_mq_no_reply(FlatRuntime *runtime, FlatMqId id, uint64_t message_id, uint64_t consumer_id);
int flat_runtime_mq_no_reply_count(FlatRuntime *runtime, FlatMqId id, size_t *out_count);
int flat_runtime_mq_get_no_reply(FlatRuntime *runtime, FlatMqId id, size_t index, FlatMqNoReplyInfo *out_info);
int flat_runtime_mq_get_by_id(FlatRuntime *runtime, FlatMqId id, uint64_t message_id,
                              FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                              FlatFileTable *destination_files, FlatValue *out_payload);
int flat_runtime_mq_requeue(FlatRuntime *runtime, FlatMqId id, uint64_t message_id);
int flat_runtime_mq_discard(FlatRuntime *runtime, FlatMqId id, uint64_t message_id);
int flat_runtime_mq_set_retry_policy(FlatRuntime *runtime, FlatMqId id, uint64_t max_attempts);
/* Configure or clear an automatic dead-letter destination (0 clears it). */
int flat_runtime_mq_set_dead_letter_queue(FlatRuntime *runtime, FlatMqId source_id,
                                          FlatMqId dead_letter_queue_id);
/* Manually transfer a NO_REPLY message to the configured dead-letter queue. */
int flat_runtime_mq_dead_letter(FlatRuntime *runtime, FlatMqId source_id,
                                uint64_t message_id);
/* DLQ administration: metadata is enumerated from READY messages in a queue
 * currently referenced as a dead-letter destination. */
int flat_runtime_mq_dlq_count(FlatRuntime *runtime, FlatMqId dlq_id, size_t *out_count);
int flat_runtime_mq_get_dlq(FlatRuntime *runtime, FlatMqId dlq_id, size_t index, FlatMqNoReplyInfo *out_info);
int flat_runtime_mq_get_dlq_by_id(FlatRuntime *runtime, FlatMqId dlq_id, uint64_t message_id,
                                  FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                                  FlatFileTable *destination_files, FlatValue *out_payload);
int flat_runtime_mq_requeue_from_dlq(FlatRuntime *runtime, FlatMqId dlq_id,
                                     uint64_t message_id, FlatMqId destination_id);
int flat_runtime_mq_discard_dlq(FlatRuntime *runtime, FlatMqId dlq_id, uint64_t message_id);
int flat_runtime_mq_set_retry_policy_ex(FlatRuntime *runtime, FlatMqId id, uint64_t max_attempts,
                                        uint64_t retry_delay_ms, uint64_t backoff,
                                        uint64_t max_retry_delay_ms);
int flat_runtime_mq_count(FlatRuntime *runtime, FlatMqId id, size_t *out_count);
int flat_runtime_mq_get(FlatRuntime *runtime, FlatMqId id, size_t index,
                        FlatCollectionPool *destination_coll, FlatStringPool *destination_pool,
                        FlatFileTable *destination_files, uint64_t *out_message_id,
                        FlatValue *out_payload);
int flat_runtime_mq_drop(FlatRuntime *runtime, FlatMqId id, size_t *out_dropped);
int flat_runtime_mq_state(FlatRuntime *runtime, FlatMqId id, FlatMqState *out_state);
int flat_runtime_mq_consumer_stats(FlatRuntime *runtime, FlatMqId id, uint64_t consumer_id, FlatMqConsumerStats *out_stats);
int flat_runtime_mq_retry_stats(FlatRuntime *runtime, FlatMqId id, FlatMqRetryStats *out_stats);
int flat_runtime_mq_dlq_stats(FlatRuntime *runtime, FlatMqId id, FlatMqDlqStats *out_stats);
int flat_runtime_mq_send_lock(FlatRuntime *runtime, FlatMqId id, uint64_t owner_id);
int flat_runtime_mq_send_unlock(FlatRuntime *runtime, FlatMqId id, uint64_t owner_id);
/* Close only removes an empty, unlocked queue. */
int flat_runtime_mq_close(FlatRuntime *runtime, FlatMqId id);

#ifdef __cplusplus
}
#endif
#endif
