#include "flat_runtime_topic.h"
#include "flat_runtime_event.h"

#include <stdlib.h>
#include <string.h>

typedef struct FlatRuntimeTopicEvent {
    char name[FLAT_RUNTIME_TOPIC_NAME_MAX + 1];
    unsigned char closed;
    struct FlatRuntimeTopicEvent *next;
} FlatRuntimeTopicEvent;

typedef struct FlatRuntimeTopic {
    uint64_t id;
    unsigned char closed;
    FlatRuntimeTopicEvent *events;
    struct FlatRuntimeTopic *next;
} FlatRuntimeTopic;

struct FlatRuntimeTopicRegistry {
    FlatRuntimeTopic *head;
    uint64_t next_id;
    uint64_t total_created;
};

static struct FlatRuntimeTopicRegistry *runtime_topics(FlatRuntime *runtime) {
    return (struct FlatRuntimeTopicRegistry *)flat_runtime_topic_registry_ptr(runtime);
}

static FlatRuntimeTopic *topic_find_locked(FlatRuntime *runtime, uint64_t topic_id) {
    struct FlatRuntimeTopicRegistry *reg = runtime_topics(runtime);
    FlatRuntimeTopic *topic;
    if (!reg || topic_id == 0) return NULL;
    for (topic = reg->head; topic; topic = topic->next)
        if (topic->id == topic_id) return topic;
    return NULL;
}

static FlatRuntimeTopicEvent *topic_event_find(FlatRuntimeTopic *topic, const char *name) {
    FlatRuntimeTopicEvent *event;
    if (!topic || !name) return NULL;
    for (event = topic->events; event; event = event->next)
        if (strcmp(event->name, name) == 0) return event;
    return NULL;
}

void *flat_runtime_topic_registry_create(void) {
    struct FlatRuntimeTopicRegistry *reg = calloc(1, sizeof(*reg));
    if (reg) reg->next_id = 1;
    return reg;
}

int flat_runtime_topic_validate_name(const char *name) {
    size_t len;
    size_t i;
    if (!name) return -1;
    len = strlen(name);
    if (len == 0 || len > FLAT_RUNTIME_TOPIC_NAME_MAX) return -1;
    {
        unsigned char first = (unsigned char)name[0];
        if (!((first >= 'A' && first <= 'Z') ||
              (first >= 'a' && first <= 'z'))) return -1;
    }
    for (i = 1; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        int alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        int digit = c >= '0' && c <= '9';
        if (alpha || digit || c == '.' || c == '_' || c == '-') continue;
        return -1;
    }
    return 0;
}

int flat_runtime_topic_create(FlatRuntime *runtime, uint64_t *out_topic_id) {
    struct FlatRuntimeTopicRegistry *reg;
    FlatRuntimeTopic *topic;
    if (!runtime || !out_topic_id) return FLAT_RUNTIME_TOPIC_RUNTIME;
    flat_runtime_scheduler_lock(runtime);
    if (flat_runtime_lifecycle_locked(runtime) != FLAT_RUNTIME_RUNNING) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    }
    reg = runtime_topics(runtime);
    if (!reg) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    }
    if (reg->total_created >= FLAT_RUNTIME_TOPIC_MAX_CREATED) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_LIMIT;
    }
    topic = calloc(1, sizeof(*topic));
    if (!topic) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    }
    topic->id = reg->next_id++;
    reg->total_created++;
    topic->next = reg->head;
    reg->head = topic;
    *out_topic_id = topic->id;
    flat_runtime_scheduler_unlock(runtime);
    return FLAT_RUNTIME_TOPIC_OK;
}

int flat_runtime_topic_create_event(FlatRuntime *runtime, uint64_t topic_id,
                                    const char *event_name) {
    FlatRuntimeTopic *topic;
    FlatRuntimeTopicEvent *event;
    if (!runtime || flat_runtime_topic_validate_name(event_name) != 0)
        return FLAT_RUNTIME_TOPIC_INVALID_NAME;
    flat_runtime_scheduler_lock(runtime);
    if (flat_runtime_lifecycle_locked(runtime) != FLAT_RUNTIME_RUNNING) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    }
    topic = topic_find_locked(runtime, topic_id);
    if (!topic) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC;
    }
    if (topic->closed) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_CLOSED_TOPIC;
    }
    if (topic_event_find(topic, event_name)) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_EXISTS;
    }
    event = calloc(1, sizeof(*event));
    if (!event) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    }
    snprintf(event->name, sizeof event->name, "%s", event_name);
    event->next = topic->events;
    topic->events = event;
    flat_runtime_scheduler_unlock(runtime);
    return FLAT_RUNTIME_TOPIC_OK;
}

