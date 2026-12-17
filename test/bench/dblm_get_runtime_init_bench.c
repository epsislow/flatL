#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_init(const void *p, size_t n, void *u) {
    GetRuntimeState *s = (GetRuntimeState *)u;
    FlatJsonBinaryDoc doc; FlatJsonBinaryValue root; size_t capacity;
    if (!s || (!p && n) || n > (SIZE_MAX - 64u) / 6u) return -1;
    memset(&doc, 0, sizeof doc); memset(&root, 0, sizeof root);
    capacity = n * 6u + 64u; s->sink += capacity;
    return 0;
}
