#include "flat_uibash_input.h"
#include "uibash_core_internal.h"

#include <string.h>

static int input_push(FlatUibashTerm *term, uint32_t code, uint32_t modifiers) {
    size_t tail;
    if (term->input_count == FLAT_UIBASH_INPUT_FIFO_CAPACITY) {
        term->input_dropped++;
        return -2;
    }
    tail = (term->input_head + term->input_count) % FLAT_UIBASH_INPUT_FIFO_CAPACITY;
    term->input_fifo[tail].code = code;
    term->input_fifo[tail].modifiers = modifiers;
    term->input_count++;
    return 0;
}

static int input_emit_byte(FlatUibashTerm *term, unsigned char byte) {
    if (byte == '\r' || byte == '\n') return input_push(term, FLAT_UIBASH_KEY_ENTER, 0);
    if (byte == '\t') return input_push(term, FLAT_UIBASH_KEY_TAB, 0);
    if (byte == 0x7f || byte == 0x08) return input_push(term, FLAT_UIBASH_KEY_BACKSPACE, 0);
    /* POSIX terminals encode Ctrl+A..Ctrl+Z as bytes 1..26. Preserve the
     * modifier as a separate public key token, followed by the letter. */
    if (byte >= 1 && byte <= 26) {
        int rc = input_push(term, FLAT_UIBASH_KEY_CTRL, 0);
        int rc2 = input_push(term, (uint32_t)('a' + byte - 1), 0);
        return rc == -2 || rc2 == -2 ? -2 : 0;
    }
    return input_push(term, (uint32_t)byte, 0);
}

static int input_emit_escape(FlatUibashTerm *term) {
    return input_push(term, FLAT_UIBASH_KEY_ESCAPE, 0);
}

static int input_emit_literal_escape_sequence(FlatUibashTerm *term,
                                              const unsigned char *bytes,
                                              size_t length) {
    size_t i;
    int result = input_emit_escape(term);
    for (i = 0; i < length; ++i) {
        int rc = input_emit_byte(term, bytes[i]);
        if (rc == -2) result = -2;
    }
    return result;
}

static int input_decode_csi(const unsigned char *sequence, size_t length,
                            uint32_t *out_code) {
    if (length == 1) {
        switch (sequence[0]) {
            case 'A': *out_code = FLAT_UIBASH_KEY_UP; return 1;
            case 'B': *out_code = FLAT_UIBASH_KEY_DOWN; return 1;
            case 'C': *out_code = FLAT_UIBASH_KEY_RIGHT; return 1;
            case 'D': *out_code = FLAT_UIBASH_KEY_LEFT; return 1;
            case 'H': *out_code = FLAT_UIBASH_KEY_HOME; return 1;
            case 'F': *out_code = FLAT_UIBASH_KEY_END; return 1;
            default: return 0;
        }
    }
    if (length == 2 && sequence[1] == '~') {
        if (sequence[0] == '1' || sequence[0] == '7') { *out_code = FLAT_UIBASH_KEY_HOME; return 1; }
        if (sequence[0] == '4' || sequence[0] == '8') { *out_code = FLAT_UIBASH_KEY_END; return 1; }
        if (sequence[0] == '3') { *out_code = FLAT_UIBASH_KEY_DELETE; return 1; }
    }
    if (length == 3 && sequence[2] == '~') {
        switch ((sequence[0] - '0') * 10 + (sequence[1] - '0')) {
            case 15: *out_code = FLAT_UIBASH_KEY_F5; return 1;
            case 17: *out_code = FLAT_UIBASH_KEY_F6; return 1;
            case 18: *out_code = FLAT_UIBASH_KEY_F7; return 1;
            case 19: *out_code = FLAT_UIBASH_KEY_F8; return 1;
            case 20: *out_code = FLAT_UIBASH_KEY_F9; return 1;
            case 21: *out_code = FLAT_UIBASH_KEY_F10; return 1;
            case 23: *out_code = FLAT_UIBASH_KEY_F11; return 1;
            case 24: *out_code = FLAT_UIBASH_KEY_F12; return 1;
            default: break;
        }
    }
    return 0;
}

