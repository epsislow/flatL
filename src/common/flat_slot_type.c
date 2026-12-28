#include "flat_list_typed.h"
#include "flat_ascii.h"
#include "flat_number.h"
#include "flat_slot_type.h"
#include "flat_schema.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_unsigned_type(const char *spec, FlatSlotType *out) {
    if (strncmp(spec, "u8", 3) == 0 && spec[2] == '\0') {
        out->kind = FLAT_SLOT_TYPE_U8;
        return 0;
    }
    if (strncmp(spec, "u16", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_U16;
        return 0;
    }
    if (strncmp(spec, "u32", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_U32;
        return 0;
    }
    if (strncmp(spec, "u64", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_U64;
        return 0;
    }
    if (strncmp(spec, "s8", 3) == 0 && spec[2] == '\0') {
        out->kind = FLAT_SLOT_TYPE_S8;
        return 0;
    }
    if (strncmp(spec, "s16", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_S16;
        return 0;
    }
    if (strncmp(spec, "s32", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_S32;
        return 0;
    }
    if (strncmp(spec, "s64", 4) == 0 && spec[3] == '\0') {
        out->kind = FLAT_SLOT_TYPE_S64;
        return 0;
    }
  return -1;
}

static int parse_one_axis(const char **p, uint8_t *mode_out, uint16_t *val_out, char *err,
                          size_t err_sz) {
    const char *s;
    char *endptr;
    unsigned long n;

    if (!p || !*p || **p != '[') {
        return -1;
    }
    s = *p + 1;
    if (*s == ']') {
        *mode_out = FLAT_AXIS_FREE;
        *val_out = 0;
        *p = s + 1;
        return 0;
    }
    if (*s == '=') {
        s++;
        if (!flat_ascii_is_digit((unsigned char)*s)) {
            if (err && err_sz) {
                snprintf(err, err_sz, "type.list.dim.zero");
            }
            return -1;
        }
        n = strtoul(s, &endptr, 10);
        if (endptr == s || n == 0 || n > UINT16_MAX || *endptr != ']') {
            if (err && err_sz) {
                snprintf(err, err_sz, n == 0 ? "type.list.dim.zero" : "invalid list bound");
            }
            return -1;
        }
        *mode_out = FLAT_AXIS_EXACT;
        *val_out = (uint16_t)n;
        *p = endptr + 1;
        return 0;
    }
    if (!flat_ascii_is_digit((unsigned char)*s)) {
        if (err && err_sz) {
            snprintf(err, err_sz, "invalid list bound");
        }
        return -1;
    }
    n = strtoul(s, &endptr, 10);
    if (endptr == s || n == 0 || n > UINT16_MAX || *endptr != ']') {
        if (err && err_sz) {
            snprintf(err, err_sz, n == 0 ? "type.list.dim.zero" : "invalid list bound");
        }
        return -1;
    }
    *mode_out = FLAT_AXIS_CAP;
    *val_out = (uint16_t)n;
    *p = endptr + 1;
    return 0;
}

static int parse_axes_suffix(const char *rest, FlatSlotType *out, char *err, size_t err_sz) {
    const char *p;
    int rank = 0;

    if (!rest || rest[0] != '[') {
        return 0;
    }
    p = rest;
    while (*p == '[') {
        if (rank >= FLAT_LIST_TYPED_MAX_RANK) {
            if (err && err_sz) {
                snprintf(err, err_sz, "type.list.rank.max");
            }
            return -1;
        }
        if (parse_one_axis(&p, &out->axis_mode[rank], &out->axis_val[rank], err, err_sz) != 0) {
            return -1;
        }
        rank++;
    }
    while (*p && flat_ascii_is_space((unsigned char)*p)) {
        p++;
    }
    if (*p != '\0') {
        if (err && err_sz) {
            snprintf(err, err_sz, "invalid list syntax");
        }
        return -1;
    }
    if (rank == 0) {
        return 0;
    }
    out->list_rank = (uint8_t)rank;
    out->list_slot = 1;
    if (rank == 1 && out->axis_mode[0] == FLAT_AXIS_CAP) {
        out->list_max = out->axis_val[0];
    }
    return 0;
}

static int parse_type_spec_core(const char *spec, FlatSlotType *out) {
    if (!spec || !spec[0] || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    if (strcmp(spec, "o") == 0) {
        out->kind = FLAT_SLOT_TYPE_O;
        return 0;
    }
    if (strcmp(spec, "l") == 0) {
        out->kind = FLAT_SLOT_TYPE_L;
        return 0;
    }
    if (strcmp(spec, "b") == 0) {
        out->kind = FLAT_SLOT_TYPE_B;
        return 0;
    }
    if (strcmp(spec, "s") == 0) {
        out->kind = FLAT_SLOT_TYPE_S;
        return 0;
    }
    if (strcmp(spec, "f32") == 0) {
        out->kind = FLAT_SLOT_TYPE_F32;
        return 0;
    }
    if (strcmp(spec, "f64") == 0) {
        out->kind = FLAT_SLOT_TYPE_F64;
        return 0;
    }
    if (strcmp(spec, "t") == 0) {
        out->kind = FLAT_SLOT_TYPE_T;
        out->aux = FLAT_SLOT_TYPE_AUX_T_DEFAULT;
        return 0;
    }
    if (spec[0] == 't' && flat_ascii_is_digit((unsigned char)spec[1])) {
        unsigned long maxn;
        char *endp;

        maxn = strtoul(spec + 1, &endp, 10);
        if (endp == spec + 1 || *endp != '\0' || maxn == 0 || maxn > FLAT_SLOT_TYPE_AUX_T_MAX) {
            return -1;
        }
        out->kind = FLAT_SLOT_TYPE_TN;
        out->aux = (uint16_t)maxn;
        if (out->aux > FLAT_SLOT_TYPE_AUX_T_MAX) {
            return -1;
        }
        return 0;
    }
    return parse_unsigned_type(spec, out);
}

static int parse_type_spec(const char *spec, FlatSlotType *out, char *err, size_t err_sz) {
    char base[64];
    size_t blen;
    const char *bracket;

    if (!spec || !spec[0] || !out) {
        return -1;
    }
    if (spec[0] == '[') {
        flat_slot_type_clear(out);
        out->kind = FLAT_SLOT_TYPE_L;
        return parse_axes_suffix(spec, out, err, err_sz);
    }
    bracket = strchr(spec, '[');
    if (!bracket) {
        return parse_type_spec_core(spec, out);
    }
    blen = (size_t)(bracket - spec);
    if (blen >= sizeof base) {
        return -1;
    }
    memcpy(base, spec, blen);
    base[blen] = '\0';
    if (parse_type_spec_core(base, out) != 0) {
        return -1;
    }
    if (parse_axes_suffix(bracket, out, err, err_sz) != 0) {
        return -1;
    }
    if (strcmp(base, "l") == 0 && out->list_rank == 1) {
        out->list_leaf_sublist = 1;
    }
    return 0;
}

int flat_bind_parse_lhs(const char *lhs, char *name_out, size_t name_sz, FlatSlotType *type_out,
                        int *has_type_out) {
    const char *colon;
    size_t nlen;

    if (!lhs || !name_out || name_sz == 0 || !type_out || !has_type_out) {
        return -1;
    }
    *has_type_out = 0;
    flat_slot_type_clear(type_out);
    while (*lhs && flat_ascii_is_space((unsigned char)*lhs)) {
        lhs++;
    }
    colon = strchr(lhs, ':');
    if (!colon) {
        snprintf(name_out, name_sz, "%s", lhs);
        {
            char *t = name_out + strlen(name_out);
            while (t > name_out && flat_ascii_is_space((unsigned char)t[-1])) {
                *--t = '\0';
            }
        }
        return name_out[0] ? 0 : -1;
    }
    nlen = (size_t)(colon - lhs);
    while (nlen > 0 && flat_ascii_is_space((unsigned char)lhs[nlen - 1])) {
        nlen--;
    }
    if (nlen == 0 || nlen >= name_sz) {
        return -1;
    }
    memcpy(name_out, lhs, nlen);
    name_out[nlen] = '\0';
    {
        const char *spec = colon + 1;
        while (*spec && flat_ascii_is_space((unsigned char)*spec)) {
            spec++;
        }
        if (*spec == '\0') {
            return -1;
        }
        if (flat_slot_type_parse_spec(spec, type_out, NULL, NULL, 0) != 0) {
            return -1;
        }
        *has_type_out = 1;
    }
    return 0;
}

int flat_slot_type_parse_spec(const char *spec, FlatSlotType *out, const FlatSchemaCatalog *cat,
                              char *err, size_t err_sz) {
    char sname[FLAT_SCHEMA_NAME_MAX + 1];
    const char *rest;
    int sid;

    if (!spec || !out) {
        return -1;
    }
    flat_slot_type_clear(out);
    if (spec[0] == '<') {
        const char *p = spec + 1;
        const char *end = strchr(p, '>');
        if (!end) {
            if (err && err_sz) {
                snprintf(err, err_sz, "invalid schema type: %s", spec);
            }
            return -1;
        }
        if ((size_t)(end - p) >= sizeof sname) {
            return -1;
        }
        memcpy(sname, p, (size_t)(end - p));
        sname[end - p] = '\0';
        rest = end + 1;
        if (!cat) {
            if (err && err_sz) {
                snprintf(err, err_sz, "schema type requires catalog: %s", spec);
            }
            return -1;
        }
        sid = flat_schema_find_id(cat, sname);
        if (sid < 0) {
            if (err && err_sz) {
                snprintf(err, err_sz, "type.schema.unknown: %s", sname);
            }
            return -1;
        }
        while (*rest && flat_ascii_is_space((unsigned char)*rest)) {
            rest++;
        }
        if (*rest == '[') {
            if (parse_axes_suffix(rest, out, err, err_sz) != 0) {
                if (err && err_sz && !err[0]) {
                    snprintf(err, err_sz, "invalid schema list type: %s", spec);
                }
                return -1;
            }
        } else if (*rest != '\0') {
            if (err && err_sz) {
                snprintf(err, err_sz, "invalid schema type: %s", spec);
            }
            return -1;
        }
        out->kind = FLAT_SLOT_TYPE_SCHEMA;
        out->schema_id = (uint16_t)sid;
        return 0;
    }
    if (spec[0] == '/') {
        const char *ex = spec + 1;
        while (*ex && flat_ascii_is_space((unsigned char)*ex)) {
            ex++;
        }
        if (*ex == '\0') {
            if (err && err_sz) {
                snprintf(err, err_sz, "invalid dynamic type bind: %s", spec);
            }
            return -1;
        }
        if (strlen(ex) >= sizeof out->dynamic_expr) {
            if (err && err_sz) {
                snprintf(err, err_sz, "invalid dynamic type bind: %s", spec);
            }
            return -1;
        }
        snprintf(out->dynamic_expr, sizeof out->dynamic_expr, "%s", ex);
        out->kind = FLAT_SLOT_TYPE_DYNAMIC;
        return 0;
    }
    if (parse_type_spec(spec, out, err, err_sz) != 0) {
        if (err && err_sz && !err[0]) {
            snprintf(err, err_sz, "invalid type: %s", spec);
        }
        return -1;
    }
    return 0;
}

int flat_bind_validate_t1_lhs(const char *lhs, char *err, size_t err_sz) {
    const char *colon;
    const char *spec;

    if (!lhs) {
        return -1;
    }
    colon = strchr(lhs, ':');
    if (!colon) {
        return 0;
    }
    spec = colon + 1;
    while (*spec && flat_ascii_is_space((unsigned char)*spec)) {
        spec++;
    }
    if (*spec == '/' || *spec == '<') {
        snprintf(err, err_sz, "typed schema/dynamic bind not supported in T1: %s", lhs);
        return -1;
    }
    {
        FlatSlotType ty;
        char name[FLAT_VAR_NAME_MAX + 1];
        int has;

        if (flat_bind_parse_lhs(lhs, name, sizeof name, &ty, &has) != 0 || !has) {
            snprintf(err, err_sz, "invalid typed bind lhs: %s", lhs);
            return -1;
        }
    }
    return 0;
}

int flat_slot_type_equals(const FlatSlotType *a, const FlatSlotType *b) {
    if (!a || !b) {
        return 0;
    }
    if (a->kind != b->kind) {
        return 0;
    }
    if (a->kind == FLAT_SLOT_TYPE_TN || a->kind == FLAT_SLOT_TYPE_T) {
        return a->aux == b->aux;
    }
    if (a->list_rank > 0 || b->list_rank > 0) {
        int i;
        if (a->list_rank != b->list_rank || a->list_slot != b->list_slot ||
            a->list_leaf_sublist != b->list_leaf_sublist) {
            return 0;
        }
        if (a->kind != b->kind) {
            return 0;
        }
        if (a->kind == FLAT_SLOT_TYPE_TN && a->aux != b->aux) {
            return 0;
        }
        if (a->kind == FLAT_SLOT_TYPE_SCHEMA && a->schema_id != b->schema_id) {
            return 0;
        }
        for (i = 0; i < (int)a->list_rank; i++) {
            if (a->axis_mode[i] != b->axis_mode[i] || a->axis_val[i] != b->axis_val[i]) {
                return 0;
            }
        }
        return 1;
    }
    if (a->kind == FLAT_SLOT_TYPE_SCHEMA) {
        return a->schema_id == b->schema_id && a->list_max == b->list_max && a->list_slot == b->list_slot;
    }
    if (a->kind == FLAT_SLOT_TYPE_DYNAMIC) {
        return strcmp(a->dynamic_expr, b->dynamic_expr) == 0;
    }
    return 1;
}

void flat_slot_type_clear(FlatSlotType *t) {
    if (t) {
        memset(t, 0, sizeof *t);
    }
}

static void append_axis_spec(char *out, size_t out_sz, uint8_t mode, uint16_t val) {
    size_t len = strlen(out);
    char piece[24];

    if (mode == FLAT_AXIS_EXACT) {
        snprintf(piece, sizeof piece, "[=%u]", (unsigned)val);
    } else if (mode == FLAT_AXIS_CAP) {
        snprintf(piece, sizeof piece, "[%u]", (unsigned)val);
    } else {
        snprintf(piece, sizeof piece, "[]");
    }
    if (len + strlen(piece) + 1 < out_sz) {
        snprintf(out + len, out_sz - len, "%s", piece);
    }
}

int flat_slot_type_format_spec(const FlatSlotType *t, const FlatSchemaCatalog *cat, char *out,
                               size_t out_sz) {
    const char *scalar = NULL;

    if (!out || out_sz == 0) {
        return -1;
    }
    if (!t || t->kind == FLAT_SLOT_TYPE_NONE) {
        snprintf(out, out_sz, "none");
        return 0;
    }
    if (t->kind == FLAT_SLOT_TYPE_DYNAMIC) {
        snprintf(out, out_sz, "/%s", t->dynamic_expr);
        return 0;
    }
    if (t->kind == FLAT_SLOT_TYPE_SCHEMA) {
        const char *sname = "<?>";
        int i;
        if (cat && t->schema_id < (uint16_t)cat->count) {
            sname = cat->defs[t->schema_id].name;
        }
        snprintf(out, out_sz, "<%s>", sname);
        if (t->list_rank > 0) {
            for (i = 0; i < (int)t->list_rank; i++) {
                append_axis_spec(out, out_sz, t->axis_mode[i], t->axis_val[i]);
            }
        }
        return 0;
    }
    if (t->list_rank > 0 && t->kind == FLAT_SLOT_TYPE_L && t->axis_mode[0] == FLAT_AXIS_FREE &&
        t->list_leaf_sublist == 0) {
        int only_shape = 1;
        int i;
        for (i = 0; i < (int)t->list_rank; i++) {
            if (t->axis_mode[i] != FLAT_AXIS_FREE) {
                only_shape = 0;
                break;
            }
        }
        if (only_shape) {
            out[0] = '\0';
            for (i = 0; i < (int)t->list_rank; i++) {
                append_axis_spec(out, out_sz, FLAT_AXIS_FREE, 0);
            }
            return 0;
        }
    }
    switch (t->kind) {
    case FLAT_SLOT_TYPE_U8:
        scalar = "u8";
        break;
    case FLAT_SLOT_TYPE_U16:
        scalar = "u16";
        break;
    case FLAT_SLOT_TYPE_U32:
        scalar = "u32";
        break;
    case FLAT_SLOT_TYPE_U64:
        scalar = "u64";
        break;
    case FLAT_SLOT_TYPE_S8:
        scalar = "s8";
        break;
    case FLAT_SLOT_TYPE_S16:
        scalar = "s16";
        break;
    case FLAT_SLOT_TYPE_S32:
        scalar = "s32";
        break;
    case FLAT_SLOT_TYPE_S64:
        scalar = "s64";
        break;
    case FLAT_SLOT_TYPE_F32:
        scalar = "f32";
        break;
    case FLAT_SLOT_TYPE_F64:
        scalar = "f64";
        break;
    case FLAT_SLOT_TYPE_B:
        scalar = "b";
        break;
    case FLAT_SLOT_TYPE_T:
        snprintf(out, out_sz, "t%u", (unsigned)FLAT_SLOT_TYPE_AUX_T_DEFAULT);
        return 0;
    case FLAT_SLOT_TYPE_TN:
        snprintf(out, out_sz, "t%u", (unsigned)t->aux);
        return 0;
    case FLAT_SLOT_TYPE_L:
        scalar = "l";
        break;
    case FLAT_SLOT_TYPE_O:
        scalar = "o";
        break;
    case FLAT_SLOT_TYPE_S:
        snprintf(out, out_sz, "s");
        return 0;
    default:
        snprintf(out, out_sz, "none");
        return 0;
    }
    snprintf(out, out_sz, "%s", scalar);
    if (t->list_rank > 0) {
        int i;
        for (i = 0; i < (int)t->list_rank; i++) {
            append_axis_spec(out, out_sz, t->axis_mode[i], t->axis_val[i]);
        }
    }
    return 0;
}

static size_t value_string_bytes(const FlatValue *val, const FlatStringPool *pool,
                                 const uint8_t **out_ptr) {
    if (!val) {
        return 0;
    }
    if (val->tag == VAL_STR_INLINE) {
        if (out_ptr) {
            *out_ptr = (const uint8_t *)val->u.ins.bytes;
        }
        return val->u.ins.len;
    }
    if (val->tag == VAL_STR_REF && pool) {
        size_t len = 0;
        const uint8_t *p = flat_pool_read(pool, val->u.ref_id, &len);
        if (out_ptr) {
            *out_ptr = p;
        }
        return p ? len : 0;
    }
    return 0;
}

int flat_slot_type_is_numeric(const FlatSlotType *t) {
    if (!t) {
        return 0;
    }
    switch (t->kind) {
    case FLAT_SLOT_TYPE_U8:
    case FLAT_SLOT_TYPE_U16:
    case FLAT_SLOT_TYPE_U32:
    case FLAT_SLOT_TYPE_U64:
    case FLAT_SLOT_TYPE_S8:
    case FLAT_SLOT_TYPE_S16:
    case FLAT_SLOT_TYPE_S32:
    case FLAT_SLOT_TYPE_S64:
    case FLAT_SLOT_TYPE_F32:
    case FLAT_SLOT_TYPE_F64:
        return 1;
    default:
        return 0;
    }
}

int flat_slot_type_is_scalar(const FlatSlotType *t) {
    if (!t) {
        return 0;
    }
    switch (t->kind) {
    case FLAT_SLOT_TYPE_U8:
    case FLAT_SLOT_TYPE_U16:
    case FLAT_SLOT_TYPE_U32:
    case FLAT_SLOT_TYPE_U64:
    case FLAT_SLOT_TYPE_S8:
    case FLAT_SLOT_TYPE_S16:
    case FLAT_SLOT_TYPE_S32:
    case FLAT_SLOT_TYPE_S64:
    case FLAT_SLOT_TYPE_F32:
    case FLAT_SLOT_TYPE_F64:
    case FLAT_SLOT_TYPE_B:
    case FLAT_SLOT_TYPE_T:
    case FLAT_SLOT_TYPE_TN:
    case FLAT_SLOT_TYPE_S:
        return 1;
    default:
        return 0;
    }
}

int flat_slot_type_check_value(const FlatSlotType *contract, const FlatValue *val,
                               FlatStringPool *pool, FlatCollectionPool *coll,
                               const FlatSchemaCatalog *schemas, FlatValue *inout_val,
                               char *panic, size_t panic_sz) {
    size_t slen;
    FlatSchemaField list_field;

    if (!contract || contract->kind == FLAT_SLOT_TYPE_NONE) {
        return 0;
    }
    if (contract->list_rank > 0) {
        return flat_list_typed_check_value(contract, val, pool, coll, schemas, inout_val, panic,
                                         panic_sz);
    }
    if (contract->list_slot && contract->kind == FLAT_SLOT_TYPE_SCHEMA && schemas) {
        memset(&list_field, 0, sizeof list_field);
        list_field.flags = FLAT_SCH_FIELD_LIST;
        list_field.slot.kind = FLAT_SLOT_TYPE_SCHEMA;
        list_field.slot.schema_id = contract->schema_id;
        list_field.slot.list_max = contract->list_max;
        list_field.slot.list_rank = contract->list_max > 0 ? 1 : 0;
        if (contract->list_max > 0) {
            list_field.slot.list_rank = 1;
            list_field.slot.list_slot = 1;
            list_field.slot.axis_mode[0] = FLAT_AXIS_CAP;
            list_field.slot.axis_val[0] = contract->list_max;
        }
        return flat_schema_check_field_value(&list_field, val, pool, coll, schemas, inout_val,
                                             panic, panic_sz);
    }
    if (contract->kind == FLAT_SLOT_TYPE_DYNAMIC) {
        snprintf(panic, panic_sz, "type.assign.incompatible");
        return -1;
    }
    if (!val) {
        snprintf(panic, panic_sz, "type.assign.incompatible");
        return -1;
    }
    switch (contract->kind) {
    case FLAT_SLOT_TYPE_B:
        if (val->tag != VAL_BOOL) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return 0;
    case FLAT_SLOT_TYPE_L:
        if (val->tag == VAL_NULL) {
            return 0;
        }
        if (val->tag != VAL_LIST) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return 0;
    case FLAT_SLOT_TYPE_O:
        if (val->tag != VAL_OBJECT) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return 0;
    case FLAT_SLOT_TYPE_SCHEMA:
        if (!schemas || !coll || !inout_val) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        *inout_val = *val;
        return flat_schema_bind_value((const FlatSchemaCatalog *)schemas, contract->schema_id,
                                      inout_val, pool, coll, panic, panic_sz);
    case FLAT_SLOT_TYPE_F32:
    case FLAT_SLOT_TYPE_F64:
        if (val->tag != VAL_NUMBER || !inout_val) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return flat_number_coerce_for_slot(val, contract->kind, inout_val, panic, panic_sz);
    case FLAT_SLOT_TYPE_S:
        if (val->tag != VAL_STR_INLINE && val->tag != VAL_STR_REF) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return 0;
    case FLAT_SLOT_TYPE_T:
    case FLAT_SLOT_TYPE_TN:
        slen = value_string_bytes(val, pool, NULL);
        if (val->tag != VAL_STR_INLINE && val->tag != VAL_STR_REF) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        if (slen > (size_t)contract->aux) {
            snprintf(panic, panic_sz, "type.assign.string.len");
            return -1;
        }
        return 0;
    case FLAT_SLOT_TYPE_U8:
    case FLAT_SLOT_TYPE_U16:
    case FLAT_SLOT_TYPE_U32:
    case FLAT_SLOT_TYPE_U64:
    case FLAT_SLOT_TYPE_S8:
    case FLAT_SLOT_TYPE_S16:
    case FLAT_SLOT_TYPE_S32:
    case FLAT_SLOT_TYPE_S64:
        if (val->tag != VAL_NUMBER || !inout_val) {
            snprintf(panic, panic_sz, "type.assign.incompatible");
            return -1;
        }
        return flat_number_coerce_for_slot(val, contract->kind, inout_val, panic, panic_sz);
    default:
        snprintf(panic, panic_sz, "type.assign.incompatible");
        return -1;
    }
}
