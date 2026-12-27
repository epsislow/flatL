#include "flat_uibash_render.h"
#include "flat_uibash_redraw.h"
#include "uibash_core_internal.h"

#include <stdlib.h>
#include <string.h>

int flat_uibash_render_add(FlatUibashCore *core, uint32_t term_id,
                           FlatUibashDrawFn draw, void *user_data,
                           uint64_t *out_operation_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    FlatUibashDrawOp *grown;
    size_t capacity;
    uint64_t id;
    if (!term || !draw || !out_operation_id || term->render_in_progress ||
        !core->next_draw_op_id) return -1;
    if (term->draw_op_count == term->draw_op_capacity) {
        capacity = term->draw_op_capacity ? term->draw_op_capacity * 2u : 4u;
        if (capacity < term->draw_op_capacity ||
            capacity > SIZE_MAX / sizeof(*grown)) return -1;
        grown = (FlatUibashDrawOp *)realloc(term->draw_ops,
                                           capacity * sizeof(*grown));
        if (!grown) return -1;
        term->draw_ops = grown;
        term->draw_op_capacity = capacity;
    }
    if (flat_uibash_redraw_invalidate(core, term_id) != 0) return -1;
    id = core->next_draw_op_id;
    core->next_draw_op_id = id == UINT64_MAX ? 0 : id + 1;
    term->draw_ops[term->draw_op_count].id = id;
    term->draw_ops[term->draw_op_count].draw = draw;
    term->draw_ops[term->draw_op_count].user_data = user_data;
    term->draw_op_count++;
    *out_operation_id = id;
    return 0;
}

int flat_uibash_render_remove(FlatUibashCore *core, uint32_t term_id,
                              uint64_t operation_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t i;
    if (!term || !operation_id || term->render_in_progress) return -1;
    for (i = 0; i < term->draw_op_count; ++i) {
        if (term->draw_ops[i].id == operation_id) {
            if (flat_uibash_redraw_invalidate(core, term_id) != 0) return -1;
            if (i + 1u < term->draw_op_count)
                memmove(&term->draw_ops[i], &term->draw_ops[i + 1u],
                        (term->draw_op_count - i - 1u) * sizeof(*term->draw_ops));
            term->draw_op_count--;
            return 0;
        }
    }
    return -1;
}

int flat_uibash_render_execute(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t i;
    int rc = 0;
    if (!term || term->render_in_progress) return -1;
    term->render_in_progress = 1;
    /* The registry cannot be changed while callbacks execute. The runtime lock
     * serializes this whole loop with add/remove and session teardown. */
    for (i = 0; i < term->draw_op_count; ++i) {
        FlatUibashDrawFn draw = term->draw_ops[i].draw;
        void *user_data = term->draw_ops[i].user_data;
        if (draw(core, term_id, user_data) != 0) {
            rc = -1;
            break;
        }
    }
    term->render_in_progress = 0;
    return rc;
}
