#include "flat_uibash_core.h"

#include <stdlib.h>
#include <string.h>

struct FlatUibashCore {
    uint32_t *term_ids;
    size_t term_count;
    size_t term_capacity;
    uint32_t next_term_id;
};

FlatUibashCore *flat_uibash_core_create(void) {
    FlatUibashCore *core = (FlatUibashCore *)calloc(1, sizeof(*core));
    if (!core) return NULL;
    core->next_term_id = 1;
    return core;
}

void flat_uibash_core_destroy(FlatUibashCore *core) {
    if (!core) return;
    free(core->term_ids);
    free(core);
}

int flat_uibash_term_create(FlatUibashCore *core, uint32_t *out_term_id) {
    uint32_t *grown;
    size_t capacity;
    if (!core || !out_term_id || core->next_term_id == 0) return -1;
    if (core->term_count == core->term_capacity) {
        capacity = core->term_capacity ? core->term_capacity * 2 : 4;
        if (capacity < core->term_capacity || capacity > SIZE_MAX / sizeof(*grown)) return -1;
        grown = (uint32_t *)realloc(core->term_ids, capacity * sizeof(*grown));
        if (!grown) return -1;
        core->term_ids = grown;
        core->term_capacity = capacity;
    }
    *out_term_id = core->next_term_id;
    core->term_ids[core->term_count++] = core->next_term_id;
    core->next_term_id = core->next_term_id == UINT32_MAX ? 0 : core->next_term_id + 1;
    return 0;
}

int flat_uibash_term_destroy(FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return -1;
    for (i = 0; i < core->term_count; ++i) {
        if (core->term_ids[i] == term_id) {
            if (i + 1 < core->term_count)
                memmove(&core->term_ids[i], &core->term_ids[i + 1],
                        (core->term_count - i - 1) * sizeof(*core->term_ids));
            core->term_count--;
            return 0;
        }
    }
    return -1;
}

int flat_uibash_term_exists(const FlatUibashCore *core, uint32_t term_id) {
    size_t i;
    if (!core || term_id == 0) return 0;
    for (i = 0; i < core->term_count; ++i)
        if (core->term_ids[i] == term_id) return 1;
    return 0;
}

size_t flat_uibash_term_count(const FlatUibashCore *core) {
    return core ? core->term_count : 0;
}
