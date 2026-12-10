#ifndef FLAT_RUNTIME_TOPIC_H
#define FLAT_RUNTIME_TOPIC_H

#include "flat_runtime.h"
#include "flat_value.h"
#include "vm.h"
#include <stddef.h>
#include <stdint.h>

struct FlatFileTable;

#define FLAT_RUNTIME_TOPIC_KIND "task.topic"
#define FLAT_RUNTIME_TOPIC_NAME_MAX 32
#define FLAT_RUNTIME_TOPIC_MAX_CREATED 8192
/* Private return-code bridge between the generic event broker and task.topic. */
#define FLAT_RUNTIME_TOPIC_BROKER_ERROR(status) (-100 - (int)(status))
#define FLAT_RUNTIME_TOPIC_BROKER_STATUS(rc) (-100 - (int)(rc))

typedef enum FlatRuntimeTopicStatus {
    FLAT_RUNTIME_TOPIC_OK = 0,
    FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC = 1,
    FLAT_RUNTIME_TOPIC_UNKNOWN_EVENT = 2,
    FLAT_RUNTIME_TOPIC_CLOSED_TOPIC = 3,
    FLAT_RUNTIME_TOPIC_CLOSED_EVENT = 4,
    FLAT_RUNTIME_TOPIC_NO_SUBSCRIBER = 5,
    FLAT_RUNTIME_TOPIC_OVERFLOW = 6,
    FLAT_RUNTIME_TOPIC_BACKPRESSURE = 7,
    FLAT_RUNTIME_TOPIC_LIMIT = 8,
    FLAT_RUNTIME_TOPIC_INVALID_NAME = 9,
    FLAT_RUNTIME_TOPIC_EXISTS = 10,
    FLAT_RUNTIME_TOPIC_RUNTIME = -1
} FlatRuntimeTopicStatus;

int flat_runtime_topic_validate_name(const char *name);

void *flat_runtime_topic_registry_create(void);

int flat_runtime_topic_create(FlatRuntime *runtime, uint64_t *out_topic_id);

int flat_runtime_topic_create_event(FlatRuntime *runtime, uint64_t topic_id,
                                    const char *event_name);

int flat_runtime_topic_validate_subscribe(FlatRuntime *runtime, uint64_t topic_id,
                                          const char *event_name);
/* Internal variant: caller must hold the runtime scheduler mutex. */
int flat_runtime_topic_validate_subscribe_locked(FlatRuntime *runtime, uint64_t topic_id,
                                                 const char *event_name);

int flat_runtime_topic_emit(FlatRuntime *runtime, uint64_t topic_id, const char *event_name,
                            const FlatValue *value, FlatCollectionPool *source_coll,
                            FlatStringPool *source_pool, struct FlatFileTable *source_files);

int flat_runtime_topic_close_event(FlatRuntime *runtime, uint64_t topic_id,
                                   const char *event_name);

int flat_runtime_topic_close_topic(FlatRuntime *runtime, uint64_t topic_id);

/* Returns 0 live, 1 closed, -1 unknown. */
int flat_runtime_topic_resource_state(FlatRuntime *runtime, uint64_t topic_id);

void flat_runtime_topic_destroy_all(FlatRuntime *runtime);

typedef struct FlatRuntimeTopicTelemetry {
    uint64_t topic_id;
    int closed;
    size_t event_count;
} FlatRuntimeTopicTelemetry;

typedef struct FlatRuntimeTopicEventTelemetry {
    uint64_t topic_id;
    char event_name[FLAT_RUNTIME_TOPIC_NAME_MAX + 1];
    int closed;
} FlatRuntimeTopicEventTelemetry;

int flat_runtime_topic_telemetry(FlatRuntime *runtime, FlatRuntimeTopicTelemetry *out_items,
                                 size_t capacity, size_t *out_count);

int flat_runtime_topic_event_telemetry(FlatRuntime *runtime,
                                       FlatRuntimeTopicEventTelemetry *out_items,
                                       size_t capacity, size_t *out_count);

#ifdef FLAT_WASM_BUILD
int flat_runtime_wasm_topic_telemetry(FlatRuntimeTopicTelemetry *out_items, size_t capacity,
                                      size_t *out_count);
int flat_runtime_wasm_topic_event_telemetry(FlatRuntimeTopicEventTelemetry *out_items,
                                            size_t capacity, size_t *out_count);
#endif

#endif