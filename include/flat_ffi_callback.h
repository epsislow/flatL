#ifndef FLAT_FFI_CALLBACK_H
#define FLAT_FFI_CALLBACK_H

#include "flat_ffi_signature.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatFfiCallback FlatFfiCallback;

/* The dispatcher receives libffi's argument-value array and writable result
 * storage. It must not retain either pointer after returning. A nonzero return
 * marks the callback as failed; the trampoline leaves a zero result. */
typedef int (*FlatFfiCallbackDispatch)(void *user, void *result, void **arguments);

int flat_ffi_callback_create(const FlatFfiSignature *signature,
                             FlatFfiCallbackDispatch dispatch, void *user,
                             FlatFfiCallback **out, char *error, size_t error_capacity);
void *flat_ffi_callback_code(FlatFfiCallback *callback);
void flat_ffi_callback_destroy(FlatFfiCallback *callback);

#ifdef __cplusplus
}
#endif
#endif
