#include "flat_dblm_binary_json.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *where, const char *input) {
    fprintf(stderr, "flj1-direct-serializer failure: %s%s%s\n", where,
            input ? " input=" : "", input ? input : "");
    return 1;
}

static int check_canonical_order(const FlatJsonBinaryValue *view,
                                 unsigned depth) {
    FlatJsonBinaryType type;
    if (!view || depth > 128 || flat_json_binary_type(view, &type) != 0)
        return -1;
    if (type == FLAT_JSON_BINARY_OBJECT) {
        uint64_t count, i;
        const char *previous = NULL;
        size_t previous_length = 0;
        if (flat_json_binary_object_count(view, &count) != 0) return -1;
        for (i = 0; i < count; ++i) {
            const char *key;
            size_t key_length;
            FlatJsonBinaryValue child;
            if (flat_json_binary_object_at(view, i, &key, &key_length,
                                           &child) != 0)
                return -1;
            if (previous) {
                size_t common = previous_length < key_length
                    ? previous_length : key_length;
                int cmp = common ? memcmp(previous, key, common) : 0;
                if (cmp > 0 || (cmp == 0 && previous_length >= key_length))
                    return -1;
            }
            if (check_canonical_order(&child, depth + 1) != 0) return -1;
            previous = key;
            previous_length = key_length;
        }
    } else if (type == FLAT_JSON_BINARY_ARRAY) {
        uint64_t count, i;
        if (flat_json_binary_array_count(view, &count) != 0) return -1;
        for (i = 0; i < count; ++i) {
            FlatJsonBinaryValue child;
            if (flat_json_binary_array_get(view, i, &child) != 0 ||
                check_canonical_order(&child, depth + 1) != 0)
                return -1;
        }
    }
    return 0;
}

static int check_one(const char *json) {
    FlatStringPool *sp = flat_pool_create();
    FlatStringPool *decoded_sp = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create();
    FlatCollectionPool *decoded_cp = flat_coll_create();
    FlatValue source, decoded;
    uint8_t *encoded = NULL, *roundtrip_encoded = NULL;
    size_t encoded_length = 0, roundtrip_length = 0;
    size_t output_length = 0, profiled_length = 0;
    char *expected = NULL, *actual = NULL;
    FlatDblmBJsonProfile profile;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    int rc = 1;
    memset(&doc, 0, sizeof(doc));
    if (!sp || !decoded_sp || !cp || !decoded_cp)
        goto done;
    if (flat_json_parse(json, &source, sp, cp) != 0)
        goto done;
    if (flat_dblm_bjson_encode(&source, sp, cp, &encoded, &encoded_length) != 0)
        goto done;
    if (flat_json_binary_open_fast(&doc, encoded, encoded_length) != 0 ||
        flat_json_binary_root(&doc, &root) != 0 ||
        check_canonical_order(&root, 0) != 0)
        goto done;
    if (flat_dblm_bjson_decode_view(&root, decoded_sp, decoded_cp, &decoded) != 0)
        goto done;
    /* Round-trip is the compatibility contract for this pre-release format:
     * set/encode -> get/decode -> encode must reproduce the exact canonical
     * FLJ1 bytes. No canonical-order validation is performed by get/open. */
    if (flat_dblm_bjson_encode(&decoded, decoded_sp, decoded_cp,
                               &roundtrip_encoded, &roundtrip_length) != 0 ||
        roundtrip_length != encoded_length ||
        memcmp(roundtrip_encoded, encoded, encoded_length) != 0)
        goto done;
    expected = (char *)malloc(encoded_length * 4 + 128);
    actual = (char *)malloc(encoded_length * 4 + 128);
    if (!expected || !actual) goto done;
    if (flat_json_stringify(&decoded, decoded_sp, decoded_cp,
                            expected, encoded_length * 4 + 128) != 0)
        goto done;
    if (flat_dblm_bjson_stringify_view(&root, actual,
                                       encoded_length * 4 + 128,
                                       &output_length) != 0)
        goto done;
    if (output_length != strlen(expected) ||
        memcmp(actual, expected, output_length + 1) != 0) {
        fprintf(stderr, "serializer mismatch\n expected: %s\n actual:   %s\n",
                expected, actual);
        goto done;
    }
    memset(&profile, 0, sizeof(profile));
    if (flat_dblm_bjson_stringify_view_profiled(&root, actual,
            encoded_length * 4 + 128, &profiled_length, &profile) != 0 ||
        profiled_length != output_length ||
        memcmp(actual, expected, profiled_length + 1) != 0 ||
        profile.values == 0) goto done;
    rc = 0;
done:
    if (rc) fail("round-trip comparison", json);
    flat_json_binary_close(&doc);
    free(actual);
    free(expected);
    free(roundtrip_encoded);
    free(encoded);
    if (cp) flat_coll_destroy(cp);
    if (decoded_cp) flat_coll_destroy(decoded_cp);
    if (sp) flat_pool_destroy(sp);
    if (decoded_sp) flat_pool_destroy(decoded_sp);
    return rc;
}

