#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#define FFI_EXPORT __declspec(dllexport)
#else
#define FFI_EXPORT __attribute__((visibility("default")))
#endif
FFI_EXPORT int32_t flat_test_global_counter = 41;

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


/* FFI12 fixed-width and native-width boundary fixtures. */
FFI_EXPORT int16_t flat_test_s16_identity(int16_t value) { return value; }
FFI_EXPORT uint16_t flat_test_u16_identity(uint16_t value) { return value; }
FFI_EXPORT int32_t flat_test_s32_identity(int32_t value) { return value; }
FFI_EXPORT uint32_t flat_test_u32_identity_boundary(uint32_t value) { return value; }
FFI_EXPORT int64_t flat_test_s64_identity(int64_t value) { return value; }
FFI_EXPORT uint64_t flat_test_u64_identity(uint64_t value) { return value; }
FFI_EXPORT int64_t flat_test_sx_min(void) { return (int64_t)INTPTR_MIN; }
FFI_EXPORT uint64_t flat_test_ux_max(void) { return (uint64_t)UINTPTR_MAX; }
FFI_EXPORT int32_t flat_test_sx_is_min(intptr_t value) { return value == INTPTR_MIN ? 1 : 0; }
FFI_EXPORT int32_t flat_test_ux_is_max(uintptr_t value) { return value == UINTPTR_MAX ? 1 : 0; }

/* FFI13 opaque C-struct pointer interoperability. The struct layout remains
   private to C; FlatL only transports the pointer as an opaque `ptr` value. */
typedef struct FlatFfiTestRecord {
    int32_t code;
    double weight;
    char label[32];
} FlatFfiTestRecord;

FFI_EXPORT void *flat_test_record_create(int32_t code, double weight,
                                         const char *label) {
    FlatFfiTestRecord *record;
    size_t n;
    if (!label) return NULL;
    record = (FlatFfiTestRecord *)calloc(1, sizeof(*record));
    if (!record) return NULL;
    record->code = code;
    record->weight = weight;
    n = strlen(label);
    if (n >= sizeof(record->label)) n = sizeof(record->label) - 1;
    memcpy(record->label, label, n);
    record->label[n] = '\0';
    return record;
}

FFI_EXPORT int32_t flat_test_record_code(const void *opaque) {
    const FlatFfiTestRecord *record = (const FlatFfiTestRecord *)opaque;
    return record ? record->code : INT32_MIN;
}

FFI_EXPORT double flat_test_record_weight(const void *opaque) {
    const FlatFfiTestRecord *record = (const FlatFfiTestRecord *)opaque;
    return record ? record->weight : -1.0;
}

FFI_EXPORT uint32_t flat_test_record_label_len(const void *opaque) {
    const FlatFfiTestRecord *record = (const FlatFfiTestRecord *)opaque;
    return record ? (uint32_t)strlen(record->label) : UINT32_MAX;
}

FFI_EXPORT void flat_test_record_destroy(void *opaque) {
    free(opaque);
}

/* FFI15 call-lifecycle race fixture: keep the worker active long enough for
   wait/close interleavings to be exercised by the standalone regression. */
#if defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#include <errno.h>
#endif
FFI_EXPORT int32_t flat_test_delayed_add(int32_t a, int32_t b, int32_t delay_ms) {
#if defined(_WIN32)
    Sleep((DWORD)(delay_ms < 0 ? 0 : delay_ms));
#else
    struct timespec ts;
    if (delay_ms > 0) {
        ts.tv_sec = delay_ms / 1000;
        ts.tv_nsec = (long)(delay_ms % 1000) * 1000000L;
        while (nanosleep(&ts, &ts) != 0 && errno == EINTR) { }
    }
#endif
    return a + b;
}


/* FFI16-v30: invoke a void callback with scalar values from a native worker. */
typedef void (*FlatFfiTestAsyncCallback)(int32_t, double);
FFI_EXPORT void flat_test_invoke_async_callback(FlatFfiTestAsyncCallback callback,
                                                int32_t code, double weight) {
    if (callback) callback(code, weight);
}
