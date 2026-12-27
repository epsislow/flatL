#ifndef FLAT_UIBASH_REDRAW_H
#define FLAT_UIBASH_REDRAW_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

/*
 * Per-session redraw scheduler primitives. Calls must be serialized by the
 * owning runtime scheduler lock. The interval is supplied by the session's
 * user configuration. Zero selects the default 1000 ms interval; it does not
 * disable redraw. Positive values are used exactly as supplied.
 */
int flat_uibash_redraw_set_interval(FlatUibashCore *core, uint32_t term_id,
                                    uint64_t interval_ms);
uint64_t flat_uibash_redraw_get_interval(const FlatUibashCore *core,
                                         uint32_t term_id);

/* Mark the session dirty. Multiple invalidations coalesce into one generation. */
int flat_uibash_redraw_invalidate(FlatUibashCore *core, uint32_t term_id);
/* Returns 1 when a dirty generation is pending, 0 when clean, -1 if invalid. */
int flat_uibash_redraw_is_dirty(const FlatUibashCore *core, uint32_t term_id);

/*
 * Claim a due redraw. Returns 1 and writes a generation token when due, 0 when
 * clean/not yet due/already being drawn, and -1 for invalid arguments/session.
 * The first invalidated frame is immediately due.
 */
int flat_uibash_redraw_begin(FlatUibashCore *core, uint32_t term_id,
                             uint64_t now_ms, uint64_t *out_generation);

/*
 * Complete a claimed redraw. A concurrent invalidation remains dirty for the
 * next interval. Returns 1 when another redraw is still pending, 0 when clean,
 * and -1 for an invalid/stale claim.
 */
int flat_uibash_redraw_finish(FlatUibashCore *core, uint32_t term_id,
                              uint64_t generation, uint64_t now_ms);

/* Abandon a claim after draw failure; dirty state is preserved. */
int flat_uibash_redraw_cancel(FlatUibashCore *core, uint32_t term_id,
                              uint64_t generation);

#ifdef __cplusplus
}
#endif
#endif /* FLAT_UIBASH_REDRAW_H */
