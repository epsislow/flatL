#include "flat_ffi_signature.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    FlatFfiSignature *s = NULL;
    FlatFfiType t;
    char e[128] = {0};
    assert(flat_ffi_signature_parse(" b ( str, cstr, s16, u16, s32, u32, s64, u64, sX, uX, f32, f64, ptr ) ", &s, e, sizeof(e)) == 0);
    assert(flat_ffi_signature_result(s) == FLAT_FFI_TYPE_BOOL);
    assert(flat_ffi_signature_arg_count(s) == 13);
    assert(flat_ffi_signature_arg(s, 0, &t) == 0 && t == FLAT_FFI_TYPE_STR);
    assert(flat_ffi_signature_arg(s, 1, &t) == 0 && t == FLAT_FFI_TYPE_CSTR);
    assert(flat_ffi_signature_arg(s, 8, &t) == 0 && t == FLAT_FFI_TYPE_SX);
    assert(flat_ffi_signature_arg(s, 9, &t) == 0 && t == FLAT_FFI_TYPE_UX);
    assert(flat_ffi_signature_arg(s, 13, &t) != 0);
    assert(flat_ffi_type_size(FLAT_FFI_TYPE_SX) == sizeof(intptr_t));
    assert(flat_ffi_type_size(FLAT_FFI_TYPE_UX) == sizeof(uintptr_t));
    assert(strcmp(flat_ffi_type_name(FLAT_FFI_TYPE_BOOL), "b") == 0);
    assert(strcmp(flat_ffi_type_name(FLAT_FFI_TYPE_STR), "str") == 0);
    flat_ffi_signature_destroy(s); s = NULL;
    assert(flat_ffi_signature_parse("void()", &s, e, sizeof(e)) == 0);
    assert(flat_ffi_signature_result(s) == FLAT_FFI_TYPE_VOID && flat_ffi_signature_arg_count(s) == 0);
    flat_ffi_signature_destroy(s); s = NULL;
    assert(flat_ffi_signature_parse("s32(void)", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("s32(s32,)", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("s32(s32) trailing", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("unknown()", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("bool()", &s, e, sizeof(e)) != 0 && s == NULL);
    assert(flat_ffi_signature_parse("i32()", &s, e, sizeof(e)) != 0 && s == NULL);
    puts("ffi signature: OK");
    return 0;
}
