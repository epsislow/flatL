#include "flat_ffi_signature.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlatFfiSignature {
    FlatFfiType result;
    FlatFfiType *args;
    size_t count;
};

static void errset(char *e, size_t n, const char *s) {
    if (e && n) snprintf(e, n, "%s", s);
}
static void skip_ws(const char **p) {
    while (**p && isspace((unsigned char)**p)) ++*p;
}
static int parse_type(const char **p, FlatFfiType *out) {
    static const struct { const char *name; FlatFfiType type; } types[] = {
        {"void", FLAT_FFI_TYPE_VOID}, {"b", FLAT_FFI_TYPE_BOOL},
        {"s16", FLAT_FFI_TYPE_S16}, {"u16", FLAT_FFI_TYPE_U16},
        {"s32", FLAT_FFI_TYPE_S32}, {"u32", FLAT_FFI_TYPE_U32},
        {"s64", FLAT_FFI_TYPE_S64}, {"u64", FLAT_FFI_TYPE_U64},
        {"sX", FLAT_FFI_TYPE_SX}, {"uX", FLAT_FFI_TYPE_UX},
        {"f32", FLAT_FFI_TYPE_F32}, {"f64", FLAT_FFI_TYPE_F64},
        {"ptr", FLAT_FFI_TYPE_PTR}, {"str", FLAT_FFI_TYPE_STR},
        {"cstr", FLAT_FFI_TYPE_CSTR}
    };
    const char *start;
    size_t len, i;
    skip_ws(p); start = *p;
    while (isalnum((unsigned char)**p) || **p == '_') ++*p;
    len = (size_t)(*p - start);
    if (!len) return -1;
    for (i = 0; i < sizeof(types)/sizeof(types[0]); ++i)
        if (strlen(types[i].name) == len && memcmp(start, types[i].name, len) == 0) {
            *out = types[i].type; return 0;
        }
    return -1;
}
int flat_ffi_signature_parse(const char *text, FlatFfiSignature **out,
                             char *error, size_t cap) {
    const char *p = text;
    FlatFfiSignature *s;
    FlatFfiType t;
    size_t allocated = 0;
    if (out) *out = NULL;
    if (!text || !out) { errset(error, cap, "ffi.signature.invalid-argument"); return -1; }
    s = (FlatFfiSignature *)calloc(1, sizeof(*s));
    if (!s) { errset(error, cap, "ffi.out-of-memory"); return -1; }
    if (parse_type(&p, &s->result) != 0) goto syntax;
    skip_ws(&p);
    if (*p++ != '(') goto syntax;
    skip_ws(&p);
    if (*p != ')') {
        for (;;) {
            if (parse_type(&p, &t) != 0 || t == FLAT_FFI_TYPE_VOID) goto syntax;
            if (s->count == allocated) {
                size_t next = allocated ? allocated * 2 : 4;
                FlatFfiType *a;
                if (next < allocated || next > ((size_t)-1)/sizeof(*a)) goto memory;
                a = (FlatFfiType *)realloc(s->args, next * sizeof(*a));
                if (!a) goto memory;
                s->args = a; allocated = next;
            }
            s->args[s->count++] = t;
            skip_ws(&p);
            if (*p == ')') break;
            if (*p++ != ',') goto syntax;
        }
    }
    if (*p++ != ')') goto syntax;
    skip_ws(&p);
    if (*p) goto syntax;
    *out = s;
    return 0;
syntax:
    errset(error, cap, "ffi.signature.invalid-syntax-or-type");
    free(s->args); free(s); return -1;
memory:
    errset(error, cap, "ffi.out-of-memory");
    free(s->args); free(s); return -1;
}
void flat_ffi_signature_destroy(FlatFfiSignature *s) {
    if (s) { free(s->args); free(s); }
}
FlatFfiType flat_ffi_signature_result(const FlatFfiSignature *s) {
    return s ? s->result : FLAT_FFI_TYPE_VOID;
}
size_t flat_ffi_signature_arg_count(const FlatFfiSignature *s) { return s ? s->count : 0; }
int flat_ffi_signature_arg(const FlatFfiSignature *s, size_t i, FlatFfiType *out) {
    if (!s || !out || i >= s->count) return -1;
    *out = s->args[i]; return 0;
}
const char *flat_ffi_type_name(FlatFfiType t) {
    static const char *names[] = {"void", "b", "s16", "u16", "s32", "u32", "s64", "u64", "sX", "uX", "f32", "f64", "ptr", "str", "cstr"};
    return (unsigned)t < sizeof(names)/sizeof(names[0]) ? names[t] : "<invalid>";
}
size_t flat_ffi_type_size(FlatFfiType t) {
    switch (t) {
        case FLAT_FFI_TYPE_VOID: return 0;
        case FLAT_FFI_TYPE_BOOL: return 1;
        case FLAT_FFI_TYPE_S16: case FLAT_FFI_TYPE_U16: return 2;
        case FLAT_FFI_TYPE_S32: case FLAT_FFI_TYPE_U32: case FLAT_FFI_TYPE_F32: return 4;
        case FLAT_FFI_TYPE_S64: case FLAT_FFI_TYPE_U64: case FLAT_FFI_TYPE_F64: return 8;
        case FLAT_FFI_TYPE_SX: return sizeof(intptr_t);
        case FLAT_FFI_TYPE_UX: return sizeof(uintptr_t);
        case FLAT_FFI_TYPE_PTR: case FLAT_FFI_TYPE_STR: case FLAT_FFI_TYPE_CSTR: return sizeof(void *);
        default: return 0;
    }
}
