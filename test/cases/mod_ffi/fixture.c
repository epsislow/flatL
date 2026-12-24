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


/* FFI8 ABI coverage fixtures. */
FFI_EXPORT uint32_t flat_test_u32_add(uint32_t a, uint32_t b) {
    return a + b;
}
FFI_EXPORT uint8_t flat_test_bool_not(uint8_t value) {
    return value ? 0u : 1u;
}
FFI_EXPORT double flat_test_f64_weighted(double a, double b) {
    return a * 2.0 + b;
}
FFI_EXPORT int32_t flat_test_str_sum(const char *p, size_t n) {
    size_t i;
    int32_t sum = 0;
    if (!p && n) return -1;
    for (i = 0; i < n; ++i) sum += (unsigned char)p[i];
    return sum;
}
FFI_EXPORT size_t flat_test_cstr_len(const char *p) {
    size_t n = 0;
    if (!p) return 0;
    while (p[n]) ++n;
    return n;
}
FFI_EXPORT uint8_t flat_test_ptr_is_null(const void *p) {
    return p == NULL ? 1u : 0u;
}

/* FFI11 native-width integer ABI fixtures. */
FFI_EXPORT intptr_t flat_test_sx_add(intptr_t a, intptr_t b) {
    return a + b;
}
FFI_EXPORT uintptr_t flat_test_ux_add(uintptr_t a, uintptr_t b) {
    return a + b;
}
