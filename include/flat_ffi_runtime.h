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
    struct FlatRuntime *owner_runtime; /* non-owning; callback/call leases pin activity */
} FlatFfiRuntime;
int flat_ffi_runtime_init(FlatFfiRuntime *runtime);
int flat_ffi_runtime_init_for_runtime(FlatFfiRuntime *runtime, struct FlatRuntime *owner);
/* Requires the embedding to prevent new API entry and quiesce retained native
   callback producers. Teardown joins ffi.start workers, retires callbacks (and
   releases their activity leases), then frees trampolines, signatures, and the
   library manager. Destroy this runtime before its non-owning FlatRuntime. */
void flat_ffi_runtime_destroy(FlatFfiRuntime *runtime);
int flat_ffi_runtime_signature_add(FlatFfiRuntime *runtime, const char *text, uint64_t *out,
                                   char *error, size_t error_capacity);
const FlatFfiSignature *flat_ffi_runtime_signature_get(FlatFfiRuntime *runtime, uint64_t id);
int flat_ffi_runtime_signature_close(FlatFfiRuntime *runtime, uint64_t id);
/* Callback handles are runtime-owned. Registration against owner_runtime holds
 * an activity lease until retire. Retire closes admission and drains current
 * dispatches while keeping the trampoline allocated as a no-op. The owner may
 * then unregister/stop/join native producers and call close to reclaim it.
 * Direct close remains supported, but requires producers already quiesced. */
int flat_ffi_runtime_callback_add(FlatFfiRuntime *runtime, uint64_t signature_id,
                                  FlatFfiCallbackDispatch dispatch, void *user,
                                  uint64_t *out_id, char *error, size_t error_capacity);
void *flat_ffi_runtime_callback_code(FlatFfiRuntime *runtime, uint64_t callback_id);
int flat_ffi_runtime_callback_retire(FlatFfiRuntime *runtime, uint64_t callback_id);
int flat_ffi_runtime_callback_close(FlatFfiRuntime *runtime, uint64_t callback_id);
/* Create a void callback whose native producer publishes a copied argument list
   into the owner runtime event broker (sourceKind="ffi", eventName="callback"). */
int flat_ffi_runtime_task_callback_add(FlatFfiRuntime *runtime, uint64_t signature_id,
                                       uint64_t *out_id, char *error, size_t error_capacity);
#endif
