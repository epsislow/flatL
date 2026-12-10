#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_runtime_topic.h"
#include "flat_value.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define RACE_ROUNDS 64

typedef struct RaceGate { atomic_int go; } RaceGate;
typedef struct SubscribeRace {
    RaceGate *gate; FlatRuntime *runtime; const FlatBytecode *bc;
    const FlatEventSubscriptionOptions *options; uint64_t topic_id;
    const char *event_name; int rc; uint64_t subscription_id;
} SubscribeRace;
typedef struct CloseRace {
    RaceGate *gate; FlatRuntime *runtime; uint64_t topic_id;
    const char *event_name; int rc;
} CloseRace;
typedef struct EmitRace {
    RaceGate *gate; FlatRuntime *runtime; uint64_t topic_id;
    const char *event_name; FlatValue value; FlatCollectionPool *coll;
    FlatStringPool *pool; int rc;
} EmitRace;

static void wait_gate(RaceGate *gate) {
    while (!atomic_load_explicit(&gate->go, memory_order_acquire)) { }
}
static void *subscribe_thread(void *arg) {
    SubscribeRace *r = (SubscribeRace *)arg;
    wait_gate(r->gate);
    r->rc = flat_runtime_event_subscribe_handler_config(r->runtime, r->topic_id,
        FLAT_RUNTIME_TOPIC_KIND, r->event_name, r->bc, "#onEvent", NULL, 0,
        NULL, NULL, NULL, r->options, &r->subscription_id);
    return NULL;
}
static void *close_thread(void *arg) {
    CloseRace *r = (CloseRace *)arg;
    wait_gate(r->gate);
    r->rc = flat_runtime_topic_close_event(r->runtime, r->topic_id, r->event_name);
    return NULL;
}
static void *emit_thread(void *arg) {
    EmitRace *r = (EmitRace *)arg;
    wait_gate(r->gate);
    r->rc = flat_runtime_topic_emit(r->runtime, r->topic_id, r->event_name,
                                    &r->value, r->coll, r->pool, NULL);
    return NULL;
}

static int run_subscribe_close_races(FlatRuntime *runtime, const FlatBytecode *bc,
                                     uint64_t topic_id,
                                     const FlatEventSubscriptionOptions *options) {
    unsigned i;
    for (i = 0; i < RACE_ROUNDS; ++i) {
        char name[FLAT_RUNTIME_TOPIC_NAME_MAX + 1];
        RaceGate gate = { ATOMIC_VAR_INIT(0) };
        SubscribeRace sub;
        CloseRace close;
        pthread_t a, b;
        snprintf(name, sizeof name, "subrace_%03u", i);
        if (flat_runtime_topic_create_event(runtime, topic_id, name) != FLAT_RUNTIME_TOPIC_OK)
            return -1;
        memset(&sub, 0, sizeof sub); memset(&close, 0, sizeof close);
        sub.gate = close.gate = &gate;
        sub.runtime = close.runtime = runtime;
        sub.bc = bc; sub.options = options;
        sub.topic_id = close.topic_id = topic_id;
        sub.event_name = close.event_name = name;
        if (pthread_create(&a, NULL, subscribe_thread, &sub) != 0) return -1;
        if (pthread_create(&b, NULL, close_thread, &close) != 0) {
            atomic_store(&gate.go, 1); pthread_join(a, NULL); return -1;
        }
        atomic_store_explicit(&gate.go, 1, memory_order_release);
        pthread_join(a, NULL); pthread_join(b, NULL);
        if (close.rc != FLAT_RUNTIME_TOPIC_OK) return -1;
        if (sub.rc != 0 && sub.rc != -100 - FLAT_RUNTIME_TOPIC_CLOSED_EVENT) return -1;
        if (flat_runtime_event_count_subscriptions(runtime, topic_id,
                FLAT_RUNTIME_TOPIC_KIND, name) != 0) return -1;
        if (sub.rc == 0 && flat_runtime_event_unsubscribe(runtime, sub.subscription_id) != 0)
            return -1;
    }
    return 0;
}

static int run_emit_close_races(FlatRuntime *runtime, const FlatBytecode *bc,
                                uint64_t topic_id,
                                const FlatEventSubscriptionOptions *options,
                                FlatCollectionPool *coll, FlatStringPool *pool) {
    unsigned i;
    for (i = 0; i < RACE_ROUNDS; ++i) {
        char name[FLAT_RUNTIME_TOPIC_NAME_MAX + 1];
        RaceGate gate = { ATOMIC_VAR_INIT(0) };
        CloseRace close;
        EmitRace emit;
        uint64_t sub_id = 0;
        pthread_t a, b;
        snprintf(name, sizeof name, "emitrace_%03u", i);
        if (flat_runtime_topic_create_event(runtime, topic_id, name) != FLAT_RUNTIME_TOPIC_OK)
            return -1;
        if (flat_runtime_event_subscribe_handler_config(runtime, topic_id,
                FLAT_RUNTIME_TOPIC_KIND, name, bc, "#onEvent", NULL, 0, NULL, NULL,
                NULL, options, &sub_id) != 0) return -1;
        memset(&close, 0, sizeof close); memset(&emit, 0, sizeof emit);
        close.gate = emit.gate = &gate;
        close.runtime = emit.runtime = runtime;
        close.topic_id = emit.topic_id = topic_id;
        close.event_name = emit.event_name = name;
        emit.value.tag = VAL_NULL; emit.coll = coll; emit.pool = pool;
        if (pthread_create(&a, NULL, emit_thread, &emit) != 0) return -1;
        if (pthread_create(&b, NULL, close_thread, &close) != 0) {
            atomic_store(&gate.go, 1); pthread_join(a, NULL); return -1;
        }
        atomic_store_explicit(&gate.go, 1, memory_order_release);
        pthread_join(a, NULL); pthread_join(b, NULL);
        if (close.rc != FLAT_RUNTIME_TOPIC_OK) return -1;
        if (emit.rc != FLAT_RUNTIME_TOPIC_OK &&
            emit.rc != FLAT_RUNTIME_TOPIC_CLOSED_EVENT) return -1;
        if (flat_runtime_event_count_subscriptions(runtime, topic_id,
                FLAT_RUNTIME_TOPIC_KIND, name) != 0) return -1;
        if (flat_runtime_event_unsubscribe(runtime, sub_id) != 0) return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatCollectionPool *coll = NULL;
    FlatStringPool *pool = NULL;
    FlatEventSubscriptionOptions options;
    uint64_t topic_id = 0;
    int rc = 1;
    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    coll = flat_coll_create(); pool = flat_pool_create();
    if (!runtime || !coll || !pool) goto done;
    options.mode = FLAT_EVENT_DISPATCH_PARALLEL;
    options.max_active = 4; options.queue_capacity = 8;
    options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    if (flat_runtime_topic_create(runtime, &topic_id) != FLAT_RUNTIME_TOPIC_OK) goto done;
    if (run_subscribe_close_races(runtime, &bc, topic_id, &options) != 0) goto done;
    if (run_emit_close_races(runtime, &bc, topic_id, &options, coll, pool) != 0) goto done;
    rc = 0;
done:
    if (runtime && flat_runtime_destroy(runtime) != 0) rc = 1;
    if (coll) flat_coll_destroy(coll);
    if (pool) flat_pool_destroy(pool);
    flat_fb_free(&bc);
    if (rc != 0) { fprintf(stderr, "task_ude topic close race test failed\n"); return 4; }
    puts("task-ude-topic-close-races-ok");
    return 0;
}
