#include "dblm_get_callback_isolation_common.h"

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static int minimal_callback(const void *stored, size_t stored_len, void *user) {
    GetIsolationState *state = (GetIsolationState *)user;
    if (!state || !state->ctx || (!stored && stored_len)) return -1;
    get_isolation_sink += stored_len ? ((const uint8_t *)stored)[0] : 0;
    return 0;
}

int main(void) {
    uint8_t *encoded = NULL; size_t length = 0;
    FlatStringPool *strings = NULL; FlatCollectionPool *collections = NULL;
    GetIsolationState state; int round;
    memset(&state, 0, sizeof(state)); state.ctx = &state;
    if (get_isolation_prepare(&encoded, &length, &strings, &collections) != 0) return 1;
    for (round = 0; round <= GET_ISOLATION_ROUNDS; ++round) {
        uint64_t elapsed;
        if (get_isolation_run(encoded, length, &state, minimal_callback, &elapsed) != 0) return 1;
        if (round) printf("DBLM-GET-CALLBACK-MINIMAL|round=%d|iterations=%d|avg_ns=%.3f\n", round, GET_ISOLATION_ITERATIONS, (double)elapsed / GET_ISOLATION_ITERATIONS);
    }
    printf("DBLM-GET-CALLBACK-MINIMAL-DONE|encoded_bytes=%zu|sink=%llu|status=PASS\n", length, (unsigned long long)get_isolation_sink);
    return get_isolation_finish(encoded, strings, collections);
}
