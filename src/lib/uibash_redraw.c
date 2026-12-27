#include "flat_uibash_redraw.h"
#include "uibash_core_internal.h"

int flat_uibash_redraw_set_interval(FlatUibashCore *core, uint32_t term_id,
                                    uint64_t interval_ms) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    /* Zero selects the documented default cadence; it never disables redraw. */
    term->redraw_interval_ms = interval_ms == 0 ? UINT64_C(1000) : interval_ms;
    return 0;
}

uint64_t flat_uibash_redraw_get_interval(const FlatUibashCore *core,
                                         uint32_t term_id) {
    size_t i;
    if (!core || !term_id) return 0;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id)
            return core->terms[i].redraw_interval_ms;
    return 0;
}

int flat_uibash_redraw_invalidate(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || term->redraw_generation == UINT64_MAX) return -1;
    term->redraw_generation++;
    return 0;
}

int flat_uibash_redraw_is_dirty(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || !term_id) return -1;
    for (i = 0; i < core->term_count; ++i) {
        const FlatUibashTerm *term = &core->terms[i];
        if (term->id == term_id)
            return term->redraw_generation != term->redraw_completed_generation;
    }
    return -1;
}

static int flat_uibash_redraw_is_due(const FlatUibashTerm *term, uint64_t now_ms) {
    uint64_t deadline;
    if (!term || term->redraw_generation == 0 ||
        term->redraw_generation == term->redraw_completed_generation ||
        term->redraw_in_progress) return 0;
    if (!term->redraw_has_drawn) return 1;
    if (UINT64_MAX - term->redraw_last_ms < term->redraw_interval_ms)
        deadline = UINT64_MAX;
    else
        deadline = term->redraw_last_ms + term->redraw_interval_ms;
    return now_ms >= deadline;
}

int flat_uibash_redraw_begin(FlatUibashCore *core, uint32_t term_id,
                             uint64_t now_ms, uint64_t *out_generation) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !out_generation) return -1;
    *out_generation = 0;
    if (!flat_uibash_redraw_is_due(term, now_ms)) return 0;
    term->redraw_in_progress = 1;
    term->redraw_claimed_generation = term->redraw_generation;
    *out_generation = term->redraw_claimed_generation;
    return 1;
}

int flat_uibash_redraw_finish(FlatUibashCore *core, uint32_t term_id,
                              uint64_t generation, uint64_t now_ms) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !generation || !term->redraw_in_progress ||
        term->redraw_claimed_generation != generation) return -1;
    term->redraw_in_progress = 0;
    term->redraw_last_ms = now_ms;
    term->redraw_has_drawn = 1;
    term->redraw_completed_generation = generation;
    return term->redraw_generation == generation ? 0 : 1;
}

int flat_uibash_redraw_cancel(FlatUibashCore *core, uint32_t term_id,
                              uint64_t generation) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !generation || !term->redraw_in_progress ||
        term->redraw_claimed_generation != generation) return -1;
    term->redraw_in_progress = 0;
    return 0;
}
