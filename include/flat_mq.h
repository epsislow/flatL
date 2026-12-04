#ifndef FLAT_MQ_H
#define FLAT_MQ_H

#include "flat_value.h"
#include <stddef.h>
#include <stdint.h>

typedef struct FlatFileTable FlatFileTable;
typedef struct FlatMq FlatMq;

typedef struct FlatMqState {
    size_t capacity;
    size_t ready;
    size_t in_flight;
    size_t no_reply;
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
size_t flat_mq_count(FlatMq *queue);
int flat_mq_copy_ready_at(FlatMq *queue, size_t index, FlatCollectionPool *destination_coll,
                          FlatStringPool *destination_pool, FlatFileTable *destination_files,
                          uint64_t *out_message_id, FlatValue *out_payload);
size_t flat_mq_drop_ready(FlatMq *queue);
int flat_mq_state(FlatMq *queue, FlatMqState *out_state);
int flat_mq_send_lock(FlatMq *queue, uint64_t owner_id);
int flat_mq_send_unlock(FlatMq *queue, uint64_t owner_id);
/* Close succeeds only for an empty queue with no send-lock owner. */
int flat_mq_can_close(FlatMq *queue);

#endif
