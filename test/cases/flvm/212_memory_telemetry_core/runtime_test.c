#include "flat_value.h"
#include "flat_mem_stats.h"
#include "flat_runtime.h"
#include "fb_format.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"memory telemetry failed at %d\n",(n)); rc=(n); goto done; } } while (0)

int main(int argc, char **argv) {
    FlatMemAllocatorStats stats;
    FlatStringPool *strings = NULL;
    FlatCollectionPool *collections = NULL;
    uint32_t string_id = 0, empty_id = 0, list_id = 0, list_copy_id = 0, object_id = 0, object_copy_id = 0;
    FlatValue number;
    size_t before, string_base, collection_base;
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
    CHECK(flat_pool_alloc_copy(strings, "hello", 5, &string_id) == 0, 3);
    CHECK(stats.string_bytes == string_base + 5 && stats.current_bytes == before + 5, 4);
    flat_pool_release(strings, string_id);
    CHECK(stats.string_bytes == string_base && stats.current_bytes == before, 5);
    CHECK(flat_pool_alloc_empty(strings, &empty_id) == 0, 6);
    CHECK(flat_pool_append(strings, empty_id, "abc", 3) == 0, 7);
    CHECK(stats.string_bytes == string_base + 3, 8);
    flat_pool_release(strings, empty_id);
    CHECK(stats.string_bytes == string_base, 9);
    CHECK(flat_pool_alloc_copy(strings, "x", FLAT_POOL_MAX_CHUNK + 1u, &string_id) != 0, 10);
    CHECK(stats.allocation_failures == 1, 11);
    CHECK(flat_list_empty(collections, strings, &list_id) == 0, 12);
    CHECK(flat_value_set_number(&number, 42.0) == 0, 13);
    CHECK(flat_list_push_copy(collections, strings, list_id, &number, &list_copy_id) == 0, 14);
    CHECK(flat_obj_empty(collections, strings, &object_id) == 0, 15);
    CHECK(flat_obj_set_copy(collections, strings, object_id, "answer", &number, &object_copy_id) == 0, 16);
    CHECK(stats.collection_bytes > collection_base, 17);
    CHECK(stats.peak_bytes >= stats.current_bytes && stats.allocation_count >= 6, 18);
    CHECK(stats.active_allocations > 0, 19);
    flat_coll_destroy(collections); collections = NULL;
    flat_pool_destroy(strings); strings = NULL;
    CHECK(stats.current_bytes == 0 && stats.string_bytes == 0 && stats.collection_bytes == 0, 20);
    CHECK(stats.active_allocations == 0 && stats.free_count > 0, 21);
    CHECK(stats.total_allocated_bytes == stats.total_freed_bytes, 22);
    CHECK(stats.peak_bytes > 0 && stats.peak_allocations > 0, 23);

    memset(&bc, 0, sizeof bc);
    memset(&opts, 0, sizeof opts);
    memset(&result, 0, sizeof result);
    CHECK(flat_fb_load_file(argv[1], &bc) == 0, 24);
    flat_mem_allocator_stats_reset(&stats);
    opts.memory_stats = &stats;
    CHECK(flat_runtime_run_scheduled(&bc, &opts, &result) == 0, 25);
    CHECK(result.termination == FLAT_TERM_OK && result.state == FLAT_VM_COMPLETED, 26);
    CHECK(stats.peak_bytes > 0 && stats.total_allocated_bytes > 0, 27);
    CHECK(stats.current_bytes == 0 && stats.active_allocations == 0, 28);
    CHECK(stats.total_allocated_bytes == stats.total_freed_bytes, 29);
    flat_mem_allocator_stats_set_enabled(&stats, 0);
    {
        uint64_t before_allocations = stats.allocation_count;
        strings = flat_pool_create();
        CHECK(strings != NULL, 30);
        flat_pool_set_allocator_stats(strings, &stats);
        CHECK(flat_pool_alloc_copy(strings, "off", 3, &string_id) == 0, 31);
        CHECK(stats.allocation_count == before_allocations, 32);
        flat_pool_destroy(strings);
        strings = NULL;
    }
    flat_mem_allocator_stats_set_enabled(&stats, 1);
    strings = flat_pool_create();
    CHECK(strings != NULL, 33);
    flat_pool_set_allocator_stats(strings, &stats);
    {
        uint64_t before_allocations = stats.allocation_count;
        CHECK(flat_pool_alloc_copy(strings, "on", 2, &string_id) == 0, 34);
        CHECK(stats.allocation_count > before_allocations, 35);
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
