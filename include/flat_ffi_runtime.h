#ifndef FLAT_FFI_RUNTIME_H
#define FLAT_FFI_RUNTIME_H
#include "flat_ffi_call.h"
#include <stdint.h>
typedef struct FlatFfiSignatureEntry FlatFfiSignatureEntry;
typedef struct FlatFfiRuntime {
    FlatFfiLibraryManager *libraries;
    FlatFfiCallManager *calls;
    FlatFfiSignatureEntry *signatures;
    uint64_t next_signature;
} FlatFfiRuntime;
int flat_ffi_runtime_init(FlatFfiRuntime *runtime);
void flat_ffi_runtime_destroy(FlatFfiRuntime *runtime);
int flat_ffi_runtime_signature_add(FlatFfiRuntime *runtime, const char *text, uint64_t *out,
                                   char *error, size_t error_capacity);
const FlatFfiSignature *flat_ffi_runtime_signature_get(FlatFfiRuntime *runtime, uint64_t id);
int flat_ffi_runtime_signature_close(FlatFfiRuntime *runtime, uint64_t id);
#endif
