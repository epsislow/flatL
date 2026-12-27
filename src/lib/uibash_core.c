#include "uibash_core_internal.h"

#include <stdlib.h>
#include <string.h>

FlatUibashCore *flat_uibash_core_create(void) {
    FlatUibashCore *core = (FlatUibashCore *)calloc(1, sizeof(*core));
    if (!core) return NULL;
    core->next_term_id = 1;
    core->next_draw_op_id = 1;
    return core;
}

void flat_uibash_core_destroy(FlatUibashCore *core) {
    if (!core) return;
    { size_t i; for (i = 0; i < core->term_count; ++i) { free(core->terms[i].subscriptions); free(core->terms[i].output_buffer); free(core->terms[i].draw_ops); } }
    free(core->terms);
    free(core);
}

int flat_uibash_term_create(FlatUibashCore *core, uint32_t *out_term_id) {
    FlatUibashTerm *grown;
    size_t capacity;
    if (!core || !out_term_id || core->next_term_id == 0) return -1;
    if (core->term_count == core->term_capacity) {
        capacity = core->term_capacity ? core->term_capacity * 2 : 4;
        if (capacity < core->term_capacity || capacity > SIZE_MAX / sizeof(*grown)) return -1;
        grown = (FlatUibashTerm *)realloc(core->terms, capacity * sizeof(*grown));
        if (!grown) return -1;
        core->terms = grown;
        core->term_capacity = capacity;
    }
    *out_term_id = core->next_term_id;
    memset(&core->terms[core->term_count], 0, sizeof(core->terms[core->term_count]));
    core->terms[core->term_count].id = core->next_term_id;
    core->terms[core->term_count].redraw_interval_ms = 1000;
    core->term_count++;
    core->next_term_id = core->next_term_id == UINT32_MAX ? 0 : core->next_term_id + 1;
    return 0;
}

int flat_uibash_term_destroy(FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return -1;
    for (i = 0; i < core->term_count; ++i) {
        if (core->terms[i].id == term_id) {
            free(core->terms[i].subscriptions);
            free(core->terms[i].output_buffer);
            free(core->terms[i].draw_ops);
            if (i + 1 < core->term_count)
                memmove(&core->terms[i], &core->terms[i + 1],
                        (core->term_count - i - 1) * sizeof(*core->terms));
            core->term_count--;
            return 0;
        }
    }
    return -1;
}

FlatUibashTerm *flat_uibash_find_term_internal(FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return NULL;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return &core->terms[i];
    return NULL;
}

int flat_uibash_term_enter(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || term->entered) return -1;
    term->entered = 1;
    term->stopped = 0;
    /* A fresh terminal lease starts a fresh input/terminal observation epoch. */
    term->terminal_rows = 0;
    term->terminal_columns = 0;
    term->terminal_eof = 0;
    term->output_length = 0;
    term->input_head = 0;
    term->input_count = 0;
    term->input_dropped = 0;
    term->input_notification_pending = 0;
    term->escape_length = 0;
    term->escape_started_ms = 0;
    term->escape_state = 0;
    /* Preserve the user-configured interval, but start a fresh redraw epoch. */
    term->redraw_last_ms = 0;
    term->redraw_generation = 0;
    term->redraw_completed_generation = 0;
    term->redraw_claimed_generation = 0;
    term->redraw_has_drawn = 0;
    term->redraw_in_progress = 0;
    return 0;
}

int flat_uibash_term_exit(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !term->entered) return -1;
    term->entered = 0;
    return 0;
}

int flat_uibash_term_stop(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !term->entered) return -1;
    term->stopped = 1;
    return 0;
}

int flat_uibash_term_is_stopped(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || !term_id) return -1;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return core->terms[i].stopped;
    return -1;
}

int flat_uibash_term_exists(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return 0;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return 1;
    return 0;
}

size_t flat_uibash_term_count(const FlatUibashCore *core) {
    return core ? core->term_count : 0;
}

int flat_uibash_term_subscription_add(FlatUibashCore *core, uint32_t term_id,
                                       uint64_t subscription_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    uint64_t *grown;
    size_t capacity;
    if (!term || term->closing || !subscription_id) return -1;
    if (term->subscription_count == term->subscription_capacity) {
        capacity = term->subscription_capacity ? term->subscription_capacity * 2 : 4;
        if (capacity < term->subscription_capacity || capacity > SIZE_MAX / sizeof(*grown)) return -1;
        grown = (uint64_t *)realloc(term->subscriptions, capacity * sizeof(*grown));
        if (!grown) return -1;
        term->subscriptions = grown;
        term->subscription_capacity = capacity;
    }
    term->subscriptions[term->subscription_count++] = subscription_id;
    return 0;
}

int flat_uibash_term_subscription_remove(FlatUibashCore *core, uint64_t subscription_id) {
    size_t i, j;
    if (!core || !subscription_id) return -1;
    for (i = 0; i < core->term_count; ++i) {
        FlatUibashTerm *term = &core->terms[i];
        for (j = 0; j < term->subscription_count; ++j) {
            if (term->subscriptions[j] == subscription_id) {
                if (j + 1 < term->subscription_count)
                    memmove(&term->subscriptions[j], &term->subscriptions[j + 1],
                            (term->subscription_count - j - 1) * sizeof(*term->subscriptions));
                term->subscription_count--;
                return 0;
            }
        }
    }
    return -1;
}

int flat_uibash_term_subscription_begin_close(FlatUibashCore *core, uint32_t term_id,
                                                uint64_t **out_ids, size_t *out_count) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    uint64_t *ids = NULL;
    int already_closing;
    if (!term || !out_ids || !out_count) return -1;
    already_closing = term->closing;
    if (term->subscription_count) {
        ids = (uint64_t *)malloc(term->subscription_count * sizeof(*ids));
        if (!ids) return -1;
        memcpy(ids, term->subscriptions, term->subscription_count * sizeof(*ids));
    }
    term->closing = 1;
    *out_ids = ids;
    *out_count = term->subscription_count;
    return already_closing ? 1 : 0;
}

int flat_uibash_term_set_size(FlatUibashCore *core, uint32_t term_id,
                              unsigned rows, unsigned columns) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || rows == 0 || columns == 0) return -1;
    term->terminal_rows = rows;
    term->terminal_columns = columns;
    return 0;
}

int flat_uibash_term_get_size(const FlatUibashCore *core, uint32_t term_id,
                              unsigned *out_rows, unsigned *out_columns) {
    size_t i;
    if (!core || !term_id || !out_rows || !out_columns) return -1;
    for (i = 0; i < core->term_count; ++i) {
        if (core->terms[i].id == term_id) {
            *out_rows = core->terms[i].terminal_rows;
            *out_columns = core->terms[i].terminal_columns;
            return (*out_rows && *out_columns) ? 1 : 0;
        }
    }
    return -1;
}

int flat_uibash_term_mark_eof(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    if (term->terminal_eof) return 0;
    term->terminal_eof = 1;
    return 1;
}

int flat_uibash_term_is_eof(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || !term_id) return -1;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return core->terms[i].terminal_eof;
    return -1;
}
