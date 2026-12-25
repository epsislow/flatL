#ifndef FLAT_FFI_RUNTIME_H
#define FLAT_FFI_RUNTIME_H
#include "flat_ffi_call.h"
#include "flat_ffi_callback.h"
#include <stdint.h>
typedef struct FlatFfiSignatureEntry FlatFfiSignatureEntry;
typedef struct FlatFfiCallbackEntry FlatFfiCallbackEntry;
struct FlatRuntime;
typedef struct FlatFfiRuntime {
    FlatFfiLibraryManager *libraries;
    FlatFfiCallManager *calls;
    FlatFfiSignatureEntry *signatures;
    FlatFfiCallbackEntry *callbacks;
    uint64_t next_signature;
    uint64_t next_callback;
    struct FlatRuntime *owner_runtime; /* non-owning; activity hooks require owner lifetime */
} FlatFfiRuntime;
int flat_ffi_runtime_init(FlatFfiRuntime *runtime);
int flat_ffi_runtime_init_for_runtime(FlatFfiRuntime *runtime, struct FlatRuntime *owner);
/* Requires the embedding to prevent new API entry. Teardown joins native call
   workers before freeing callback trampolines, then releases signatures and
   the library manager. */
void flat_ffi_runtime_destroy(FlatFfiRuntime *runtime);
int flat_ffi_runtime_signature_add(FlatFfiRuntime *runtime, const char *text, uint64_t *out,
                                   char *error, size_t error_capacity);
const FlatFfiSignature *flat_ffi_runtime_signature_get(FlatFfiRuntime *runtime, uint64_t id);
int flat_ffi_runtime_signature_close(FlatFfiRuntime *runtime, uint64_t id);
/* Callback handles are runtime-owned. Close drains dispatches already admitted,
 * but the caller must stop new native entries through the code pointer first. */
int flat_ffi_runtime_callback_add(FlatFfiRuntime *runtime, uint64_t signature_id,
                                  FlatFfiCallbackDispatch dispatch, void *user,
                                  uint64_t *out_id, char *error, size_t error_capacity);
void *flat_ffi_runtime_callback_code(FlatFfiRuntime *runtime, uint64_t callback_id);
int flat_ffi_runtime_callback_close(FlatFfiRuntime *runtime, uint64_t callback_id);
/* Create a void callback whose native producer publishes a copied argument list
   into the owner runtime event broker (sourceKind="ffi", eventName="callback"). */
int flat_ffi_runtime_task_callback_add(FlatFfiRuntime *runtime, uint64_t signature_id,
                                       uint64_t *out_id, char *error, size_t error_capacity);
#endif