int flat_runtime_topic_validate_subscribe_locked(FlatRuntime *runtime, uint64_t topic_id,
                                                 const char *event_name) {
    FlatRuntimeTopic *topic;
    FlatRuntimeTopicEvent *event;
    if (!runtime || flat_runtime_topic_validate_name(event_name) != 0)
        return FLAT_RUNTIME_TOPIC_INVALID_NAME;
    topic = topic_find_locked(runtime, topic_id);
    if (!topic) return FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC;
    if (topic->closed) return FLAT_RUNTIME_TOPIC_CLOSED_TOPIC;
    event = topic_event_find(topic, event_name);
    if (!event) return FLAT_RUNTIME_TOPIC_UNKNOWN_EVENT;
    if (event->closed) return FLAT_RUNTIME_TOPIC_CLOSED_EVENT;
    return FLAT_RUNTIME_TOPIC_OK;
}

int flat_runtime_topic_validate_subscribe(FlatRuntime *runtime, uint64_t topic_id,
                                          const char *event_name) {
    int rc;
    if (!runtime) return FLAT_RUNTIME_TOPIC_RUNTIME;
    flat_runtime_scheduler_lock(runtime);
    rc = flat_runtime_topic_validate_subscribe_locked(runtime, topic_id, event_name);
    flat_runtime_scheduler_unlock(runtime);
    return rc;
}

int flat_runtime_topic_emit(FlatRuntime *runtime, uint64_t topic_id, const char *event_name,
                            const FlatValue *value, FlatCollectionPool *source_coll,
                            FlatStringPool *source_pool, struct FlatFileTable *source_files) {
    int publish_rc;
    if (!runtime || !value || !source_coll || !source_pool)
        return FLAT_RUNTIME_TOPIC_RUNTIME;
    if (topic_id == 0) return FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC;
    if (flat_runtime_topic_validate_name(event_name) != 0)
        return FLAT_RUNTIME_TOPIC_UNKNOWN_EVENT;

    /* The broker validates the topic while holding scheduler_mutex and performs
     * the fan-out before releasing it. This gives emit a single linearization
     * point relative to closeEvent/closeTopic. */
    publish_rc = flat_runtime_event_publish(runtime, topic_id, FLAT_RUNTIME_TOPIC_KIND,
                                            event_name, value, source_coll, source_pool,
                                            source_files);
    if (publish_rc <= -100) return FLAT_RUNTIME_TOPIC_BROKER_STATUS(publish_rc);
    if (publish_rc == -2) return FLAT_RUNTIME_TOPIC_BACKPRESSURE;
    if (publish_rc == -3) return FLAT_RUNTIME_TOPIC_OVERFLOW;
    if (publish_rc < 0) return FLAT_RUNTIME_TOPIC_RUNTIME;
    if (publish_rc == 0) return FLAT_RUNTIME_TOPIC_NO_SUBSCRIBER;
    return FLAT_RUNTIME_TOPIC_OK;
}

int flat_runtime_topic_close_event(FlatRuntime *runtime, uint64_t topic_id,
                                   const char *event_name) {
    FlatRuntimeTopic *topic;
    FlatRuntimeTopicEvent *event;
    int rc;
    if (!runtime || flat_runtime_topic_validate_name(event_name) != 0)
        return FLAT_RUNTIME_TOPIC_INVALID_NAME;
    flat_runtime_scheduler_lock(runtime);
    topic = topic_find_locked(runtime, topic_id);
    if (!topic) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC;
    }
    event = topic_event_find(topic, event_name);
    if (!event) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_UNKNOWN_EVENT;
    }
    event->closed = 1;
    rc = flat_runtime_event_cancel_matching_locked(runtime, topic_id,
                                                   FLAT_RUNTIME_TOPIC_KIND, event_name);
    flat_runtime_scheduler_unlock(runtime);
    flat_runtime_event_wake_scheduler(runtime);
    return rc == 0 ? FLAT_RUNTIME_TOPIC_OK : FLAT_RUNTIME_TOPIC_RUNTIME;
}

