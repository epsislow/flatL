#ifndef FLAT_UIBASH_CORE_H
#define FLAT_UIBASH_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

/*
 * Minimal host-neutral UIBASH session registry.
 *
 * The object is owned by its caller and is not internally synchronized.
 * Calls must be serialized by the owning runtime/task context.
 */
FlatUibashCore *flat_uibash_core_create(void);
void flat_uibash_core_destroy(FlatUibashCore *core);

/* IDs are positive, monotonically increasing, and never reused by one core. */
int flat_uibash_term_create(FlatUibashCore *core, uint32_t *out_term_id);
/* Returns 0 when an existing session is destroyed; -1 for an invalid ID. */
int flat_uibash_term_destroy(FlatUibashCore *core, uint32_t term_id);
/* Enter/exit are host-neutral lifecycle transitions; each requires the opposite state. */
int flat_uibash_term_enter(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_term_exit(FlatUibashCore *core, uint32_t term_id);
/* stop requests the cooperative wait() loop to finish; enter resets the request. */
int flat_uibash_term_stop(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_term_is_stopped(const FlatUibashCore *core, uint32_t term_id);
int flat_uibash_term_exists(const FlatUibashCore *core, uint32_t term_id);
size_t flat_uibash_term_count(const FlatUibashCore *core);
/* Runtime-owned SERIAL event subscriptions associated with a terminal session.
 * These functions are not internally synchronized; use the runtime scheduler lock. */
int flat_uibash_term_subscription_add(FlatUibashCore *core, uint32_t term_id,
                                       uint64_t subscription_id);
int flat_uibash_term_subscription_remove(FlatUibashCore *core, uint64_t subscription_id);
int flat_uibash_term_subscription_begin_close(FlatUibashCore *core, uint32_t term_id,
                                                uint64_t **out_ids, size_t *out_count);
/* Terminal metadata is updated by the input pump under the runtime scheduler lock.
 * mark_eof returns 1 for the first EOF edge, 0 if already observed, -1 if invalid. */
int flat_uibash_term_set_size(FlatUibashCore *core, uint32_t term_id,
                              unsigned rows, unsigned columns);
int flat_uibash_term_get_size(const FlatUibashCore *core, uint32_t term_id,
                              unsigned *out_rows, unsigned *out_columns);
int flat_uibash_term_mark_eof(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_term_is_eof(const FlatUibashCore *core, uint32_t term_id);

#ifdef __cplusplus
}
#endif

#endif /* FLAT_UIBASH_CORE_H */
