#ifndef FLAT_UIBASH_TERMINAL_H
#define FLAT_UIBASH_TERMINAL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

enum {
    FLAT_UIBASH_INPUT_DATA = 1u,
    FLAT_UIBASH_INPUT_RESIZE = 2u,
    FLAT_UIBASH_INPUT_EOF = 4u,
    FLAT_UIBASH_INPUT_ERROR = 8u
};

/* Acquire/release the process terminal for one entered UIBASH session.
 * acquire: 0 success, -1 unsupported, unavailable, or already owned.
 * release: 1 released, 0 no matching lease, -1 restore failed (lease retained).
 */
int flat_uibash_terminal_acquire(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_terminal_release(FlatUibashCore *core, uint32_t term_id);
/* Restore a lease owned by this Core during runtime teardown. */
int flat_uibash_terminal_release_core(FlatUibashCore *core);
/* Return the currently leased session ID, or 0 when no terminal is active. */
int flat_uibash_terminal_active(FlatUibashCore *core, uint32_t *out_term_id);

/* Wait for terminal input without decoding keys. timeout_ms must be >= 0.
 * Returns 0 on a completed poll, -1 for invalid arguments or backend errors.
 * capacity must be greater than zero. out_events is a bitmask of FLAT_UIBASH_INPUT_* values. DATA bytes are raw
 * terminal bytes; RESIZE supplies the current rows/columns. EOF is reported
 * when the input stream closes. A successful timeout has out_events == 0.
 */
/* Write at most one ready chunk to the active terminal lease. Does not wait. */
int flat_uibash_terminal_write(FlatUibashCore *core, uint32_t term_id,
                               const void *bytes, size_t length, size_t *out_written);
/* Return the dimensions cached by the active terminal lease. */
int flat_uibash_terminal_get_size(FlatUibashCore *core, uint32_t term_id,
                                  unsigned *out_rows, unsigned *out_columns);

int flat_uibash_terminal_poll(FlatUibashCore *core, uint32_t term_id,
                              int timeout_ms, unsigned char *buffer,
                              size_t capacity, size_t *out_count,
                              unsigned *out_events, unsigned *out_rows,
                              unsigned *out_columns);

#ifdef __cplusplus
}
#endif

#endif /* FLAT_UIBASH_TERMINAL_H */
