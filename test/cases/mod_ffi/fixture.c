#include <stdint.h>
#include <stddef.h>
#if defined(_WIN32)
#define FFI_EXPORT __declspec(dllexport)
#else
#define FFI_EXPORT __attribute__((visibility("default")))
#endif
FFI_EXPORT int32_t flat_test_add(int32_t a, int32_t b) { return a + b; }
FFI_EXPORT int32_t flat_test_sum_bytes(const char *p, int32_t n) {
    int32_t sum = 0, i;
    if (!p || n < 0) return -1;
    for (i = 0; i < n; ++i) sum += (unsigned char)p[i];
    return sum;
}
FFI_EXPORT size_t flat_test_strlen(const char *p) {
    size_t n = 0;
    if (!p) return 0;
    while (p[n]) ++n;
    return n;
}