int flat_uibash_input_feed(FlatUibashCore *core, uint32_t term_id,
                           const unsigned char *bytes, size_t length,
                           uint64_t now_ms) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t i;
    int result = 0;
    if (!term || (!bytes && length)) return -1;
    for (i = 0; i < length; ++i) {
        unsigned char byte = bytes[i];
        if (term->escape_state == 0) {
            if (byte == 0x1b) {
                term->escape_state = 1;
                term->escape_started_ms = now_ms;
                term->escape_length = 0;
            } else {
                int rc = input_emit_byte(term, byte);
                if (rc == -2) result = -2;
            }
            continue;
        }
        if (term->escape_state == 1) {
            if (byte == '[') {
                term->escape_state = 2;
                term->escape_buffer[0] = byte;
                term->escape_length = 1;
            } else if (byte == 'O') {
                term->escape_state = 3;
                term->escape_buffer[0] = byte;
                term->escape_length = 1;
            } else {
                term->escape_state = 0;
                if (byte == 0x1b) {
                    term->escape_state = 1;
                    term->escape_started_ms = now_ms;
                } else {
                    if (input_push(term, FLAT_UIBASH_KEY_ALT, 0) == -2) result = -2;
                    if (input_emit_byte(term, byte) == -2) result = -2;
                }
            }
            continue;
        }
        if (term->escape_length < sizeof(term->escape_buffer))
            term->escape_buffer[term->escape_length++] = byte;
        else {
            if (input_emit_literal_escape_sequence(term, term->escape_buffer,
                                                   term->escape_length) == -2) result = -2;
            term->escape_state = 0;
            term->escape_length = 0;
            if (byte == 0x1b) {
                term->escape_state = 1;
                term->escape_started_ms = now_ms;
            } else if (input_emit_byte(term, byte) == -2) result = -2;
            continue;
        }
        if (term->escape_state == 3) {
            uint32_t code = 0;
            int recognized = 0;
            if (byte == 'H') { code = FLAT_UIBASH_KEY_HOME; recognized = 1; }
            else if (byte == 'F') { code = FLAT_UIBASH_KEY_END; recognized = 1; }
            else if (byte == 'P') { code = FLAT_UIBASH_KEY_F1; recognized = 1; }
            else if (byte == 'Q') { code = FLAT_UIBASH_KEY_F2; recognized = 1; }
            else if (byte == 'R') { code = FLAT_UIBASH_KEY_F3; recognized = 1; }
            else if (byte == 'S') { code = FLAT_UIBASH_KEY_F4; recognized = 1; }
            if (recognized) {
                if (input_push(term, code, 0) == -2) result = -2;
            } else if (input_emit_literal_escape_sequence(term, term->escape_buffer,
                                                          term->escape_length) == -2) result = -2;
            term->escape_state = 0;
            term->escape_length = 0;
        } else if (term->escape_state == 2 && byte >= 0x40 && byte <= 0x7e) {
            uint32_t code = 0;
            if (input_decode_csi(term->escape_buffer + 1, term->escape_length - 1, &code)) {
                if (input_push(term, code, 0) == -2) result = -2;
            } else if (input_emit_literal_escape_sequence(term, term->escape_buffer,
                                                          term->escape_length) == -2) result = -2;
            term->escape_state = 0;
            term->escape_length = 0;
        }
    }
    return result;
}

int flat_uibash_input_tick(FlatUibashCore *core, uint32_t term_id,
                           uint64_t now_ms) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    if (term->escape_state != 0 && now_ms >= term->escape_started_ms &&
        now_ms - term->escape_started_ms >= FLAT_UIBASH_ESCAPE_TIMEOUT_MS) {
        int rc;
        if (term->escape_state == 1) {
            term->escape_state = 0;
            term->escape_length = 0;
            return input_emit_escape(term);
        }
        rc = input_emit_literal_escape_sequence(term, term->escape_buffer,
                                                term->escape_length);
        term->escape_state = 0;
        term->escape_length = 0;
        return rc;
    }
    /* No pending sequence has reached its ambiguity timeout yet. */
    return 0;
}

int flat_uibash_input_next(FlatUibashCore *core, uint32_t term_id,
                           FlatUibashKey *out_key) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !out_key) return -1;
    if (term->input_count == 0) return 0;
    *out_key = term->input_fifo[term->input_head];
    term->input_head = (term->input_head + 1) % FLAT_UIBASH_INPUT_FIFO_CAPACITY;
    term->input_count--;
    return 1;
}

size_t flat_uibash_input_take_dropped(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t dropped;
    if (!term) return 0;
    dropped = term->input_dropped;
    term->input_dropped = 0;
    return dropped;
}


int flat_uibash_input_notification_begin(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    if (term->input_count == 0 || term->input_notification_pending) return 0;
    term->input_notification_pending = 1;
    return 1;
}

int flat_uibash_input_notification_finish(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    /* Be tolerant of a stale/duplicate readiness callback. The public
     * consumer contract is queue-oriented: true means there is still input
     * to drain; false means there is nothing left. A duplicate callback after
     * the edge was already cleared must not turn a harmless empty queue into
     * a native PANIC. */
    if (term->input_count != 0) return 1;
    term->input_notification_pending = 0;
    return 0;
}

int flat_uibash_input_notification_abort(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    term->input_notification_pending = 0;
    return 0;
}