static int check_f32_number(void) {
    FlatStringPool *sp = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create();
    FlatValue source;
    uint8_t *encoded = NULL;
    size_t encoded_length = 0, output_length = 0;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    char expected[128], actual[128];
    int rc = 1;
    memset(&doc, 0, sizeof(doc));
    if (!sp || !cp) goto done;
    memset(&source, 0, sizeof(source));
    flat_number_set_decimal_f32(&source, 1.234567f);
    if (flat_dblm_bjson_encode(&source, sp, cp, &encoded, &encoded_length) != 0 ||
        flat_json_binary_open(&doc, encoded, encoded_length) != 0 ||
        flat_json_binary_root(&doc, &root) != 0 ||
        flat_json_stringify(&source, sp, cp, expected, sizeof(expected)) != 0 ||
        flat_dblm_bjson_stringify_view(&root, actual, sizeof(actual),
                                       &output_length) != 0 ||
        output_length != strlen(expected) ||
        memcmp(actual, expected, output_length + 1) != 0)
        goto done;
    rc = 0;
done:
    if (rc) fail("F32 number formatting", NULL);
    flat_json_binary_close(&doc);
    free(encoded);
    if (cp) flat_coll_destroy(cp);
    if (sp) flat_pool_destroy(sp);
    return rc;
}

static int check_subtrees(void) {
    static const char *json =
        "{\"z\":{\"b\":[1,true,null],\"a\":\"subtree\"},"
        "\"scalar\":-12.5,\"array\":[\"x\",{\"y\":2}]}";
    FlatStringPool *sp = flat_pool_create(), *decoded_sp = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create(), *decoded_cp = flat_coll_create();
    FlatValue source, decoded;
    uint8_t *encoded = NULL;
    size_t encoded_length = 0, output_length = 0;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root, view;
    char expected[4096], actual[4096];
    const char *paths[] = {"/z", "/z/b", "/scalar", "/array/1/y"};
    size_t i;
    int rc = 1;
    memset(&doc, 0, sizeof(doc));
    if (!sp || !decoded_sp || !cp || !decoded_cp ||
        flat_json_parse(json, &source, sp, cp) != 0 ||
        flat_dblm_bjson_encode(&source, sp, cp, &encoded, &encoded_length) != 0 ||
        flat_json_binary_open(&doc, encoded, encoded_length) != 0 ||
        flat_json_binary_root(&doc, &root) != 0)
        goto done;
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        if (flat_json_binary_pointer_get(&root, paths[i], strlen(paths[i]), &view) != 0 ||
            flat_dblm_bjson_decode_view(&view, decoded_sp, decoded_cp, &decoded) != 0 ||
            flat_json_stringify(&decoded, decoded_sp, decoded_cp,
                                expected, sizeof(expected)) != 0 ||
            flat_dblm_bjson_stringify_view(&view, actual, sizeof(actual),
                                           &output_length) != 0 ||
            output_length != strlen(expected) ||
            memcmp(actual, expected, output_length + 1) != 0) {
            fail("subtree view", paths[i]);
            goto done;
        }
    }
    rc = 0;
done:
    flat_json_binary_close(&doc);
    free(encoded);
    if (cp) flat_coll_destroy(cp);
    if (decoded_cp) flat_coll_destroy(decoded_cp);
    if (sp) flat_pool_destroy(sp);
    if (decoded_sp) flat_pool_destroy(decoded_sp);
    return rc;
}

static int check_capacity_and_embedded_nul(void) {
    static const char json[] = "\"\\u0000x\"";
    static const char expected[] = {'"', '\0', 'x', '"', '\0'};
    FlatStringPool *sp = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create();
    FlatValue source;
    uint8_t *encoded = NULL;
    size_t encoded_length = 0, output_length = 99;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    char small[2], output[128];
    int rc = 1;
    memset(&doc, 0, sizeof(doc));
    if (!sp || !cp || flat_json_parse(json, &source, sp, cp) != 0 ||
        flat_dblm_bjson_encode(&source, sp, cp, &encoded, &encoded_length) != 0 ||
        flat_json_binary_open(&doc, encoded, encoded_length) != 0 ||
        flat_json_binary_root(&doc, &root) != 0)
        goto done;
    if (flat_dblm_bjson_stringify_view(&root, small, sizeof(small),
                                       &output_length) == 0 || output_length != 0)
        goto done;
    if (flat_dblm_bjson_stringify_view(&root, output, sizeof(output),
                                       &output_length) != 0 ||
        output_length != sizeof(expected) - 1 ||
        memcmp(output, expected, sizeof(expected)) != 0)
        goto done;
    rc = 0;
done:
    if (rc) fail("capacity or embedded-NUL behavior", json);
    flat_json_binary_close(&doc);
    free(encoded);
    if (cp) flat_coll_destroy(cp);
    if (sp) flat_pool_destroy(sp);
    return rc;
}


