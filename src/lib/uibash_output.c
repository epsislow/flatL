#include "flat_uibash_output.h"
#include "flat_uibash_terminal.h"
#include "uibash_core_internal.h"

#include <stdlib.h>
#include <string.h>

#define FLAT_UIBASH_OUTPUT_LIMIT (1024u * 1024u)
#define FLAT_UIBASH_OUTPUT_FLUSH_BUDGET (16u * 1024u)

int flat_uibash_output_append(FlatUibashCore *core, uint32_t term_id,
                              const void *bytes, size_t length) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t needed, capacity;
    unsigned char *grown;
    if (!term || (!bytes && length)) return -1;
    if (!length) return 0;
    if (length > FLAT_UIBASH_OUTPUT_LIMIT - term->output_length) return -2;
    needed = term->output_length + length;
    if (needed > term->output_capacity) {
        capacity = term->output_capacity ? term->output_capacity : 256u;
        while (capacity < needed) {
            if (capacity > FLAT_UIBASH_OUTPUT_LIMIT / 2u) {
                capacity = FLAT_UIBASH_OUTPUT_LIMIT;
                break;
            }
            capacity *= 2u;
        }
        grown = (unsigned char *)realloc(term->output_buffer, capacity);
        if (!grown) return -1;
        term->output_buffer = grown;
        term->output_capacity = capacity;
    }
    memcpy(term->output_buffer + term->output_length, bytes, length);
    term->output_length = needed;
    return 0;
}

size_t flat_uibash_output_pending(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || !term_id) return 0;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return core->terms[i].output_length;
    return 0;
}

int flat_uibash_output_clear(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term) return -1;
    term->output_length = 0;
    return 0;
}

int flat_uibash_output_flush(FlatUibashCore *core, uint32_t term_id,
                             size_t *out_written) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    size_t total = 0, written = 0;
    int rc;
    if (!term || !out_written) return -1;
    *out_written = 0;
    while (term->output_length && total < FLAT_UIBASH_OUTPUT_FLUSH_BUDGET) {
        size_t remaining_budget = FLAT_UIBASH_OUTPUT_FLUSH_BUDGET - total;
        size_t chunk_length = term->output_length < remaining_budget
                                  ? term->output_length : remaining_budget;
        rc = flat_uibash_terminal_write(core, term_id, term->output_buffer,
                                        chunk_length, &written);
        if (rc != 0) return -1;
        if (!written) break;
        if (written > term->output_length) return -1;
        term->output_length -= written;
        if (term->output_length)
            memmove(term->output_buffer, term->output_buffer + written,
                    term->output_length);
        total += written;
    }
    *out_written = total;
    return 0;
}
