#ifndef FLAT_UIBASH_OUTPUT_H
#define FLAT_UIBASH_OUTPUT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

/* Per-session bounded output queue. Calls must be serialized by the runtime
 * scheduler lock. Append returns 0, -1 for invalid input/allocation failure,
 * and -2 when the 1 MiB pending-output limit would be exceeded. */
int flat_uibash_output_append(FlatUibashCore *core, uint32_t term_id,
                              const void *bytes, size_t length);
size_t flat_uibash_output_pending(const FlatUibashCore *core, uint32_t term_id);
int flat_uibash_output_clear(FlatUibashCore *core, uint32_t term_id);

/* Flush up to 16 KiB of queued bytes through the active terminal lease without
 * waiting for writability. A smaller/partial flush is retained for a later
 * call. out_written receives bytes accepted by the OS.
 * Returns 0 on success/no progress, -1 on invalid lease or I/O error. */
int flat_uibash_output_flush(FlatUibashCore *core, uint32_t term_id,
                             size_t *out_written);

#ifdef __cplusplus
}
#endif
#endif