int flat_runtime_topic_close_topic(FlatRuntime *runtime, uint64_t topic_id) {
    FlatRuntimeTopic *topic;
    FlatRuntimeTopicEvent *event;
    int rc;
    if (!runtime) return FLAT_RUNTIME_TOPIC_RUNTIME;
    flat_runtime_scheduler_lock(runtime);
    topic = topic_find_locked(runtime, topic_id);
    if (!topic) {
        flat_runtime_scheduler_unlock(runtime);
        return FLAT_RUNTIME_TOPIC_UNKNOWN_TOPIC;
    }
    topic->closed = 1;
    for (event = topic->events; event; event = event->next) event->closed = 1;
    rc = flat_runtime_event_cancel_matching_locked(runtime, topic_id,
                                                   FLAT_RUNTIME_TOPIC_KIND, NULL);
    flat_runtime_scheduler_unlock(runtime);
    flat_runtime_event_wake_scheduler(runtime);
    return rc == 0 ? FLAT_RUNTIME_TOPIC_OK : FLAT_RUNTIME_TOPIC_RUNTIME;
}

int flat_runtime_topic_resource_state(FlatRuntime *runtime, uint64_t topic_id) {
    FlatRuntimeTopic *topic;
    int state = -1;
    if (!runtime || topic_id == 0) return -1;
    flat_runtime_scheduler_lock(runtime);
    topic = topic_find_locked(runtime, topic_id);
    if (topic) state = topic->closed ? 1 : 0;
    flat_runtime_scheduler_unlock(runtime);
    return state;
}

void flat_runtime_topic_destroy_all(FlatRuntime *runtime) {
    struct FlatRuntimeTopicRegistry *reg;
    if (!runtime) return;
    reg = runtime_topics(runtime);
    if (!reg) return;
    while (reg->head) {
        FlatRuntimeTopic *topic = reg->head;
        FlatRuntimeTopicEvent *event;
        reg->head = topic->next;
        while (topic->events) {
            event = topic->events;
            topic->events = event->next;
            free(event);
        }
        free(topic);
    }
    free(reg);
    flat_runtime_topic_registry_set(runtime, NULL);
}

int flat_runtime_topic_telemetry(FlatRuntime *runtime, FlatRuntimeTopicTelemetry *out_items,
                                 size_t capacity, size_t *out_count) {
    struct FlatRuntimeTopicRegistry *reg;
    FlatRuntimeTopic *topic;
    size_t n = 0;
    int truncated = 0;
    if (!runtime || !out_items || !out_count) return -1;
    *out_count = 0;
    flat_runtime_scheduler_lock(runtime);
    reg = runtime_topics(runtime);
    if (!reg) {
        flat_runtime_scheduler_unlock(runtime);
        return 0;
    }
    for (topic = reg->head; topic; topic = topic->next) {
        FlatRuntimeTopicEvent *event;
        if (n >= capacity) {
            truncated = 1;
            break;
        }
        out_items[n].topic_id = topic->id;
        out_items[n].closed = topic->closed ? 1 : 0;
        out_items[n].event_count = 0;
        for (event = topic->events; event; event = event->next) out_items[n].event_count++;
        n++;
    }
    flat_runtime_scheduler_unlock(runtime);
    *out_count = n;
    return truncated ? -2 : 0;
}

int flat_runtime_topic_event_telemetry(FlatRuntime *runtime,
                                       FlatRuntimeTopicEventTelemetry *out_items,
                                       size_t capacity, size_t *out_count) {
    struct FlatRuntimeTopicRegistry *reg;
    FlatRuntimeTopic *topic;
    size_t n = 0;
    int truncated = 0;
    if (!runtime || !out_items || !out_count) return -1;
    *out_count = 0;
    flat_runtime_scheduler_lock(runtime);
    reg = runtime_topics(runtime);
    if (!reg) {
        flat_runtime_scheduler_unlock(runtime);
        return 0;
    }
    for (topic = reg->head; topic; topic = topic->next) {
        FlatRuntimeTopicEvent *event;
        for (event = topic->events; event; event = event->next) {
            if (n >= capacity) {
                truncated = 1;
                goto done;
            }
            out_items[n].topic_id = topic->id;
            snprintf(out_items[n].event_name, sizeof out_items[n].event_name, "%s", event->name);
            out_items[n].closed = (topic->closed || event->closed) ? 1 : 0;
            n++;
        }
    }
done:
    flat_runtime_scheduler_unlock(runtime);
    *out_count = n;
    return truncated ? -2 : 0;
}
