#include "dblm_get_runtime_callback_common.h"
int get_runtime_callback_noop(const void *p, size_t n, void *u) {
    GetRuntimeState *s = (GetRuntimeState *)u;
    if (!s || (!p && n)) return -1;
    s->sink += n != 0;
    return 0;
}
