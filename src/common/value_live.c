#include "flat_mem_stats.h"

#include <string.h>

void flat_mem_stats_init(FlatMemLiveStats *st) {
    if (st) {
        memset(st, 0, sizeof *st);
    }
}

static void live_adjust(FlatMemLiveStats *st, const FlatValue *v, int delta) {
    int *c = NULL;
    if (!st || !v) {
        return;
    }
    switch (v->tag) {
    case VAL_BOOL:
        c = &st->bool_used;
        break;
    case VAL_NUMBER:
        c = &st->num_used;
        break;
    case VAL_STR_INLINE:
        c = &st->str_used;
        break;
    case VAL_NULL:
        c = &st->null_used;
        break;
    default:
        return;
    }
    *c += delta;
    if (*c < 0) {
        *c = 0;
    }
}

void flat_value_live_bind(FlatMemLiveStats *st, const FlatValue *v) {
    live_adjust(st, v, 1);
}

void flat_value_live_unbind(FlatMemLiveStats *st, const FlatValue *v) {
    live_adjust(st, v, -1);
}

void flat_value_live_replace(FlatMemLiveStats *st, const FlatValue *old_v,
                             const FlatValue *new_v) {
    live_adjust(st, old_v, -1);
    live_adjust(st, new_v, 1);
}


void flat_mem_allocator_stats_reset(FlatMemAllocatorStats *st) {
    if (st) {
        memset(st, 0, sizeof *st);
        st->enabled = 1;
    }
}

void flat_mem_allocator_stats_set_enabled(FlatMemAllocatorStats *st, int enabled) {
    if (!st) return;
    if (!enabled) {
        memset(st, 0, sizeof *st);
        st->enabled = 0;
        return;
    }
    st->enabled = 1;
}

static uint64_t *allocator_kind_bytes(FlatMemAllocatorStats *st, FlatMemAllocKind kind) {
    if (!st) return NULL;
    return kind == FLAT_MEM_ALLOC_STRING ? &st->string_bytes :
           kind == FLAT_MEM_ALLOC_COLLECTION ? &st->collection_bytes : NULL;
}

void flat_mem_allocator_alloc(FlatMemAllocatorStats *st, FlatMemAllocKind kind, size_t bytes) {
    uint64_t *part = allocator_kind_bytes(st, kind);
    if (!st || !st->enabled || !part) return;
    st->current_bytes += (uint64_t)bytes;
    *part += (uint64_t)bytes;
    st->total_allocated_bytes += (uint64_t)bytes;
    st->allocation_count++;
    st->active_allocations++;
    if (st->current_bytes > st->peak_bytes) st->peak_bytes = st->current_bytes;
    if (st->active_allocations > st->peak_allocations) st->peak_allocations = st->active_allocations;
}

void flat_mem_allocator_resize(FlatMemAllocatorStats *st, FlatMemAllocKind kind,
                               size_t old_bytes, size_t new_bytes) {
    uint64_t *part = allocator_kind_bytes(st, kind);
    if (!st || !st->enabled || !part || old_bytes == new_bytes) return;
    if (new_bytes > old_bytes) {
        uint64_t delta = (uint64_t)(new_bytes - old_bytes);
        st->current_bytes += delta; *part += delta; st->total_allocated_bytes += delta;
        if (st->current_bytes > st->peak_bytes) st->peak_bytes = st->current_bytes;
    } else {
        uint64_t delta = (uint64_t)(old_bytes - new_bytes);
        st->current_bytes = st->current_bytes >= delta ? st->current_bytes - delta : 0;
        *part = *part >= delta ? *part - delta : 0;
        st->total_freed_bytes += delta;
    }
}

void flat_mem_allocator_free(FlatMemAllocatorStats *st, FlatMemAllocKind kind, size_t bytes) {
    uint64_t *part = allocator_kind_bytes(st, kind);
    if (!st || !st->enabled || !part) return;
    st->current_bytes = st->current_bytes >= bytes ? st->current_bytes - bytes : 0;
    *part = *part >= bytes ? *part - bytes : 0;
    st->total_freed_bytes += (uint64_t)bytes;
    st->free_count++;
    if (st->active_allocations) st->active_allocations--;
}

void flat_mem_allocator_fail(FlatMemAllocatorStats *st) {
    if (st && st->enabled) st->allocation_failures++;
}
