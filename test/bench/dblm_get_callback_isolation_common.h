#ifndef FLAT_DBLM_GET_CALLBACK_ISOLATION_COMMON_H
#define FLAT_DBLM_GET_CALLBACK_ISOLATION_COMMON_H
#define _POSIX_C_SOURCE 200809L
#include "flat_dblm_binary_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef GET_ISOLATION_ITERATIONS
#define GET_ISOLATION_ITERATIONS 200000
#endif
#define GET_ISOLATION_ROUNDS 3

typedef int (*GetIsolationCallback)(const void *, size_t, void *);
typedef struct GetIsolationState { void *ctx; } GetIsolationState;
static volatile uint64_t get_isolation_sink;

static uint64_t get_isolation_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static int get_isolation_prepare(uint8_t **encoded, size_t *encoded_length,
                                 FlatStringPool **strings_out,
                                 FlatCollectionPool **collections_out) {
    static const char json[] =
        "{\"enabled\":true,\"id\":2000,\"name\":\"flatl-callback-isolation\","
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

static int get_isolation_run(const uint8_t *bytes, size_t length,
                             GetIsolationState *state,
                             GetIsolationCallback callback,
                             uint64_t *elapsed) {
    uint64_t i, start = get_isolation_now_ns();
    volatile GetIsolationCallback indirect = callback;
    for (i = 0; i < GET_ISOLATION_ITERATIONS; ++i) {
        if (indirect(bytes, length, state) != 0) return -1;
    }
    *elapsed = get_isolation_now_ns() - start;
    return 0;
}

static int get_isolation_finish(uint8_t *encoded, FlatStringPool *strings,
                                FlatCollectionPool *collections) {
    free(encoded);
    flat_coll_destroy(collections);
    flat_pool_destroy(strings);
    return 0;
}
#endif
