#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_full(const void *p, size_t n, void *u) {
    GetRuntimeState *s = (GetRuntimeState *)u;
    FlatJsonBinaryDoc doc; FlatJsonBinaryValue root;
    size_t capacity, json_len = 0; char *json; int rc;
    FlatValue result; uint32_t ref_id;
    if (!s || (!p && n) || n > (SIZE_MAX - 64u) / 6u) return -1;
    memset(&doc, 0, sizeof doc); memset(&root, 0, sizeof root);
    memset(&result, 0, sizeof result);
    if (flat_json_binary_open_fast(&doc, p, n) != 0 ||
        flat_json_binary_root(&doc, &root) != 0) {
        flat_json_binary_close(&doc); return -1;
    }
    capacity = n * 6u + 64u;
    json = (char *)malloc(capacity);
    if (!json) { flat_json_binary_close(&doc); return -1; }
    rc = flat_dblm_bjson_stringify_view(&root, json, capacity, &json_len);
    flat_json_binary_close(&doc);
    if (rc != 0) { free(json); return -1; }
    json_len = strlen(json);
    if (json_len <= FLAT_INLINE_STR_MAX) {
        rc = flat_value_set_str_inline(&result, json, json_len);
        free(json);
    } else {
        if (flat_pool_alloc_take(s->strings, json, json_len, &ref_id) != 0) {
            free(json); return -1;
        }
        rc = flat_value_set_str_ref(&result, ref_id);
        if (rc != 0) flat_pool_release(s->strings, ref_id);
    }
    if (rc == 0) {
        s->sink += result.tag;
        flat_value_release(s->collections, s->strings, &result);
    }
    return rc;
}
