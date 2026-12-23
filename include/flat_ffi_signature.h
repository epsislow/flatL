#ifndef FLAT_FFI_SIGNATURE_H
#define FLAT_FFI_SIGNATURE_H

#include <stddef.h>
#include "flat_ffi_library.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatFfiSignature FlatFfiSignature;

typedef enum FlatFfiType {
    FLAT_FFI_TYPE_VOID = 0,
    FLAT_FFI_TYPE_BOOL,
    FLAT_FFI_TYPE_S16, FLAT_FFI_TYPE_U16,
    FLAT_FFI_TYPE_S32, FLAT_FFI_TYPE_U32,
    FLAT_FFI_TYPE_S64, FLAT_FFI_TYPE_U64,
    FLAT_FFI_TYPE_SX, FLAT_FFI_TYPE_UX,
    FLAT_FFI_TYPE_F32, FLAT_FFI_TYPE_F64,
    FLAT_FFI_TYPE_PTR,
    FLAT_FFI_TYPE_STR,
    FLAT_FFI_TYPE_CSTR
} FlatFfiType;

/* Grammar: result-type '(' [ argument-type (',' argument-type)* ] ')'.
   Whitespace is ignored around tokens. ABI is the platform's default C ABI. */
int flat_ffi_signature_parse(const char *text, FlatFfiSignature **out,
                             char *error, size_t error_capacity);
void flat_ffi_signature_destroy(FlatFfiSignature *signature);
FlatFfiType flat_ffi_signature_result(const FlatFfiSignature *signature);
size_t flat_ffi_signature_arg_count(const FlatFfiSignature *signature);
int flat_ffi_signature_arg(const FlatFfiSignature *signature, size_t index,
                           FlatFfiType *out_type);
const char *flat_ffi_type_name(FlatFfiType type);
size_t flat_ffi_type_size(FlatFfiType type);

#ifdef __cplusplus
}
#endif
#endif
