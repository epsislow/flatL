#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_decode(const void *p, size_t n, void *u) {
    GetRuntimeState *s = (GetRuntimeState *)u;
    FlatJsonBinaryDoc doc; FlatJsonBinaryValue root; FlatValue decoded;
    int rc = -1;
    if (!s || (!p && n)) return -1;
    memset(&doc, 0, sizeof doc); memset(&root, 0, sizeof root);
    memset(&decoded, 0, sizeof decoded);
    if (flat_json_binary_open_fast(&doc, p, n) == 0 &&
        flat_json_binary_root(&doc, &root) == 0 &&
        flat_dblm_bjson_decode_view(&root, s->strings, s->collections, &decoded) == 0) {
        s->sink += decoded.tag;
        rc = 0;
    }
    if (rc == 0) flat_value_release(s->collections, s->strings, &decoded);
    flat_json_binary_close(&doc);
    return rc;
}