static int check_json_integer_precision(void) {
    static const char *tokens[] = {
        "9007199254740993",
        "-9007199254740993",
        "9223372036854775807",
        "-9223372036854775808",
        "18446744073709551615"
    };
    FlatStringPool *sp = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create();
    FlatValue value;
    FlatSlotTypeKind suffix_kind = FLAT_SLOT_TYPE_NONE;
    int had_suffix = 0;
    char panic[64];
    char rendered[128];
    size_t i;
    int rc = 1;
    if (!sp || !cp) goto done;
    for (i = 0; i < sizeof(tokens) / sizeof(tokens[0]); ++i) {
        rendered[0] = '\0';
        if (flat_json_parse(tokens[i], &value, sp, cp) != 0 ||
            flat_number_class(&value) != FLAT_NUM_CLASS_WHOLE ||
            flat_json_stringify(&value, sp, cp, rendered, sizeof(rendered)) != 0 ||
            strcmp(rendered, tokens[i]) != 0) {
            fprintf(stderr, "JSON integer precision mismatch: expected=%s actual=%s\n",
                    tokens[i], rendered);
            goto done;
        }
    }
    /* Explicit FlatL integer suffixes also retain their exact payload through
     * the general JSON serializer used by DBMAR WASM bind. */
    if (flat_number_parse_literal_with_optional_suffix(
            "18446744073709551615:u64", &value, &suffix_kind, &had_suffix,
            panic, sizeof(panic)) != 0 || !had_suffix ||
        suffix_kind != FLAT_SLOT_TYPE_U64 ||
        flat_json_stringify(&value, sp, cp, rendered, sizeof(rendered)) != 0 ||
        strcmp(rendered, "18446744073709551615") != 0)
        goto done;
    /* Decimal/exponent values stay decimal F64; negative zero stays signed. */
    if (flat_json_parse("1.25e+12", &value, sp, cp) != 0 ||
        flat_number_class(&value) != FLAT_NUM_CLASS_DECIMAL ||
        flat_json_parse("-0", &value, sp, cp) != 0 ||
        flat_number_class(&value) != FLAT_NUM_CLASS_DECIMAL ||
        !signbit(flat_number_as_f64(&value)))
        goto done;
    /* Values outside FlatL's exact signed/unsigned 64-bit integer domain must
     * fail instead of being silently rounded through double. */
    if (flat_json_parse("18446744073709551616", &value, sp, cp) == 0 ||
        flat_json_parse("-9223372036854775809", &value, sp, cp) == 0 ||
        flat_json_parse("01", &value, sp, cp) == 0)
        goto done;
    rc = 0;
done:
    if (rc) fail("exact JSON integer parse/stringify", NULL);
    if (cp) flat_coll_destroy(cp);
    if (sp) flat_pool_destroy(sp);
    return rc;
}

static int check_large_object(void) {
    char json[16384];
    size_t used = 0;
    int i, n;
    json[used++] = '{';
    for (i = FLAT_OBJ_MAX_KEYS - 1; i >= 0; --i) {
        n = snprintf(json + used, sizeof(json) - used,
                     "%s\"key_%03d\":%d", i == FLAT_OBJ_MAX_KEYS - 1 ? "" : ",",
                     i, i);
        if (n < 0 || (size_t)n >= sizeof(json) - used) return 1;
        used += (size_t)n;
    }
    if (used + 2 > sizeof(json)) return 1;
    json[used++] = '}';
    json[used] = '\0';
    return check_one(json);
}

int main(void) {
    static const char *cases[] = {
        "null", "true", "false", "0", "-0", "-9223372036854775807",
        "18446744073709551615", "-0.0", "1.25e+12", "3.141592653589793",
        "\"hello\\n\\r\\t\\\\\\\"\\u20ac\"", "[]", "{}",
        "[null,true,false,0,-1,1.5,\"x\",[],{}]",
        ("{\"z\":1,\"a\":2,\"aa\":3,\"nested\":{\"q\":true,\"b\":false},"
         "\"items\":[null,1.25,\"tail\",{\"ok\":false}]}") ,
        "{\"中\":3,\"z\":2,\"é\":1,\"a\":0}"
    };
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        if (check_one(cases[i]) != 0) return 1;
    if (check_f32_number() != 0 || check_subtrees() != 0 ||
        check_capacity_and_embedded_nul() != 0 || check_large_object() != 0 ||
        check_json_integer_precision() != 0)
        return 1;
    puts("dblm-binary-json-direct-serializer-ok");
    return 0;
}
