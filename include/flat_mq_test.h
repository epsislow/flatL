#ifndef FLAT_MQ_TEST_H
#define FLAT_MQ_TEST_H

#include "flat_mq.h"

/* Internal deterministic one-shot fault points. Not part of the FlatL native API. */
typedef enum FlatMqTestAllocPoint {
    FLAT_MQ_TEST_ALLOC_SEND_NODE = 1,
    FLAT_MQ_TEST_ALLOC_SEND_COPY = 2,
    FLAT_MQ_TEST_ALLOC_RECEIVE_COUNTER = 3,
    FLAT_MQ_TEST_ALLOC_RECEIVE_COPY = 4,
    FLAT_MQ_TEST_ALLOC_DLQ_NODE = 5,
    FLAT_MQ_TEST_ALLOC_DLQ_COPY = 6,
    FLAT_MQ_TEST_ALLOC_MOVE_NODE = 7,
    FLAT_MQ_TEST_ALLOC_MOVE_COPY = 8
} FlatMqTestAllocPoint;

void flat_mq_test_fail_next_alloc(FlatMq *queue, FlatMqTestAllocPoint point);

#endif
