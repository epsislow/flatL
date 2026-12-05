#include "flat_value.h"
#include "flat_mem_stats.h"
#include "flat_runtime.h"
#include "fb_format.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"memory telemetry failed at %d\n",(n)); rc=(n); goto done; } } while (0)

static long alloc_fail_countdown = -1;
void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);

static int test_should_fail_alloc(void) {
    if (alloc_fail_countdown < 0) return 0;
    if (alloc_fail_countdown == 0) {
        alloc_fail_countdown = -1;
        return 1;
    }
    alloc_fail_countdown--;
    return 0;
}

void *__wrap_malloc(size_t size) {
    return test_should_fail_alloc() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size) {
    return test_should_fail_alloc() ? NULL : __real_calloc(count, size);
}

static int test_string_pool_reserve_failures(void) {
    int fail_at;
    for (fail_at = 1; fail_at <= 2; fail_at++) {
        FlatMemAllocatorStats stats;
        FlatStringPool *pool;
        uint32_t id = 0;
        uint64_t base;
        flat_mem_allocator_stats_reset(&stats);
        pool = flat_pool_create();
        if (!pool) return -1;
        flat_pool_set_allocator_stats(pool, &stats);
        base = stats.current_bytes;
        alloc_fail_countdown = fail_at;
        if (flat_pool_alloc_copy(pool, "fail", 4, &id) == 0) {
            alloc_fail_countdown = -1;
            flat_pool_destroy(pool);
            return -1;
        }
        alloc_fail_countdown = -1;
        if (flat_pool_live_slot_count(pool) != 0 || stats.current_bytes != base ||
            stats.allocation_failures == 0 ||
            flat_pool_alloc_copy(pool, "recover", 7, &id) != 0) {
            flat_pool_destroy(pool);
            return -1;
        }
        flat_pool_release(pool, id);
        flat_pool_destroy(pool);
        if (stats.current_bytes != 0 || stats.active_allocations != 0 ||
            stats.total_allocated_bytes != stats.total_freed_bytes) return -1;
    }
    return 0;
}

