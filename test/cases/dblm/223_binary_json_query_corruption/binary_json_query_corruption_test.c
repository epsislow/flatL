#include "flat_native_mod.h"
#include "flat_dblm_binary_json.h"
#include "flat_json_binary.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int check_match(FlatNativeCtx *ctx, const char *expression,
                       const void *bytes, size_t length, int expected) {
    void *plan = flat_json_query_compile(expression);
    int matched = -1, rc;
    if (!plan) {
        fprintf(stderr, "query compile failed: %s\n", expression);
        return -1;
    }
    rc = flat_json_query_match_binary(ctx, plan, bytes, length, &matched);
    flat_json_query_free(plan);
    if (rc != 0 || matched != expected) {
        fprintf(stderr, "binary query mismatch: expr=%s rc=%d matched=%d expected=%d\n",
                expression, rc, matched, expected);
        return -1;
    }
    return 0;
}

int main(void) {
    const char *json =
        "{\"name\":\"Keyboard\",\"stock\":12,\"active\":true,"
        "\"items\":[{\"sku\":\"A\",\"price\":10},{\"sku\":\"B\",\"price\":60}]}";
    FlatStringPool *pool = flat_pool_create();
    FlatCollectionPool *collections = flat_coll_create();
    FlatValue parsed;
    FlatNativeCtx ctx;
    uint8_t *encoded = NULL, *corrupt = NULL;
    size_t encoded_length = 0;
    int rc = 1;

    memset(&ctx, 0, sizeof(ctx));
    ctx.pool = pool;
    if (!pool || !collections) {
        fprintf(stderr, "pool creation failed\n");
        goto done;
    }
    if (flat_json_parse(json, &parsed, pool, collections) != 0 ||
        flat_dblm_bjson_encode(&parsed, pool, collections,
                               &encoded, &encoded_length) != 0) {
        fprintf(stderr, "source parse/FLJ1 encode failed\n");
        goto done;
    }
    if (check_match(&ctx,
            "$.stock >= 8 AND $.items[*].price between 25 to 65",
            encoded, encoded_length, 1) != 0 ||
        check_match(&ctx, "$.name contains \"board\"",
            encoded, encoded_length, 1) != 0 ||
        check_match(&ctx, "$.active is false",
            encoded, encoded_length, 0) != 0)
        goto done;

    corrupt = (uint8_t *)malloc(encoded_length);
    if (!corrupt) goto done;
    memcpy(corrupt, encoded, encoded_length);
    /* The first root object's child offset must remain inside this FLJ1 record. */
    {
        uint64_t bad_offset = (uint64_t)encoded_length + 64u;
        size_t offset_at = 32u + 12u + 8u + 16u;
        unsigned i;
        for (i = 0; i < 8; ++i)
            corrupt[offset_at + i] = (uint8_t)(bad_offset >> (i * 8));
    }
    if (check_match(&ctx, "$.stock >= 8", corrupt, encoded_length, 0) != 0)
        goto done;

    memcpy(corrupt, encoded, encoded_length);
    corrupt[0] ^= 0x20;
    if (check_match(&ctx, "$.stock >= 8", corrupt, encoded_length, 0) != 0)
        goto done;

    puts("dblm-binary-json-query-corruption-ok");
    rc = 0;
done:
    free(corrupt);
    free(encoded);
    if (collections) flat_coll_destroy(collections);
    if (pool) flat_pool_destroy(pool);
    return rc;
}
