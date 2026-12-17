#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_view(const void *p, size_t n, void *u) {
    GetRuntimeState *s = (GetRuntimeState *)u;
    FlatJsonBinaryDoc doc; FlatJsonBinaryValue root;
    if (!s || (!p && n)) return -1;
    memset(&doc, 0, sizeof doc); memset(&root, 0, sizeof root);
    if (flat_json_binary_open_fast(&doc, p, n) != 0 ||
        flat_json_binary_root(&doc, &root) != 0) {
        flat_json_binary_close(&doc); return -1;
    }
    s->sink += root.length;
    flat_json_binary_close(&doc);
    return 0;
}