static int test_collection_reserve_failures(int object_pool) {
    int fail_at;
    int fail_limit = object_pool ? 4 : 12;
    for (fail_at = 0; fail_at <= fail_limit; fail_at++) {
        FlatMemAllocatorStats stats;
        FlatStringPool *strings;
        FlatCollectionPool *collections;
        uint32_t id = 0;
        uint64_t base;
        int rc;
        flat_mem_allocator_stats_reset(&stats);
        strings = flat_pool_create();
        collections = flat_coll_create();
        if (!strings || !collections) {
            flat_pool_destroy(strings);
            flat_coll_destroy(collections);
            return -1;
        }
        flat_pool_set_allocator_stats(strings, &stats);
        flat_coll_set_allocator_stats(collections, &stats);
        base = stats.current_bytes;
        alloc_fail_countdown = fail_at;
        rc = object_pool ? flat_obj_empty(collections, strings, &id)
                         : flat_list_empty(collections, strings, &id);
        alloc_fail_countdown = -1;
        if (rc == 0 ||
            (fail_at < fail_limit && stats.current_bytes != base) ||
            (fail_at == fail_limit && stats.current_bytes <= base) ||
            (object_pool ? flat_coll_live_object_count(collections)
                         : flat_coll_live_list_count(collections)) != 0) {
            flat_coll_destroy(collections);
            flat_pool_destroy(strings);
            return -1;
        }
        rc = object_pool ? flat_obj_empty(collections, strings, &id)
                         : flat_list_empty(collections, strings, &id);
        if (rc != 0) {
            flat_coll_destroy(collections);
            flat_pool_destroy(strings);
            return -1;
        }
        flat_coll_destroy(collections);
        flat_pool_destroy(strings);
        if (stats.current_bytes != 0 || stats.active_allocations != 0 ||
            stats.total_allocated_bytes != stats.total_freed_bytes) return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    FlatMemAllocatorStats stats;
    FlatStringPool *strings = NULL;
    FlatCollectionPool *collections = NULL;
    uint32_t string_id = 0, empty_id = 0, list_id = 0, list_copy_id = 0, object_id = 0, object_copy_id = 0;
    FlatValue number;
    size_t before, string_base, collection_base, string_metadata;
    uint64_t active_base;
    FlatBytecode bc;
    FlatVmOptions opts;
    FlatVmResult result;
    int rc = 0;
    if (argc != 2) return 16;
    flat_mem_allocator_stats_reset(&stats);
    strings = flat_pool_create();
    collections = flat_coll_create();
    CHECK(strings && collections, 1);
    flat_pool_set_allocator_stats(strings, &stats);
    flat_coll_set_allocator_stats(collections, &stats);
    CHECK(stats.current_bytes > 0 && stats.string_bytes > 0 && stats.collection_bytes > 0, 2);
    before = (size_t)stats.current_bytes;
    string_base = (size_t)stats.string_bytes;
    collection_base = (size_t)stats.collection_bytes;
    active_base = stats.active_allocations;
    CHECK(flat_pool_alloc_copy(strings, "hello", 5, &string_id) == 0, 3);
    CHECK(stats.string_bytes > string_base + 5 && stats.current_bytes > before + 5, 4);
    string_metadata = (size_t)stats.string_bytes - string_base - 5;
    CHECK(string_metadata > 0 && stats.active_allocations == active_base + 3, 5);
    flat_pool_release(strings, string_id);
    /* Slot metadata is retained for reuse; only the payload is released. */
    CHECK(stats.string_bytes == string_base + string_metadata &&
          stats.current_bytes == before + string_metadata &&
          stats.active_allocations == active_base + 2, 6);
    CHECK(flat_pool_alloc_empty(strings, &empty_id) == 0, 7);
    CHECK(flat_pool_append(strings, empty_id, "abc", 3) == 0, 8);
    CHECK(stats.string_bytes == string_base + string_metadata + 3 &&
          stats.active_allocations == active_base + 3, 9);
    flat_pool_release(strings, empty_id);
    CHECK(stats.string_bytes == string_base + string_metadata &&
          stats.active_allocations == active_base + 2, 10);
    CHECK(flat_pool_alloc_copy(strings, "x", FLAT_POOL_MAX_CHUNK + 1u, &string_id) != 0, 11);
    CHECK(stats.allocation_failures == 1, 12);
    CHECK(flat_list_empty(collections, strings, &list_id) == 0, 13);
    CHECK(flat_value_set_number(&number, 42.0) == 0, 14);
    CHECK(flat_list_push_copy(collections, strings, list_id, &number, &list_copy_id) == 0, 15);
    CHECK(flat_obj_empty(collections, strings, &object_id) == 0, 16);
    CHECK(flat_obj_set_copy(collections, strings, object_id, "answer", &number, &object_copy_id) == 0, 17);
    CHECK(stats.collection_bytes > collection_base, 18);
    CHECK(stats.peak_bytes >= stats.current_bytes && stats.allocation_count >= 6, 19);
    CHECK(stats.active_allocations > 0, 20);
    flat_coll_destroy(collections); collections = NULL;
    flat_pool_destroy(strings); strings = NULL;
    CHECK(stats.current_bytes == 0 && stats.string_bytes == 0 && stats.collection_bytes == 0, 21);
    CHECK(stats.active_allocations == 0 && stats.free_count > 0, 22);
    CHECK(stats.total_allocated_bytes == stats.total_freed_bytes, 23);
    CHECK(stats.peak_bytes > 0 && stats.peak_allocations > 0, 24);
    CHECK(test_string_pool_reserve_failures() == 0, 25);
    CHECK(test_collection_reserve_failures(0) == 0, 26);
    CHECK(test_collection_reserve_failures(1) == 0, 27);

    memset(&bc, 0, sizeof bc);
    memset(&opts, 0, sizeof opts);
    memset(&result, 0, sizeof result);
    CHECK(flat_fb_load_file(argv[1], &bc) == 0, 28);
    flat_mem_allocator_stats_reset(&stats);
    opts.memory_stats = &stats;
    CHECK(flat_runtime_run_scheduled(&bc, &opts, &result) == 0, 29);
    CHECK(result.termination == FLAT_TERM_OK && result.state == FLAT_VM_COMPLETED, 30);
    CHECK(stats.peak_bytes > 0 && stats.total_allocated_bytes > 0, 31);
    CHECK(stats.current_bytes == 0 && stats.active_allocations == 0, 32);
    CHECK(stats.total_allocated_bytes == stats.total_freed_bytes, 33);
    flat_mem_allocator_stats_set_enabled(&stats, 0);
    {
        uint64_t before_allocations = stats.allocation_count;
        strings = flat_pool_create();
        CHECK(strings != NULL, 34);
        flat_pool_set_allocator_stats(strings, &stats);
        CHECK(flat_pool_alloc_copy(strings, "off", 3, &string_id) == 0, 35);
        CHECK(stats.allocation_count == before_allocations, 36);
        flat_pool_destroy(strings);
        strings = NULL;
    }
    flat_mem_allocator_stats_set_enabled(&stats, 1);
    strings = flat_pool_create();
    CHECK(strings != NULL, 37);
    flat_pool_set_allocator_stats(strings, &stats);
    {
        uint64_t before_allocations = stats.allocation_count;
        CHECK(flat_pool_alloc_copy(strings, "on", 2, &string_id) == 0, 38);
        CHECK(stats.allocation_count > before_allocations, 39);
    }
    flat_pool_destroy(strings);
    strings = NULL;
    flat_fb_free(&bc);
    puts("memory-telemetry-core-ok");
done:
    if (collections) flat_coll_destroy(collections);
    if (strings) flat_pool_destroy(strings);
    return rc;
}
