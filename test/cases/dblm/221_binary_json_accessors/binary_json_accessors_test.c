#include "flat_json_binary.h"
#include "flat_dblm_binary_json.h"
#include "flat_value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail(const char *where) {
    fprintf(stderr, "flj1-accessor failure: %s\n", where);
    return 1;
}

int main(void) {
    static const char *json =
        "{\"name\":\"Ada\",\"meta\":{\"city\":\"Bucharest\",\"a/b\":{\"~key\":42}},"
        "\"items\":[null,true,3.5,\"tail\",{\"ok\":false}],\"empty\":[],\"zero\":{}}";
    FlatStringPool *strings = flat_pool_create();
    FlatCollectionPool *collections = flat_coll_create();
    FlatValue parsed;
    uint8_t *encoded = NULL;
    size_t encoded_length = 0;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root_value, value, child;
    FlatJsonBinaryType type;
    const char *text;
    size_t text_length;
    uint64_t count;
    int boolean_value;
    uint8_t number_class, number_storage;
    uint64_t number_bits;
    int rc = 1;

    memset(&doc, 0, sizeof(doc));
    if (!strings || !collections) return fail("pool creation");
    if (flat_json_parse(json, &parsed, strings, collections) != 0)
        return fail("source JSON parse");
    if (flat_dblm_bjson_encode(&parsed, strings, collections,
                               &encoded, &encoded_length) != 0)
        return fail("FLJ1 encode");
    if (flat_json_binary_open(&doc, encoded, encoded_length) != 0)
        return fail("open and validate");
    if (flat_json_binary_root(&doc, &root_value) != 0)
        return fail("root");
    if (flat_json_binary_type(&root_value, &type) != 0 ||
        type != FLAT_JSON_BINARY_OBJECT)
        return fail("root type");
    if (flat_json_binary_object_count(&root_value, &count) != 0 || count != 5)
        return fail("root object count");

    if (flat_json_binary_object_get(&root_value, "name", 4, &value) != 0 ||
        flat_json_binary_string(&value, &text, &text_length) != 0 ||
        text_length != 3 || memcmp(text, "Ada", 3) != 0 ||
        text < (const char *)encoded || text >= (const char *)encoded + encoded_length)
        return fail("zero-copy string lookup");

    if (flat_json_binary_pointer_get(&root_value, "/meta/a~1b/~0key", 16, &value) != 0 ||
        flat_json_binary_number_parts(&value, &number_class, &number_storage,
                                     &number_bits) != 0 ||
        number_class > 1 || number_storage > 9)
        return fail("escaped JSON Pointer and number parts");
    if (number_storage == 0) {
        double number_value;
        memcpy(&number_value, &number_bits, sizeof(number_value));
        if (number_value != 42.0) return fail("exact number payload");
    }

    if (flat_json_binary_pointer_get(&root_value, "/items/1", 8, &value) != 0 ||
        flat_json_binary_bool(&value, &boolean_value) != 0 || !boolean_value)
        return fail("array boolean access");
    if (flat_json_binary_pointer_get(&root_value, "/items/4/ok", 11, &value) != 0 ||
        flat_json_binary_bool(&value, &boolean_value) != 0 || boolean_value)
        return fail("nested array/object access");
    if (flat_json_binary_pointer_get(&root_value, "/missing", 8, &value) != 1)
        return fail("missing pointer path");
    if (flat_json_binary_pointer_get(&root_value, "/items/01", 9, &value) != -1)
        return fail("invalid array index syntax");
    if (flat_json_binary_pointer_get(&root_value, "/meta/~2", 8, &value) != -1)
        return fail("invalid pointer escape");

    if (flat_json_binary_object_get(&root_value, "items", 5, &value) != 0 ||
        flat_json_binary_array_count(&value, &count) != 0 || count != 5)
        return fail("array count");
    {
        FlatJsonBinaryArrayIter iter;
        uint64_t seen = 0;
        if (flat_json_binary_array_iter_init(&value, &iter) != 0)
            return fail("array iterator init");
        while ((rc = flat_json_binary_array_iter_next(&iter, &child)) > 0) ++seen;
        if (rc != 0 || seen != 5) return fail("array iterator");
    }
    {
        FlatJsonBinaryObjectIter iter;
        uint64_t seen = 0;
        if (flat_json_binary_object_iter_init(&root_value, &iter) != 0)
            return fail("object iterator init");
        while ((rc = flat_json_binary_object_iter_next(&iter, &text,
                                                        &text_length, &child)) > 0)
            ++seen;
        if (rc != 0 || seen != 5) return fail("object iterator");
    }
    if (flat_json_binary_object_get(&root_value, "empty", 5, &value) != 0 ||
        flat_json_binary_array_count(&value, &count) != 0 || count != 0)
        return fail("empty array");
    if (flat_json_binary_object_get(&root_value, "zero", 4, &value) != 0 ||
        flat_json_binary_object_count(&value, &count) != 0 || count != 0)
        return fail("empty object");

    flat_value_release(collections, strings, &parsed);
    memset(&parsed, 0, sizeof(parsed));
    if (flat_json_parse("{\"items\":[null],\"emptyArr\":[]}", &parsed, strings,
                        collections) != 0)
        return fail("sparse items+empty array parse");
    free(encoded);
    encoded = NULL;
    encoded_length = 0;
    if (flat_dblm_bjson_encode(&parsed, strings, collections, &encoded,
                               &encoded_length) != 0)
        return fail("sparse items+empty array encode");
    flat_json_binary_close(&doc);
    if (flat_json_binary_open(&doc, encoded, encoded_length) != 0)
        return fail("sparse open");
    if (flat_json_binary_root(&doc, &root_value) != 0)
        return fail("sparse root");
    if (flat_json_binary_object_get(&root_value, "items", 5, &value) != 0)
        return fail("sparse items object_get");
    if (flat_json_binary_array_count(&value, &count) != 0 || count != 1)
        return fail("sparse items array count");
    if (flat_json_binary_array_get(&value, 0, &child) != 0)
        return fail("sparse items[0] array_get");
    if (flat_json_binary_type(&child, &type) != 0 || type != FLAT_JSON_BINARY_NULL)
        return fail("sparse items[0] type");

    /* Open validates all nested offsets before publishing any view. */
    {
        uint8_t saved[8];
        uint64_t bad_offset;
        /* Locate the first root member's child offset in the FLJ1 directory. */
        memcpy(saved, encoded + 32 + 12 + 8 + 16, sizeof(saved));
        bad_offset = (uint64_t)encoded_length + 100;
        for (int i = 0; i < 8; ++i) encoded[32 + 12 + 8 + 16 + i] =
            (uint8_t)(bad_offset >> (8 * i));
        if (flat_json_binary_open(&doc, encoded, encoded_length) == 0) {
            memcpy(encoded + 32 + 12 + 8 + 16, saved, sizeof(saved));
            return fail("corrupt nested offset rejection");
        }
        memcpy(encoded + 32 + 12 + 8 + 16, saved, sizeof(saved));
    }
    if (flat_json_binary_open(&doc, encoded, encoded_length) != 0)
        return fail("reopen after restore");
    flat_json_binary_close(&doc);
    if (doc.opened || doc.bytes) return fail("close");

    puts("flj1-accessor-ok");
    rc = 0;
    free(encoded);
    flat_coll_destroy(collections);
    flat_pool_destroy(strings);
    return rc;
}
