#include "flat_uibash_core.h"
#include "flat_uibash_redraw.h"

#include <stdint.h>
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "redraw scheduler check failed at line %d: %s\n", __LINE__, #expr); \
    goto fail; \
} } while (0)

int main(void) {
    FlatUibashCore *core = flat_uibash_core_create();
    uint32_t term_id = 0;
    uint64_t generation = 0;

    CHECK(core != NULL);
    CHECK(flat_uibash_term_create(core, &term_id) == 0);
    CHECK(flat_uibash_redraw_get_interval(core, term_id) == 1000);
    CHECK(flat_uibash_redraw_set_interval(core, term_id, 0) == 0);
    CHECK(flat_uibash_redraw_get_interval(core, term_id) == 1000);
    CHECK(flat_uibash_redraw_set_interval(core, term_id, 25) == 0);
    CHECK(flat_uibash_redraw_get_interval(core, term_id) == 25);

    /* Several invalidations before a frame coalesce into one draw generation. */
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 100, &generation) == 1);
    CHECK(generation == 3);
    CHECK(flat_uibash_redraw_begin(core, term_id, 100, &generation) == 0);

    /* An invalidation during drawing survives completion and is rate-limited. */
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_finish(core, term_id, 3, 100) == 1);
    CHECK(flat_uibash_redraw_begin(core, term_id, 124, &generation) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 125, &generation) == 1);
    CHECK(generation == 4);
    CHECK(flat_uibash_redraw_finish(core, term_id, generation, 125) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 149, &generation) == 0);

    /* A later invalidation becomes due exactly at last_draw + user interval. */
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 149, &generation) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 150, &generation) == 1);
    CHECK(flat_uibash_redraw_cancel(core, term_id, generation) == 0);
    /* Failed rendering does not consume the dirty generation. */
    CHECK(flat_uibash_redraw_begin(core, term_id, 150, &generation) == 1);
    CHECK(flat_uibash_redraw_finish(core, term_id, generation, 150) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 175, &generation) == 0);

    /* A fresh enter resets timing/dirty state but preserves configured interval. */
    CHECK(flat_uibash_term_enter(core, term_id) == 0);
    CHECK(flat_uibash_redraw_get_interval(core, term_id) == 25);
    CHECK(flat_uibash_redraw_invalidate(core, term_id) == 0);
    CHECK(flat_uibash_redraw_begin(core, term_id, 1, &generation) == 1);
    CHECK(flat_uibash_redraw_finish(core, term_id, generation, 1) == 0);

    flat_uibash_core_destroy(core);
    return 0;

fail:
    flat_uibash_core_destroy(core);
    return 1;
}
