#ifndef FLAT_DBLM_GET_RUNTIME_CALLBACK_COMMON_H
#define FLAT_DBLM_GET_RUNTIME_CALLBACK_COMMON_H
#define _POSIX_C_SOURCE 200809L
#include "flat_dblm_runtime.h"
#include "flat_dblm_binary_json.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef GET_RUNTIME_ITERATIONS
#define GET_RUNTIME_ITERATIONS 2000
#endif
#define GET_RUNTIME_ROUNDS 3

typedef int (*GetRuntimeCallback)(const void *, size_t, void *);
typedef struct GetRuntimeState {
    FlatStringPool *strings;
    FlatCollectionPool *collections;
    uint64_t sink;
} GetRuntimeState;

static uint64_t get_runtime_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static int get_runtime_prepare(FlatDblmRuntime *rt, uint32_t *id,
                               uint8_t **encoded, size_t *encoded_len,
                               GetRuntimeState *state, char *root, size_t root_cap) {
    static const char json[] =
        "{\"enabled\":true,\"id\":2000,\"name\":\"flatl-runtime-callback\","
        "\"payload\":{\"count\":42,\"items\":[1,2,3,4,5]},\"version\":1}";
    FlatValue value;
    char path[768], err[256] = {0};
    int lmdb = 0, n;
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0]) tmp = "/tmp";
    n = snprintf(root, root_cap, "%s/flat-dblm-get-runtime-XXXXXX", tmp);
    if (n < 0 || (size_t)n >= root_cap || !mkdtemp(root)) return -1;
    n = snprintf(path, sizeof path, "%s/env", root);
    if (n < 0 || (size_t)n >= sizeof path) return -1;
    flat_dblm_runtime_init(rt);
    if (flat_dblm_open_ex_cache_format(rt, path, 0, 1000, 1024 * 1024,
            0, 0, 0, 0, 1, 1, id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "runtime open failed: %s (%d)\n", err, lmdb); return -1;
    }
    state->strings = flat_pool_create();
    state->collections = flat_coll_create();
    memset(&value, 0, sizeof value);
    if (!state->strings || !state->collections ||
        flat_json_parse(json, &value, state->strings, state->collections) != 0 ||
        flat_dblm_bjson_encode(&value, state->strings, state->collections,
                               encoded, encoded_len) != 0) return -1;
    flat_value_release(state->collections, state->strings, &value);
    if (flat_dblm_set(rt, *id, 0, "record", 6, json, strlen(json),
                      err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "runtime set failed: %s (%d)\n", err, lmdb); return -1;
    }
    return 0;
}

static int get_runtime_measure(FlatDblmRuntime *rt, uint32_t id,
                               GetRuntimeCallback callback, GetRuntimeState *state,
                               uint64_t *elapsed) {
    char err[256] = {0};
    int lmdb = 0, found = 0;
    uint64_t i, start = get_runtime_now_ns();
    volatile GetRuntimeCallback indirect = callback;
    for (i = 0; i < GET_RUNTIME_ITERATIONS; ++i) {
        if (flat_dblm_get_view(rt, id, 0, "record", 6, indirect, state,
                               &found, err, sizeof err, &lmdb) != 0 || !found) {
            fprintf(stderr, "runtime get_view failed: %s (%d) found=%d\n", err, lmdb, found);
            return -1;
        }
    }
    *elapsed = get_runtime_now_ns() - start;
    return 0;
}

static int get_runtime_finish(FlatDblmRuntime *rt, uint32_t id,
                              uint8_t *encoded, GetRuntimeState *state,
                              const char *root) {
    char err[256] = {0}, path[768]; int lmdb = 0, n;
    if (flat_dblm_close(rt, id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "runtime close failed: %s (%d)\n", err, lmdb); return -1;
    }
    flat_dblm_runtime_destroy(rt);
    free(encoded);
    if (state->collections) flat_coll_destroy(state->collections);
    if (state->strings) flat_pool_destroy(state->strings);
    n = snprintf(path, sizeof path, "%s/env/data.mdb", root); if (n > 0) unlink(path);
    n = snprintf(path, sizeof path, "%s/env/lock.mdb", root); if (n > 0) unlink(path);
    n = snprintf(path, sizeof path, "%s/env", root); if (n > 0) rmdir(path);
    rmdir(root);
    return 0;
}

static inline int get_runtime_run(const char *label, GetRuntimeCallback callback) {
    FlatDblmRuntime rt; uint32_t id = 0;
    uint8_t *encoded = NULL; size_t encoded_len = 0;
    GetRuntimeState state; char root[512] = {0}; int round, rc = 1;
    memset(&state, 0, sizeof state);
    if (get_runtime_prepare(&rt, &id, &encoded, &encoded_len, &state,
                            root, sizeof root) != 0) return 1;
    for (round = 0; round <= GET_RUNTIME_ROUNDS; ++round) {
        uint64_t elapsed;
        if (get_runtime_measure(&rt, id, callback, &state, &elapsed) != 0) goto done;
        if (round) printf("DBLM-GET-RUNTIME-%s|round=%d|iterations=%d|avg_ns=%.3f\n",
                          label, round, GET_RUNTIME_ITERATIONS,
                          (double)elapsed / GET_RUNTIME_ITERATIONS);
    }
    printf("DBLM-GET-RUNTIME-%s-DONE|encoded_bytes=%zu|sink=%llu|status=PASS\n",
           label, encoded_len, (unsigned long long)state.sink);
    rc = 0;
done:
    if (get_runtime_finish(&rt, id, encoded, &state, root) != 0) rc = 1;
    return rc;
}
#endif
