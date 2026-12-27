#include "flat_uibash_event.h"
#include "flat_uibash_core.h"

#include "flat_runtime_event.h"
#include "flat_uibash_input.h"
#include "flat_value.h"
#include "flat_uibash_terminal.h"
#include "flat_time.h"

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


static uint64_t uibash_event_monotonic_ms(void) {
    double now = flat_time_monotonic_ms();
    return now > 0.0 ? (uint64_t)now : 0;
}

static int uibash_event_publish_resize(FlatRuntime *runtime, uint32_t term_id,
                                       unsigned rows, unsigned columns,
                                       FlatCollectionPool *source_coll,
                                       FlatStringPool *source_pool,
                                       struct FlatFileTable *source_files) {
    FlatValue items[2], value;
    uint32_t list_id = 0;
    int rc;
    if (flat_value_set_number(&items[0], (double)rows) != 0 ||
        flat_value_set_number(&items[1], (double)columns) != 0 ||
        flat_list_build(source_coll, source_pool, items, 2, &list_id) != 0 ||
        flat_value_set_list(&value, list_id) != 0) return -1;
    rc = flat_runtime_event_publish(runtime, (uint64_t)term_id,
                                    FLAT_UIBASH_EVENT_SOURCE_KIND,
                                    FLAT_UIBASH_EVENT_RESIZE, &value,
                                    source_coll, source_pool, source_files);
    flat_value_release(source_coll, source_pool, &value);
    return rc < 0 ? -1 : rc;
}

static int uibash_event_publish_eof(FlatRuntime *runtime, uint32_t term_id,
                                    FlatCollectionPool *source_coll,
                                    FlatStringPool *source_pool,
                                    struct FlatFileTable *source_files) {
    FlatValue value;
    if (flat_value_set_number(&value, 1.0) != 0) return -1;
    return flat_runtime_event_publish(runtime, (uint64_t)term_id,
                                      FLAT_UIBASH_EVENT_SOURCE_KIND,
                                      FLAT_UIBASH_EVENT_EOF, &value,
                                      source_coll, source_pool, source_files) < 0 ? -1 : 0;
}

int flat_uibash_event_poll_input(FlatRuntime *runtime,
                                FlatUibashCore *core,
                                uint32_t term_id,
                                FlatCollectionPool *source_coll,
                                FlatStringPool *source_pool,
                                struct FlatFileTable *source_files,
                                unsigned *out_terminal_events,
                                size_t *out_bytes_read) {
    unsigned char bytes[256];
    unsigned terminal_events = 0, rows = 0, columns = 0;
    size_t byte_count = 0;
    uint64_t now_ms;
    uint32_t active_term_id = 0;
    int rc, eof_edge = 0, is_eof, term_exists, terminal_active;

    if (!runtime || !core || !term_id || !source_coll || !source_pool ||
        !out_terminal_events || !out_bytes_read) return -1;
    *out_terminal_events = 0;
    *out_bytes_read = 0;
    flat_runtime_scheduler_lock(runtime);
    term_exists = flat_uibash_term_exists(core, term_id);
    is_eof = term_exists ? flat_uibash_term_is_eof(core, term_id) : 0;
    flat_runtime_scheduler_unlock(runtime);
    /* A session may be destroyed after the runtime poller snapshots the
     * process-wide terminal lease. Treat that stale poll as a benign no-op. */
    if (!term_exists) return 0;
    if (is_eof < 0) return -1;
    if (is_eof) {
        *out_terminal_events = FLAT_UIBASH_INPUT_EOF;
        return 0;
    }

    rc = flat_uibash_terminal_poll(core, term_id, 0, bytes, sizeof(bytes),
                                   &byte_count, &terminal_events, &rows, &columns);
    if (rc != 0) {
        /* exit()/destroyTerm() may release the lease while a scheduler worker
         * is between its active-session snapshot and the nonblocking poll. */
        terminal_active = flat_uibash_terminal_active(core, &active_term_id);
        if (terminal_active == 0 ||
            (terminal_active > 0 && active_term_id != term_id)) return 0;
        return -1;
    }
    now_ms = uibash_event_monotonic_ms();
    flat_runtime_scheduler_lock(runtime);
    if (!flat_uibash_term_exists(core, term_id)) {
        flat_runtime_scheduler_unlock(runtime);
        return 0;
    }
    if (byte_count) {
        int feed_rc = flat_uibash_input_feed(core, term_id, bytes, byte_count, now_ms);
        if (feed_rc == -1) {
            flat_runtime_scheduler_unlock(runtime);
            return -1;
        }
    }
    if (flat_uibash_input_tick(core, term_id, now_ms) < 0) {
        flat_runtime_scheduler_unlock(runtime);
        return -1;
    }
    if (rows && columns &&
        flat_uibash_term_set_size(core, term_id, rows, columns) != 0) {
        flat_runtime_scheduler_unlock(runtime);
        return -1;
    }
    if (terminal_events & FLAT_UIBASH_INPUT_EOF) {
        eof_edge = flat_uibash_term_mark_eof(core, term_id);
        if (eof_edge < 0) {
            flat_runtime_scheduler_unlock(runtime);
            return -1;
        }
    }
    flat_runtime_scheduler_unlock(runtime);

    /* Preserve input-before-EOF ordering when a poll reports both conditions. */
    if (flat_uibash_event_publish_input_ready(runtime, core, term_id,
                                               source_coll, source_pool,
                                               source_files) < 0) return -1;
    if ((terminal_events & FLAT_UIBASH_INPUT_RESIZE) &&
        uibash_event_publish_resize(runtime, term_id, rows, columns,
                                    source_coll, source_pool, source_files) < 0) return -1;
    if (eof_edge && uibash_event_publish_eof(runtime, term_id, source_coll,
                                             source_pool, source_files) < 0) return -1;
    *out_terminal_events = terminal_events;
    *out_bytes_read = byte_count;
    return 0;
}
