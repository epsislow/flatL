#define _POSIX_C_SOURCE 200809L
#include "flat_dblm_binary_json.h"
#include "flat_number.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef BENCH_ITERATIONS
#define BENCH_ITERATIONS 1000
#endif
#define OUTPUT_CAPACITY (1024u * 1024u)

static uint64_t now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

static int make_document(char **out_json) {
    size_t cap = 65536, used = 0;
    char *json = (char *)malloc(cap);
    int i, n;
    if (!json) return -1;
    n = snprintf(json, cap, "{");
    if (n < 0 || (size_t)n >= cap) { free(json); return -1; }
    used = (size_t)n;
    for (i = 0; i < 64; ++i) {
        n = snprintf(json + used, cap - used,
                     "%s\"field_%03d\":{\"id\":%d,\"enabled\":%s,\"name\":\"value-%d-\\u20ac\",\"items\":[1,2,3,4,5]}",
                     i ? "," : "", i, i, (i & 1) ? "true" : "false", i);
        if (n < 0 || (size_t)n >= cap - used) { free(json); return -1; }
        used += (size_t)n;
    }
    if (used + 2 > cap) { free(json); return -1; }
    json[used++] = '}'; json[used] = '\0';
    *out_json = json;
    return 0;
}

static int run_round(const FlatJsonBinaryValue *root, FlatStringPool *strings,
                     FlatCollectionPool *collections, const uint8_t *encoded,
                     size_t encoded_length, char *output, size_t output_capacity,
                     uint64_t *direct_ns, uint64_t *legacy_ns) {
    uint64_t start, i;
    size_t output_length;
    start = now_ns();
    for (i = 0; i < BENCH_ITERATIONS; ++i) {
        FlatJsonBinaryDoc direct_doc;
        FlatJsonBinaryValue direct_root;
        int rc;
        memset(&direct_doc, 0, sizeof(direct_doc));
        rc = flat_json_binary_open(&direct_doc, encoded, encoded_length);
        if (rc == 0) rc = flat_json_binary_root(&direct_doc, &direct_root);
        if (rc == 0)
            rc = flat_dblm_bjson_stringify_view(&direct_root, output,
                                                output_capacity, &output_length);
        flat_json_binary_close(&direct_doc);
        if (rc != 0) return -1;
    }
    *direct_ns = now_ns() - start;

    start = now_ns();
    for (i = 0; i < BENCH_ITERATIONS; ++i) {
        FlatValue decoded;
        if (flat_dblm_bjson_decode(encoded, encoded_length, strings,
                                   collections, &decoded) != 0 ||
            flat_json_stringify(&decoded, strings, collections,
                                output, output_capacity) != 0) {
            return -1;
        }
        flat_value_release(collections, strings, &decoded);
    }
    *legacy_ns = now_ns() - start;
    (void)root;
    return 0;
}

int main(void) {
    char *json = NULL;
    char *output = NULL;
    FlatStringPool *strings = NULL;
    FlatCollectionPool *collections = NULL;
    FlatValue source;
    uint8_t *encoded = NULL;
    size_t encoded_length = 0;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    uint64_t direct[3], legacy[3];
    int round, rc = 1;
    memset(&doc, 0, sizeof(doc));
    if (make_document(&json) != 0) goto done;
    strings = flat_pool_create();
    collections = flat_coll_create();
    output = (char *)malloc(OUTPUT_CAPACITY);
    if (!strings || !collections || !output ||
        flat_json_parse(json, &source, strings, collections) != 0 ||
        flat_dblm_bjson_encode(&source, strings, collections,
                               &encoded, &encoded_length) != 0 ||
        flat_json_binary_open(&doc, encoded, encoded_length) != 0 ||
        flat_json_binary_root(&doc, &root) != 0)
        goto done;

    /* Warm-up both paths before collecting the three measured rounds. */
    {
        uint64_t d, l;
        if (run_round(&root, strings, collections, encoded, encoded_length,
                      output, OUTPUT_CAPACITY, &d, &l) != 0)
            goto done;
    }
    for (round = 0; round < 3; ++round) {
        if (run_round(&root, strings, collections, encoded, encoded_length,
                      output, OUTPUT_CAPACITY, &direct[round], &legacy[round]) != 0)
            goto done;
        printf("DBLM-FLJ1-SERIALIZER|round=%d|iterations=%d|direct_us=%llu|decode_stringify_us=%llu\n",
               round + 1, BENCH_ITERATIONS,
               (unsigned long long)(direct[round] / 1000),
               (unsigned long long)(legacy[round] / 1000));
    }
    printf("DBLM-FLJ1-SERIALIZER-DONE|encoded_bytes=%zu|status=PASS\n", encoded_length);
    rc = 0;
done:
    if (rc) fprintf(stderr, "serializer benchmark setup or execution failed\n");
    flat_json_binary_close(&doc);
    free(encoded);
    free(output);
    free(json);
    if (collections) flat_coll_destroy(collections);
    if (strings) flat_pool_destroy(strings);
    return rc;
}
