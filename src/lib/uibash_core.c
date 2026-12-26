#include "uibash_core_internal.h"

#include <stdlib.h>
#include <string.h>

FlatUibashCore *flat_uibash_core_create(void) {
    FlatUibashCore *core = (FlatUibashCore *)calloc(1, sizeof(*core));
    if (!core) return NULL;
    core->next_term_id = 1;
    return core;
}

void flat_uibash_core_destroy(FlatUibashCore *core) {
    if (!core) return;
    free(core->terms);
    free(core);
}

int flat_uibash_term_create(FlatUibashCore *core, uint32_t *out_term_id) {
    FlatUibashTerm *grown;
    size_t capacity;
    if (!core || !out_term_id || core->next_term_id == 0) return -1;
    if (core->term_count == core->term_capacity) {
        capacity = core->term_capacity ? core->term_capacity * 2 : 4;
        if (capacity < core->term_capacity || capacity > SIZE_MAX / sizeof(*grown)) return -1;
        grown = (FlatUibashTerm *)realloc(core->terms, capacity * sizeof(*grown));
        if (!grown) return -1;
        core->terms = grown;
        core->term_capacity = capacity;
    }
    *out_term_id = core->next_term_id;
    memset(&core->terms[core->term_count], 0, sizeof(core->terms[core->term_count]));
    core->terms[core->term_count].id = core->next_term_id;
    core->term_count++;
    core->next_term_id = core->next_term_id == UINT32_MAX ? 0 : core->next_term_id + 1;
    return 0;
}

int flat_uibash_term_destroy(FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return -1;
    for (i = 0; i < core->term_count; ++i) {
        if (core->terms[i].id == term_id) {
            if (i + 1 < core->term_count)
                memmove(&core->terms[i], &core->terms[i + 1],
                        (core->term_count - i - 1) * sizeof(*core->terms));
            core->term_count--;
            return 0;
        }
    }
    return -1;
}

FlatUibashTerm *flat_uibash_find_term_internal(FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return NULL;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return &core->terms[i];
    return NULL;
}

int flat_uibash_term_enter(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || term->entered) return -1;
    term->entered = 1;
    return 0;
}

int flat_uibash_term_exit(FlatUibashCore *core, uint32_t term_id) {
    FlatUibashTerm *term = flat_uibash_find_term_internal(core, term_id);
    if (!term || !term->entered) return -1;
    term->entered = 0;
    return 0;
}

int flat_uibash_term_exists(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return 0;
    for (i = 0; i < core->term_count; ++i)
        if (core->terms[i].id == term_id) return 1;
    return 0;
}

size_t flat_uibash_term_count(const FlatUibashCore *core) {
    return core ? core->term_count : 0;
}
