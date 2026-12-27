#include "flat_runtime.h"
#include "flat_runtime_event.h"
#include "flat_uibash_core.h"
#include "flat_uibash_event.h"
#include "flat_uibash_input.h"
#include "flat_value.h"
#include "flat_number.h"

#include <stdio.h>
#include <string.h>

int main(void) {
    FlatRuntime *runtime = NULL;
    FlatUibashCore *core;
    FlatEventSubscriptionId subscription = 0;
    FlatCollectionPool *source_coll = NULL, *destination_coll = NULL;
    FlatStringPool *source_pool = NULL, *destination_pool = NULL;
    FlatValue event_value;
    uint32_t term_id = 0;
    FlatUibashKey key;
    const unsigned char first[] = { 'a', 'b', 'c' };
    const unsigned char during[] = { 'd' };
    const unsigned char second[] = { 'e' };
    int rc = 0;

    memset(&event_value, 0, sizeof(event_value));
    runtime = flat_runtime_create(NULL);
    if (!runtime) { rc = 1; goto done; }
    core = flat_runtime_uibash_core(runtime);
    if (!core || flat_uibash_term_create(core, &term_id) != 0 ||
        flat_runtime_event_subscribe(runtime, term_id, FLAT_UIBASH_EVENT_SOURCE_KIND,
                                     FLAT_UIBASH_EVENT_INPUT_READY, &subscription) != 0) {
        rc = 2; goto done;
    }
    source_coll = flat_coll_create();
    destination_coll = flat_coll_create();
    source_pool = flat_pool_create();
    destination_pool = flat_pool_create();
    if (!source_coll || !destination_coll || !source_pool || !destination_pool) {
        rc = 3; goto done;
    }

    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_input_feed(core, term_id, first, sizeof(first), 100) != 0) rc = 4;
    flat_runtime_scheduler_unlock(runtime);
    if (rc) goto done;
    if (flat_uibash_event_publish_input_ready(runtime, core, term_id,
                                               source_coll, source_pool, NULL) != 1 ||
        flat_uibash_event_publish_input_ready(runtime, core, term_id,
                                               source_coll, source_pool, NULL) != 0) {
        rc = 5; goto done;
    }
    if (flat_runtime_event_next(runtime, subscription, destination_coll,
                                destination_pool, NULL, &event_value) != 1 ||
        event_value.tag != VAL_NUMBER || flat_number_as_f64(&event_value) != 1.0) {
        rc = 6; goto done;
    }

    /* The consumer starts draining. New keys arriving before the final empty
     * check must be consumed under the same notification, not create another. */
    if (flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'a' ||
        flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'b') {
        rc = 7; goto done;
    }
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_input_feed(core, term_id, during, sizeof(during), 110) != 0) rc = 8;
    flat_runtime_scheduler_unlock(runtime);
    if (rc) goto done;
    if (flat_uibash_event_input_consumer_finish(runtime, core, term_id) != 1) {
        rc = 9; goto done;
    }
    if (flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'c' ||
        flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'd' ||
        flat_uibash_event_input_consumer_finish(runtime, core, term_id) != 0) {
        rc = 10; goto done;
    }
    if (flat_runtime_event_next(runtime, subscription, destination_coll,
                                destination_pool, NULL, &event_value) != 0) {
        rc = 11; goto done;
    }

    /* Once the consumer atomically clears the edge, a later burst publishes a
     * fresh event. This is the lost-wakeup boundary. */
    flat_runtime_scheduler_lock(runtime);
    if (flat_uibash_input_feed(core, term_id, second, sizeof(second), 120) != 0) rc = 12;
    flat_runtime_scheduler_unlock(runtime);
    if (rc) goto done;
    if (flat_uibash_event_publish_input_ready(runtime, core, term_id,
                                               source_coll, source_pool, NULL) != 1 ||
        flat_runtime_event_next(runtime, subscription, destination_coll,
                                destination_pool, NULL, &event_value) != 1 ||
        flat_uibash_input_next(core, term_id, &key) != 1 || key.code != 'e' ||
        flat_uibash_event_input_consumer_finish(runtime, core, term_id) != 0 ||
        /* A duplicate/stale callback after the edge is cleared is an empty
         * queue, not a fatal state error. */
        flat_uibash_event_input_consumer_finish(runtime, core, term_id) != 0 ||
        flat_runtime_event_next(runtime, subscription, destination_coll,
                                destination_pool, NULL, &event_value) != 0) {
        rc = 13; goto done;
    }

done:
    if (runtime && subscription) (void)flat_runtime_event_unsubscribe(runtime, subscription);
    if (source_pool) flat_pool_destroy(source_pool);
    if (destination_pool) flat_pool_destroy(destination_pool);
    if (source_coll) flat_coll_destroy(source_coll);
    if (destination_coll) flat_coll_destroy(destination_coll);
    if (runtime && flat_runtime_destroy(runtime) != 0 && !rc) rc = 14;
    if (rc) {
        fprintf(stderr, "uibash UDE input notification test failed: %d\n", rc);
        return rc;
    }
    return 0;
}
