#define _POSIX_C_SOURCE 200809L
#include "flat_dblm_binary_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef VIEW_BENCH_ITERATIONS
#define VIEW_BENCH_ITERATIONS 200000
#endif
#define VIEW_BENCH_ROUNDS 3

static volatile uint64_t bench_sink;

static uint64_t now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static int bench_open_only(const uint8_t *bytes, size_t length, uint64_t *elapsed) {
    uint64_t i, sum = 0, start = now_ns();
    for (i = 0; i < VIEW_BENCH_ITERATIONS; ++i) {
        FlatJsonBinaryDoc doc;
        if (flat_json_binary_open_fast(&doc, bytes, length) != 0) return -1;
        sum += (uint64_t)doc.length + doc.root_offset;
    }
    *elapsed = now_ns() - start;
    bench_sink += sum;
    return 0;
}

static int bench_root_only(const uint8_t *bytes, size_t length, uint64_t *elapsed) {
    FlatJsonBinaryDoc doc;
    uint64_t i, sum = 0, start;
    memset(&doc, 0, sizeof(doc));
    if (flat_json_binary_open_fast(&doc, bytes, length) != 0) return -1;
    start = now_ns();
    for (i = 0; i < VIEW_BENCH_ITERATIONS; ++i) {
        FlatJsonBinaryValue root;
        memset(&root, 0, sizeof(root));
        if (flat_json_binary_root(&doc, &root) != 0) {
            flat_json_binary_close(&doc);
            return -1;
        }
        sum += root.offset + root.length;
    }
    *elapsed = now_ns() - start;
    bench_sink += sum;
    flat_json_binary_close(&doc);
    return 0;
}

static int bench_open_root_close(const uint8_t *bytes, size_t length,
                                 uint64_t *elapsed) {
    uint64_t i, sum = 0, start = now_ns();
    for (i = 0; i < VIEW_BENCH_ITERATIONS; ++i) {
        FlatJsonBinaryDoc doc;
        FlatJsonBinaryValue root;
        memset(&doc, 0, sizeof(doc));
        memset(&root, 0, sizeof(root));
        if (flat_json_binary_open_fast(&doc, bytes, length) != 0 ||
            flat_json_binary_root(&doc, &root) != 0) {
            flat_json_binary_close(&doc);
            return -1;
        }
        sum += root.offset + root.length;
        flat_json_binary_close(&doc);
    }
    *elapsed = now_ns() - start;
    bench_sink += sum;
    return 0;
}

static int prepare_document(uint8_t **encoded, size_t *encoded_length,
                             FlatStringPool **strings_out,
                             FlatCollectionPool **collections_out) {
    static const char json[] =
        "{\"enabled\":true,\"id\":2000,\"name\":\"flatl-view-benchmark\","
        "\"payload\":{\"count\":42,\"items\":[1,2,3,4,5]},\"version\":1}";
    FlatStringPool *strings = flat_pool_create();
    FlatCollectionPool *collections = flat_coll_create();
    FlatValue value;
    if (!strings || !collections ||
        flat_json_parse(json, &value, strings, collections) != 0 ||
        flat_dblm_bjson_encode(&value, strings, collections,
                               encoded, encoded_length) != 0) {
        if (collections) flat_coll_destroy(collections);
        if (strings) flat_pool_destroy(strings);
        return -1;
    }
    flat_value_release(collections, strings, &value);
    *strings_out = strings;
    *collections_out = collections;
    return 0;
}

int main(void) {
    uint8_t *encoded = NULL;
    size_t encoded_length = 0;
    FlatStringPool *strings = NULL;
    FlatCollectionPool *collections = NULL;
    int round;
    if (prepare_document(&encoded, &encoded_length, &strings, &collections) != 0) {
        fprintf(stderr, "FLJ1 view benchmark setup failed\n");
        return 1;
    }
    for (round = 0; round < VIEW_BENCH_ROUNDS + 1; ++round) {
        uint64_t open_elapsed, root_elapsed, pair_elapsed;
        if (bench_open_only(encoded, encoded_length, &open_elapsed) != 0 ||
            bench_root_only(encoded, encoded_length, &root_elapsed) != 0 ||
            bench_open_root_close(encoded, encoded_length, &pair_elapsed) != 0) {
            fprintf(stderr, "FLJ1 view benchmark operation failed\n");
            free(encoded);
            flat_coll_destroy(collections);
            flat_pool_destroy(strings);
            return 1;
        }
        if (round == 0) continue;
        printf("DBLM-FLJ1-VIEW|round=%d|iterations=%d|open_fast_avg_ns=%.3f|root_avg_ns=%.3f|open_root_close_avg_ns=%.3f\n",
               round, VIEW_BENCH_ITERATIONS,
               (double)open_elapsed / VIEW_BENCH_ITERATIONS,
               (double)root_elapsed / VIEW_BENCH_ITERATIONS,
               (double)pair_elapsed / VIEW_BENCH_ITERATIONS);
    }
    printf("DBLM-FLJ1-VIEW-DONE|encoded_bytes=%zu|sink=%llu|status=PASS\n",
           encoded_length, (unsigned long long)bench_sink);
    free(encoded);
    flat_coll_destroy(collections);
    flat_pool_destroy(strings);
    return 0;
}
