#define _POSIX_C_SOURCE 200809L
#include "flat_dblm_binary_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef GET_PREFIX_BENCH_ITERATIONS
#define GET_PREFIX_BENCH_ITERATIONS 200000
#endif
#define GET_PREFIX_BENCH_ROUNDS 3

typedef struct GetPrefixBenchState {
    void *ctx;
    const char *error;
} GetPrefixBenchState;

typedef int (*GetPrefixBenchCallback)(const void *, size_t, void *);

static volatile uint64_t bench_sink;

static uint64_t now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

/* Mirrors the validation, overflow guard, local structure initialization,
 * and capacity calculation at the start of dblm_get_view_to_json(). */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static int bench_guard_init_only(const void *stored, size_t stored_len, void *user) {
    GetPrefixBenchState *state = (GetPrefixBenchState *)user;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    size_t capacity;
    if (!state || !state->ctx || (!stored && stored_len != 0)) return -1;
    if (stored_len > (SIZE_MAX - 64u) / 6u) return -1;
    memset(&doc, 0, sizeof(doc));
    memset(&root, 0, sizeof(root));
    capacity = stored_len * 6u + 64u;
    bench_sink += capacity;
    return 0;
}

/* Same prefix, followed by the exact FLJ1 view open/root/close sequence.
 * Serialization and result allocation are intentionally excluded. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static int bench_guard_with_view(const void *stored, size_t stored_len, void *user) {
    GetPrefixBenchState *state = (GetPrefixBenchState *)user;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    size_t capacity;
    if (!state || !state->ctx || (!stored && stored_len != 0)) return -1;
    if (stored_len > (SIZE_MAX - 64u) / 6u) return -1;
    memset(&doc, 0, sizeof(doc));
    memset(&root, 0, sizeof(root));
    capacity = stored_len * 6u + 64u;
    if (flat_json_binary_open_fast(&doc, stored, stored_len) != 0 ||
        flat_json_binary_root(&doc, &root) != 0) {
        flat_json_binary_close(&doc);
        return -1;
    }
    bench_sink += capacity + root.length + root.offset;
    flat_json_binary_close(&doc);
    return 0;
}

static int run_callback_bench(const uint8_t *bytes, size_t length,
                              GetPrefixBenchState *state,
                              GetPrefixBenchCallback callback,
                              uint64_t *elapsed) {
    uint64_t i, start = now_ns();
    volatile GetPrefixBenchCallback indirect = callback;
    for (i = 0; i < GET_PREFIX_BENCH_ITERATIONS; ++i) {
        if (indirect(bytes, length, state) != 0) return -1;
    }
    *elapsed = now_ns() - start;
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
    memset(&value, 0, sizeof(value));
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
    GetPrefixBenchState state;
    int round;
    memset(&state, 0, sizeof(state));
    state.ctx = &state;
    if (prepare_document(&encoded, &encoded_length, &strings, &collections) != 0) {
        fprintf(stderr, "DBLM GET callback-prefix benchmark setup failed\n");
        return 1;
    }
    for (round = 0; round < GET_PREFIX_BENCH_ROUNDS + 1; ++round) {
        uint64_t guard_elapsed, view_elapsed;
        if (run_callback_bench(encoded, encoded_length, &state,
                               bench_guard_init_only, &guard_elapsed) != 0 ||
            run_callback_bench(encoded, encoded_length, &state,
                               bench_guard_with_view, &view_elapsed) != 0) {
            fprintf(stderr, "DBLM GET callback-prefix benchmark operation failed\n");
            free(encoded);
            flat_coll_destroy(collections);
            flat_pool_destroy(strings);
            return 1;
        }
        if (round == 0) continue;
        printf("DBLM-GET-CALLBACK-PREFIX|round=%d|iterations=%d|guard_init_avg_ns=%.3f|guard_view_close_avg_ns=%.3f\n",
               round, GET_PREFIX_BENCH_ITERATIONS,
               (double)guard_elapsed / GET_PREFIX_BENCH_ITERATIONS,
               (double)view_elapsed / GET_PREFIX_BENCH_ITERATIONS);
    }
    printf("DBLM-GET-CALLBACK-PREFIX-DONE|encoded_bytes=%zu|sink=%llu|status=PASS\n",
           encoded_length, (unsigned long long)bench_sink);
    free(encoded);
    flat_coll_destroy(collections);
    flat_pool_destroy(strings);
    return 0;
}
