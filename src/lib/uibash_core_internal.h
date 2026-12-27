#ifndef FLAT_UIBASH_CORE_INTERNAL_H
#define FLAT_UIBASH_CORE_INTERNAL_H

#include "flat_uibash_core.h"
#include "flat_uibash_input.h"

typedef struct FlatUibashDrawOp {
    uint64_t id;
    int (*draw)(FlatUibashCore *core, uint32_t term_id, void *user_data);
    void *user_data;
} FlatUibashDrawOp;

typedef struct FlatUibashTerm {
    uint32_t id;
    int entered;
    int stopped;
    int closing;
    uint64_t *subscriptions;
    size_t subscription_count;
    size_t subscription_capacity;
    FlatUibashKey input_fifo[FLAT_UIBASH_INPUT_FIFO_CAPACITY];
    size_t input_head;
    size_t input_count;
    size_t input_dropped;
    int input_notification_pending;
    unsigned terminal_rows;
    unsigned terminal_columns;
    int terminal_eof;
    unsigned char *output_buffer;
    size_t output_length;
    size_t output_capacity;
    FlatUibashDrawOp *draw_ops;
    size_t draw_op_count;
    size_t draw_op_capacity;
    int render_in_progress;
    /* Redraw scheduling state. All access is serialized by the runtime lock. */
    uint64_t redraw_interval_ms;
    uint64_t redraw_last_ms;
    uint64_t redraw_generation;
    uint64_t redraw_completed_generation;
    uint64_t redraw_claimed_generation;
    int redraw_has_drawn;
    int redraw_in_progress;
    unsigned char escape_buffer[16];
    size_t escape_length;
    uint64_t escape_started_ms;
    int escape_state; /* 0 normal, 1 ESC pending, 2 CSI, 3 SS3 */
} FlatUibashTerm;

struct FlatUibashCore {
    FlatUibashTerm *terms;
    size_t term_count;
    size_t term_capacity;
    uint32_t next_term_id;
    uint64_t next_draw_op_id;
};

FlatUibashTerm *flat_uibash_find_term_internal(FlatUibashCore *core,
                                               uint32_t term_id);

#endif /* FLAT_UIBASH_CORE_INTERNAL_H */
