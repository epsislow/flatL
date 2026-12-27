#ifndef FLAT_UIBASH_INPUT_H
#define FLAT_UIBASH_INPUT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatUibashCore FlatUibashCore;

enum {
    FLAT_UIBASH_KEY_ENTER = 0x110000u,
    FLAT_UIBASH_KEY_TAB,
    FLAT_UIBASH_KEY_BACKSPACE,
    FLAT_UIBASH_KEY_ESCAPE,
    FLAT_UIBASH_KEY_UP,
    FLAT_UIBASH_KEY_DOWN,
    FLAT_UIBASH_KEY_RIGHT,
    FLAT_UIBASH_KEY_LEFT,
    FLAT_UIBASH_KEY_HOME,
    FLAT_UIBASH_KEY_END,
    FLAT_UIBASH_KEY_DELETE,
    FLAT_UIBASH_KEY_F1,
    FLAT_UIBASH_KEY_F2,
    FLAT_UIBASH_KEY_F3,
    FLAT_UIBASH_KEY_F4,
    FLAT_UIBASH_KEY_F5,
    FLAT_UIBASH_KEY_F6,
    FLAT_UIBASH_KEY_F7,
    FLAT_UIBASH_KEY_F8,
    FLAT_UIBASH_KEY_F9,
    FLAT_UIBASH_KEY_F10,
    FLAT_UIBASH_KEY_F11,
    FLAT_UIBASH_KEY_F12,
    FLAT_UIBASH_KEY_CTRL,
    FLAT_UIBASH_KEY_ALT
};

enum {
    FLAT_UIBASH_MOD_SHIFT = 1u,
    FLAT_UIBASH_MOD_ALT = 2u,
    FLAT_UIBASH_MOD_CTRL = 4u
};

typedef struct FlatUibashKey {
    uint32_t code;       /* ASCII/control byte or FLAT_UIBASH_KEY_* */
    uint32_t modifiers;  /* Reserved for normalized modified-key sequences. */
} FlatUibashKey;

#define FLAT_UIBASH_INPUT_FIFO_CAPACITY 256u
#define FLAT_UIBASH_ESCAPE_TIMEOUT_MS 50u

/* Feed raw terminal bytes into the per-session decoder/FIFO.
 * now_ms must be monotonic milliseconds. Returns 0 on success, -2 if one or
 * more newest keys were dropped because the fixed FIFO was full, -1 invalid.
 */
int flat_uibash_input_feed(FlatUibashCore *core, uint32_t term_id,
                           const unsigned char *bytes, size_t length,
                           uint64_t now_ms);
/* Resolve a pending standalone ESC after FLAT_UIBASH_ESCAPE_TIMEOUT_MS. */
int flat_uibash_input_tick(FlatUibashCore *core, uint32_t term_id,
                           uint64_t now_ms);
/* Pop one decoded key: 1 key available, 0 empty, -1 invalid session/args. */
int flat_uibash_input_next(FlatUibashCore *core, uint32_t term_id,
                           FlatUibashKey *out_key);
/* Return and clear the number of keys dropped by FIFO overflow. */
size_t flat_uibash_input_take_dropped(FlatUibashCore *core, uint32_t term_id);
/* UDE edge-notification state. Call under the owning runtime scheduler mutex.
 * begin: 1 when a notification must be published, 0 when empty/already pending.
 * finish: 1 when the FIFO still has keys to drain, 0 when it is empty and
 *         the pending edge is cleared (idempotent for duplicate callbacks),
 *         -1 for an invalid session.
 * abort: clear a pending edge after event publication fails.
 */
int flat_uibash_input_notification_begin(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_input_notification_finish(FlatUibashCore *core, uint32_t term_id);
int flat_uibash_input_notification_abort(FlatUibashCore *core, uint32_t term_id);

#ifdef __cplusplus
}
#endif

#endif /* FLAT_UIBASH_INPUT_H */
