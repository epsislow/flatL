#ifndef FLAT_FFI_CALL_H
#define FLAT_FFI_CALL_H

#include <stddef.h>
#include <stdint.h>
#include "flat_ffi_library.h"
#include "flat_ffi_signature.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t FlatFfiCallHandle;
typedef struct FlatFfiCallManager FlatFfiCallManager;
typedef int (*FlatFfiActivityAcquire)(void *context, uint64_t *out_id);
typedef void (*FlatFfiActivityRelease)(void *context, uint64_t id);

typedef union FlatFfiValue {
    uint8_t b;
    int16_t s16; uint16_t u16;
    int32_t s32; uint32_t u32;
    int64_t s64; uint64_t u64;
    intptr_t sX; uintptr_t uX;
    float f32; double f64;
    void *ptr;
    struct { const char *data; size_t length; } str;
    const char *cstr;
} FlatFfiValue;

#define FLAT_FFI_CALL_OK 0
#define FLAT_FFI_CALL_ERROR (-1)

FlatFfiCallManager *flat_ffi_call_manager_create(FlatFfiLibraryManager *libraries);
/* Optional owner-runtime activity hooks. A lease is acquired before the worker
   starts and released by that worker only after the native function returns. */
int flat_ffi_call_manager_set_activity_hooks(FlatFfiCallManager *manager,
        FlatFfiActivityAcquire acquire, FlatFfiActivityRelease release, void *context);
/* Stops publishing remaining handles, drains already-entered wait/result
   operations, waits for active workers, and releases remaining calls. The
   caller must prevent new API entry and concurrent start/close while destroying
   the manager. Operations that already acquired a call reference are drained. */
void flat_ffi_call_manager_destroy(FlatFfiCallManager *manager);

/* Starts one asynchronous native call. Arguments are copied into call-owned
   storage. `str` is passed as one pointer argument (length is not appended);
   `cstr` is copied and NUL-terminated for the duration of the call. */
int flat_ffi_call_start(FlatFfiCallManager *manager,
                        FlatFfiSymbolHandle symbol,
                        const FlatFfiSignature *signature,
                        const FlatFfiValue *arguments,
                        size_t argument_count,
                        FlatFfiCallHandle *out_call,
                        char *error, size_t error_capacity);

/* Blocks until complete. Repeated calls return the same stored result. */
int flat_ffi_call_wait(FlatFfiCallManager *manager, FlatFfiCallHandle call,
                       FlatFfiValue *out_result,
                       char *error, size_t error_capacity);
/* Wait and retrieve the result type under one retained call-handle reference. */
int flat_ffi_call_wait_typed(FlatFfiCallManager *manager, FlatFfiCallHandle call,
                             FlatFfiValue *out_result, FlatFfiType *out_type,
                             char *error, size_t error_capacity);
/* Removes the public handle, waits for completion, joins the worker and frees it. */
int flat_ffi_call_close(FlatFfiCallManager *manager, FlatFfiCallHandle call,
                        char *error, size_t error_capacity);
int flat_ffi_call_result_type(FlatFfiCallManager *manager, FlatFfiCallHandle call,
                              FlatFfiType *out_type, char *error, size_t error_capacity);

#ifdef __cplusplus
}
#endif
#endif
