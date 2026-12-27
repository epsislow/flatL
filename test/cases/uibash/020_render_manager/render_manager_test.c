#include "flat_uibash_core.h"
#include "flat_uibash_output.h"
#include "flat_uibash_redraw.h"
#include "flat_uibash_render.h"

#include <stdint.h>
#include <string.h>

struct DrawState { char *log; size_t *length; char mark; int fail; int invalidate; };

static int draw_op(FlatUibashCore *core, uint32_t term_id, void *opaque) {
    struct DrawState *state = (struct DrawState *)opaque;
    state->log[(*state->length)++] = state->mark;
    if (state->invalidate && flat_uibash_redraw_invalidate(core, term_id) != 0)
        return -1;
    return state->fail ? -1 : 0;
}

int main(void) {
    FlatUibashCore *core = flat_uibash_core_create();
    uint32_t term_id = 0;
    uint64_t first = 0, second = 0, generation = 0;
    char log[8] = {0};
    size_t length = 0;
    struct DrawState a = {log, &length, 'A', 0, 0};
    struct DrawState b = {log, &length, 'B', 0, 1};
    struct DrawState c = {log, &length, 'C', 1, 0};
    int rc = 1;
    if (!core || flat_uibash_term_create(core, &term_id) != 0) goto done;
    if (flat_uibash_render_add(core, term_id, draw_op, &a, &first) != 0 ||
        flat_uibash_render_add(core, term_id, draw_op, &b, &second) != 0 ||
        !first || !second || first == second) goto done;
    if (flat_uibash_redraw_begin(core, term_id, 0, &generation) != 1 ||
        flat_uibash_render_execute(core, term_id) != 0 ||
        length != 2 || memcmp(log, "AB", 2) != 0) goto done;
    if (flat_uibash_redraw_finish(core, term_id, generation, 0) != 1) goto done;
    /* B invalidated during the frame; that dirty generation must survive. */
    if (flat_uibash_redraw_begin(core, term_id, 999, &generation) != 0 ||
        flat_uibash_redraw_begin(core, term_id, 1000, &generation) != 1) goto done;
    if (flat_uibash_render_remove(core, term_id, first) != 0 ||
        flat_uibash_render_remove(core, term_id, first) == 0) goto done;
    if (flat_uibash_render_remove(core, term_id, second) != 0) goto done;
    if (flat_uibash_render_add(core, term_id, draw_op, &c, &first) != 0) goto done;
    if (flat_uibash_render_execute(core, term_id) == 0) goto done;
    if (flat_uibash_redraw_cancel(core, term_id, generation) != 0) goto done;
    rc = 0;
done:
    flat_uibash_core_destroy(core);
    return rc;
}
