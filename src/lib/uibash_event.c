#include "flat_uibash_event.h"

#include "flat_runtime_event.h"
#include "flat_uibash_input.h"

int flat_uibash_event_publish_input_ready(FlatRuntime *runtime,
                                          FlatUibashCore *core,
                                          uint32_t term_id,
                                          FlatCollectionPool *source_coll,
                                          FlatStringPool *source_pool,
                                          struct FlatFileTable *source_files) {
    FlatValue value;
    int begin_rc, publish_rc;

    if (!runtime || !core || !term_id || !source_coll || !source_pool) return -1;

    flat_runtime_scheduler_lock(runtime);
    begin_rc = flat_uibash_input_notification_begin(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    if (begin_rc <= 0) return begin_rc;

    if (flat_value_set_number(&value, 1.0) != 0) {
        flat_runtime_scheduler_lock(runtime);
        (void)flat_uibash_input_notification_abort(core, term_id);
        flat_runtime_scheduler_unlock(runtime);
        return -1;
    }

    publish_rc = flat_runtime_event_publish(runtime, (uint64_t)term_id,
                                             FLAT_UIBASH_EVENT_SOURCE_KIND,
                                             FLAT_UIBASH_EVENT_INPUT_READY,
                                             &value, source_coll, source_pool,
                                             source_files);
    if (publish_rc > 0) return 1;

    /* No listener or a rejected publication must not strand the edge. A later
     * poll/feed cycle can retry. If the session was concurrently destroyed,
     * abort simply reports failure and there is no live state to retain. */
    flat_runtime_scheduler_lock(runtime);
    (void)flat_uibash_input_notification_abort(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    return publish_rc == 0 ? 0 : -1;
}

int flat_uibash_event_input_consumer_finish(FlatRuntime *runtime,
                                            FlatUibashCore *core,
                                            uint32_t term_id) {
    int rc;
    if (!runtime || !core || !term_id) return -1;
    flat_runtime_scheduler_lock(runtime);
    rc = flat_uibash_input_notification_finish(core, term_id);
    flat_runtime_scheduler_unlock(runtime);
    return rc;
}
