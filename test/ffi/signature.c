#include "flat_ffi_signature.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    FlatFfiSignature *s = NULL;
    FlatFfiType t;
    char e[128] = {0};
    assert(flat_ffi_signature_parse(" i32 ( i32, f64, ptr, cstr ) ", &s, e, sizeof(e)) == 0);
    assert(flat_ffi_signature_result(s) == FLAT_FFI_TYPE_I32);
    assert(flat_ffi_signature_arg_count(s) == 4);
    assert(flat_ffi_signature_arg(s, 0, &t) == 0 && t == FLAT_FFI_TYPE_I32);
    assert(flat_ffi_signature_arg(s, 1, &t) == 0 && t == FLAT_FFI_TYPE_F64);
    assert(flat_ffi_signature_arg(s, 2, &t) == 0 && t == FLAT_FFI_TYPE_PTR);
    assert(flat_ffi_signature_arg(s, 3, &t) == 0 && t == FLAT_FFI_TYPE_CSTR);
    assert(flat_ffi_signature_arg(s, 4, &t) != 0);
    flat_ffi_signature_destroy(s); s = NULL;
    assert(flat_ffi_signature_parse("void()", &s, e, sizeof(e)) == 0);
    assert(flat_ffi_signature_result(s) == FLAT_FFI_TYPE_VOID && flat_ffi_signature_arg_count(s) == 0);
    flat_ffi_signature_destroy(s); s = NULL;
    assert(flat_ffi_signature_parse("i32(void)", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("i32(i32,)", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("i32(i32) trailing", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("unknown()", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(strcmp(flat_ffi_type_name(FLAT_FFI_TYPE_CSTR), "cstr") == 0);
    assert(flat_ffi_type_size(FLAT_FFI_TYPE_PTR) == sizeof(void *));
    puts("ffi signature: OK");
    return 0;
}
