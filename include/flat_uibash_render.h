#ifndef FLAT_UIBASH_RENDER_H
#define FLAT_UIBASH_RENDER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

typedef int (*FlatUibashDrawFn)(FlatUibashCore *core, uint32_t term_id,
                                void *user_data);

/*
 * Internal render-operation registry. Operations execute in registration order
 * inside the runtime's redraw frame, before the buffered terminal output is
 * flushed. Calls are serialized by the owning runtime scheduler lock.
 *
 * Draw callbacks run synchronously while that lock is held. They may append
 * output through the low-level UIBASH output API, but must not call runtime
 * APIs, acquire the scheduler lock, register/remove operations, or retain the
 * Core pointer beyond the callback. Return 0 on success; nonzero aborts the
 * frame and leaves it dirty for a later retry.
 */
int flat_uibash_render_add(FlatUibashCore *core, uint32_t term_id,
                           FlatUibashDrawFn draw, void *user_data,
                           uint64_t *out_operation_id);
int flat_uibash_render_remove(FlatUibashCore *core, uint32_t term_id,
                              uint64_t operation_id);
/* Returns 0 on success, -1 if a draw operation fails or arguments are invalid. */
int flat_uibash_render_execute(FlatUibashCore *core, uint32_t term_id);

#ifdef __cplusplus
}
#endif
#endif /* FLAT_UIBASH_RENDER_H */
