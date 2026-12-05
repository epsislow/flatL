#ifndef FLAT_MEM_STATS_H
#define FLAT_MEM_STATS_H

#include "flat_value.h"
#include <stdint.h>
#include <stddef.h>

/* Incremental live counters per inline tag (variables + nested collection elements). */
struct FlatMemLiveStats {
    int bool_used;
    int num_used;
    int str_used; /* inline strings only; referenced strings are tracked by the pool */
    int null_used;
};

typedef enum FlatMemAllocKind {
    FLAT_MEM_ALLOC_STRING = 1,
    FLAT_MEM_ALLOC_COLLECTION = 2
} FlatMemAllocKind;

/* Shared counters for FlatL's tracked value-storage allocators. These exclude unrelated
 * libc/native-module/WASM allocations and must not be presented as total process/WASM heap. */
typedef struct FlatMemAllocatorStats {
    /* Optional allocator telemetry. Disabled stats are a no-op; NULL also means OFF. */
    int enabled;
    uint64_t current_bytes;
    uint64_t peak_bytes;
    uint64_t total_allocated_bytes;
    uint64_t total_freed_bytes;
    uint64_t active_allocations;
    uint64_t peak_allocations;
    uint64_t allocation_count;
    uint64_t free_count;
    uint64_t allocation_failures;
    uint64_t string_bytes;
    uint64_t collection_bytes;
} FlatMemAllocatorStats;

void flat_mem_stats_init(FlatMemLiveStats *st);
void flat_value_live_bind(FlatMemLiveStats *st, const FlatValue *v);
void flat_value_live_unbind(FlatMemLiveStats *st, const FlatValue *v);
void flat_value_live_replace(FlatMemLiveStats *st, const FlatValue *old_v, const FlatValue *new_v);

void flat_mem_allocator_stats_reset(FlatMemAllocatorStats *st);
void flat_mem_allocator_stats_set_enabled(FlatMemAllocatorStats *st, int enabled);
void flat_mem_allocator_alloc(FlatMemAllocatorStats *st, FlatMemAllocKind kind, size_t bytes);
void flat_mem_allocator_resize(FlatMemAllocatorStats *st, FlatMemAllocKind kind,
                               size_t old_bytes, size_t new_bytes);
void flat_mem_allocator_free(FlatMemAllocatorStats *st, FlatMemAllocKind kind, size_t bytes);
void flat_mem_allocator_fail(FlatMemAllocatorStats *st);

#endif
