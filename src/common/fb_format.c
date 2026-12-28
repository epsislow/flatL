#include "fb_format.h"
#include "fb_v7_code.h"
#include "flat.h"
#include "flat_value.h"
#include "flat_schema.h"
#include "flat_slot_type.h"
#include "flat_native.h"
#include "flat_runtime_limits.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int check_magic(const uint8_t *data, size_t size) {
    if (size < FLAT_FB_MAGIC_SIZE) {
        return -1;
    }
    return memcmp(data, FLAT_MAGIC, FLAT_FB_MAGIC_SIZE) != 0 ? -1 : 0;
}

static int write_bytes(FILE *f, const void *p, size_t n) {
    return fwrite(p, 1, n, f) == n ? 0 : -1;
}

size_t flat_fb_native_section_size(int decl_count, const FlatOptionalNativeDecl *decls) {
    size_t n = 2 + 4;
    int i;
    if (decl_count <= 0 || !decls) {
        return 0;
    }
    for (i = 0; i < decl_count; i++) {
        size_t ml = strlen(decls[i].module);
        size_t al = strlen(decls[i].alias);
        if (ml == 0 || ml > 255 || al > 255) {
            return 0;
        }
        n += 2 + ml + al;
    }
    return n;
}


size_t flat_fb_block_params_section_size(uint16_t count, const FlatFbBlockParams *params) {
    size_t n = 6;
    uint16_t i;
    if (!params || count == 0) return 0;
    for (i = 0; i < count; i++) {
        int j;
        if (params[i].param_count > FGIR_MAX_PARAMS) return 0;
        n += 1;
        for (j = 0; j < params[i].param_count; j++) {
            size_t len = strlen(params[i].params[j]);
            if (len == 0 || len > FLAT_VAR_NAME_MAX) return 0;
            n += 1 + len;
        }
    }
    return n;
}

int flat_fb_write_block_params_section(FILE *f, uint16_t count,
                                       const FlatFbBlockParams *params) {
    uint32_t magic = FLAT_FB_BPAR_MAGIC;
    uint16_t i;
    if (!f || !params || count == 0 || write_bytes(f, &magic, 4) != 0 ||
        write_bytes(f, &count, 2) != 0) return -1;
    for (i = 0; i < count; i++) {
        int j;
        uint8_t pc = params[i].param_count;
        if (pc > FGIR_MAX_PARAMS || write_bytes(f, &pc, 1) != 0) return -1;
        for (j = 0; j < pc; j++) {
            size_t len = strlen(params[i].params[j]);
            uint8_t ulen;
            if (len == 0 || len > FLAT_VAR_NAME_MAX) return -1;
            ulen = (uint8_t)len;
            if (write_bytes(f, &ulen, 1) != 0 ||
                write_bytes(f, params[i].params[j], len) != 0) return -1;
        }
    }
    return 0;
}

int flat_fb_parse_block_params_section(const uint8_t *sec, size_t sec_len, uint16_t expect_count,
                                       FlatFbBlockParams **out_params) {
    FlatFbBlockParams *params;
    size_t pos = 6;
    uint16_t count;
    uint16_t i;
    if (!sec || !out_params || sec_len < 6) return -1;
    *out_params = NULL;
    if (read_u32_le(sec) != FLAT_FB_BPAR_MAGIC) return -1;
    count = read_u16_le(sec + 4);
    if (count != expect_count) return -1;
    params = calloc(count, sizeof *params);
    if (!params) return -1;
    for (i = 0; i < count; i++) {
        uint8_t pc;
        int j;
        if (pos >= sec_len) goto fail;
        pc = sec[pos++];
        if (pc > FGIR_MAX_PARAMS) goto fail;
        params[i].param_count = pc;
        for (j = 0; j < pc; j++) {
            uint8_t len;
            if (pos >= sec_len) goto fail;
            len = sec[pos++];
            if (len == 0 || len > FLAT_VAR_NAME_MAX || pos + len > sec_len) goto fail;
            memcpy(params[i].params[j], sec + pos, len);
            params[i].params[j][len] = '\0';
            {
                char parsed_name[FLAT_VAR_NAME_MAX + 1];
                FlatSlotType parsed_type;
                int has_type = 0;
                int k;
                if (flat_bind_parse_lhs(params[i].params[j], parsed_name,
                                        sizeof parsed_name, &parsed_type, &has_type) != 0 ||
                    has_type || strcmp(parsed_name, params[i].params[j]) != 0 ||
                    strcmp(parsed_name, "null") == 0 || strcmp(parsed_name, "true") == 0 ||
                    strcmp(parsed_name, "false") == 0) goto fail;
                for (k = 0; k < j; k++) {
                    if (strcmp(params[i].params[k], parsed_name) == 0) goto fail;
                }
            }
            pos += len;
        }
    }
    if (pos != sec_len) goto fail;
    *out_params = params;
    return 0;
fail:
    free(params);
    return -1;
}

size_t flat_fb_label_section_size(uint16_t count) {
    return 4u + 2u + (size_t)count * 2u; /* magic + count; per label u16 len + bytes added separately */
}

int flat_fb_write_label_section(FILE *f, uint16_t count, const char labels[][FGIR_MAX_LABEL]) {
    uint32_t magic = FLAT_FB_LABEL_MAGIC;
    uint16_t i;

    if (!f || count == 0) {
        return -1;
    }
    if (write_bytes(f, &magic, 4) != 0 || write_bytes(f, &count, 2) != 0) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        size_t len = strlen(labels[i]);
        uint16_t ulen;
        if (len == 0 || len >= FGIR_MAX_LABEL) {
            return -1;
        }
        ulen = (uint16_t)len;
        if (write_bytes(f, &ulen, 2) != 0 || write_bytes(f, labels[i], len) != 0) {
            return -1;
        }
    }
    return 0;
}

static int parse_label_section(const uint8_t *sec, size_t sec_len, uint16_t expect_count,
                               char (*out_labels)[FGIR_MAX_LABEL]) {
    uint32_t magic;
    uint16_t count;
    size_t pos = 0;
    int i;

    if (!sec || sec_len < 6 || !out_labels) {
        return -1;
    }
    magic = read_u32_le(sec);
    if (magic != FLAT_FB_LABEL_MAGIC) {
        return -1;
    }
    count = read_u16_le(sec + 4);
    if (count != expect_count) {
        return -1;
    }
    pos = 6;
    for (i = 0; i < (int)count; i++) {
        uint16_t ulen;
        if (pos + 2 > sec_len) {
            return -1;
        }
        ulen = read_u16_le(sec + pos);
        pos += 2;
        if (ulen == 0 || ulen >= FGIR_MAX_LABEL || pos + ulen > sec_len) {
            return -1;
        }
        memcpy(out_labels[i], sec + pos, ulen);
        out_labels[i][ulen] = '\0';
        pos += ulen;
    }
    return pos == sec_len ? 0 : -1;
}

int flat_fb_write_native_section(FILE *f, int decl_count, const FlatOptionalNativeDecl *decls) {
    uint16_t count;
    uint32_t tail_magic = FLAT_FB_TAIL_MAGIC;
    int i;

    if (decl_count <= 0 || !decls || !f) {
        return -1;
    }
    count = (uint16_t)decl_count;
    if (write_bytes(f, &count, 2) != 0) {
        return -1;
    }
    for (i = 0; i < decl_count; i++) {
        uint8_t ml = (uint8_t)strlen(decls[i].module);
        uint8_t al = (uint8_t)strlen(decls[i].alias);
        if (write_bytes(f, &ml, 1) != 0 || write_bytes(f, decls[i].module, ml) != 0 ||
            write_bytes(f, &al, 1) != 0 ||
            (al > 0 && write_bytes(f, decls[i].alias, al) != 0)) {
            return -1;
        }
    }
    if (write_bytes(f, &tail_magic, 4) != 0) {
        return -1;
    }
    return 0;
}

int flat_fb_parse_native_section(const uint8_t *sec, size_t sec_len,
                                 FlatOptionalNativeDecl *out, int out_max, int *out_count) {
    size_t pos = 0;
    uint16_t count;
    int i;

    if (!out || !out_count) {
        return -1;
    }
    *out_count = 0;
    if (!sec || sec_len < 6) {
        return -1;
    }
    if (read_u32_le(sec + sec_len - 4) != FLAT_FB_TAIL_MAGIC) {
        return -1;
    }
    count = read_u16_le(sec);
    pos = 2;
    if (count > (uint16_t)out_max) {
        return -1;
    }
    for (i = 0; i < (int)count; i++) {
        uint8_t ml;
        uint8_t al;
        if (pos + 2 > sec_len - 4) {
            return -1;
        }
        ml = sec[pos++];
        if (pos + ml + 1 > sec_len - 4) {
            return -1;
        }
        if (ml >= FGIR_NATIVE_MODULE_LEN) {
            return -1;
        }
        memcpy(out[i].module, sec + pos, ml);
        out[i].module[ml] = '\0';
        pos += ml;
        al = sec[pos++];
        if (pos + al > sec_len - 4) {
            return -1;
        }
        if (al >= FGIR_NATIVE_ALIAS_LEN) {
            return -1;
        }
        if (al > 0) {
            memcpy(out[i].alias, sec + pos, al);
            out[i].alias[al] = '\0';
            pos += al;
        } else {
            out[i].alias[0] = '\0';
        }
    }
    if (pos + 4 != sec_len) {
        return -1;
    }
    *out_count = (int)count;
    return 0;
}

size_t flat_fb_fnun_section_size(int unit_count, const FlatFbNativeUnit *units,
                                 uint16_t block_count) {
    size_t n = 4 + 2;
    int ui;

    if (unit_count <= 0 || !units || block_count == 0) {
        return 0;
    }
    for (ui = 0; ui < unit_count; ui++) {
        int di;
        n += 1;
        for (di = 0; di < units[ui].decl_count; di++) {
            n += 2 + strlen(units[ui].decls[di].module) + strlen(units[ui].decls[di].alias);
        }
    }
    n += 2 + (size_t)block_count;
    return n;
}

int flat_fb_write_fnun_section(FILE *f, int unit_count, const FlatFbNativeUnit *units,
                               uint16_t block_count, const uint8_t *block_unit) {
    uint32_t magic = FLAT_FB_FNUN_MAGIC;
    uint16_t uc = (uint16_t)unit_count;
    int ui;

    if (!f || unit_count <= 0 || !units || block_count == 0 || !block_unit) {
        return -1;
    }
    if (write_bytes(f, &magic, 4) != 0 || write_bytes(f, &uc, 2) != 0) {
        return -1;
    }
    for (ui = 0; ui < unit_count; ui++) {
        uint8_t dc = (uint8_t)units[ui].decl_count;
        int di;
        if (write_bytes(f, &dc, 1) != 0) {
            return -1;
        }
        for (di = 0; di < units[ui].decl_count; di++) {
            uint8_t ml = (uint8_t)strlen(units[ui].decls[di].module);
            uint8_t al = (uint8_t)strlen(units[ui].decls[di].alias);
            if (ml == 0 || write_bytes(f, &ml, 1) != 0 ||
                write_bytes(f, units[ui].decls[di].module, ml) != 0 ||
                write_bytes(f, &al, 1) != 0 ||
                (al > 0 && write_bytes(f, units[ui].decls[di].alias, al) != 0)) {
                return -1;
            }
        }
    }
    if (write_bytes(f, &block_count, 2) != 0) {
        return -1;
    }
    {
        size_t i;
        for (i = 0; i < (size_t)block_count; i++) {
            if (write_bytes(f, &block_unit[i], 1) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

static int parse_ffun_section(const uint8_t *sec, size_t sec_len, int format_version,
                               FlatFbFunctionEntry **out_funs, uint16_t *out_count) {
    size_t pos = 0;
    uint32_t magic;
    uint16_t count;
    FlatFbFunctionEntry *funs = NULL;
    int i;

    if (!sec || !out_funs || !out_count) {
        return -1;
    }
    *out_funs = NULL;
    *out_count = 0;
    if (sec_len < 6) {
        return -1;
    }
    magic = read_u32_le(sec);
    if (magic != FLAT_FB_FFUN_MAGIC) {
        return -1;
    }
    count = read_u16_le(sec + 4);
    pos = 6;
    if (count == 0) {
        return pos == sec_len ? 0 : -1;
    }
    funs = calloc(count, sizeof(FlatFbFunctionEntry));
    if (!funs) {
        return -1;
    }
    for (i = 0; i < (int)count; i++) {
        uint16_t nl;
        uint16_t rl;
        if (pos + 2 > sec_len) {
            goto fail;
        }
        nl = read_u16_le(sec + pos);
        pos += 2;
        if (nl == 0 || nl >= sizeof funs[i].name || pos + nl + 4 + 4 + 1 + 2 > sec_len) {
            goto fail;
        }
        memcpy(funs[i].name, sec + pos, nl);
        funs[i].name[nl] = '\0';
        pos += nl;
        funs[i].impl_block_id = read_u32_le(sec + pos);
        pos += 4;
        funs[i].executor_block_id = read_u32_le(sec + pos);
        pos += 4;
        funs[i].param_count = sec[pos];
        pos += 1;
        if (format_version >= 10) {
            uint8_t rc;
            int ri;
            if (pos + 1 > sec_len) {
                goto fail;
            }
            rc = sec[pos++];
            if (rc == 0 || rc > FGIR_MAX_FUNC_RETURNS) {
                goto fail;
            }
            funs[i].return_count = rc;
            for (ri = 0; ri < (int)rc; ri++) {
                uint16_t rnl;
                if (pos + 2 > sec_len) {
                    goto fail;
                }
                rnl = read_u16_le(sec + pos);
                pos += 2;
                if (rnl == 0 || rnl >= sizeof funs[i].return_names[ri] || pos + rnl > sec_len) {
                    goto fail;
                }
                memcpy(funs[i].return_names[ri], sec + pos, rnl);
                funs[i].return_names[ri][rnl] = '\0';
                pos += rnl;
            }
            if (pos + 4 > sec_len) {
                goto fail;
            }
            funs[i].func_vcx_slots = read_u32_le(sec + pos);
            pos += 4;
            {
                int pi;
                for (pi = 0; pi < (int)funs[i].param_count; pi++) {
                    uint16_t tl;
                    if (pos + 2 > sec_len) {
                        goto fail;
                    }
                    tl = read_u16_le(sec + pos);
                    pos += 2;
                    funs[i].param_has_type[pi] = 0;
                    funs[i].param_type_spec[pi][0] = '\0';
                    if (tl > 0) {
                        if (tl >= sizeof funs[i].param_type_spec[pi] || pos + tl > sec_len) {
                            goto fail;
                        }
                        memcpy(funs[i].param_type_spec[pi], sec + pos, tl);
                        funs[i].param_type_spec[pi][tl] = '\0';
                        funs[i].param_has_type[pi] = 1;
                        pos += tl;
                    }
                }
            }
            for (ri = 0; ri < (int)rc; ri++) {
                uint16_t rtl;
                if (pos + 2 > sec_len) {
                    goto fail;
                }
                rtl = read_u16_le(sec + pos);
                pos += 2;
                funs[i].return_has_type_arr[ri] = 0;
                funs[i].return_type_spec_arr[ri][0] = '\0';
                if (rtl > 0) {
                    if (rtl >= sizeof funs[i].return_type_spec_arr[ri] || pos + rtl > sec_len) {
                        goto fail;
                    }
                    memcpy(funs[i].return_type_spec_arr[ri], sec + pos, rtl);
                    funs[i].return_type_spec_arr[ri][rtl] = '\0';
                    funs[i].return_has_type_arr[ri] = 1;
                    pos += rtl;
                }
            }
            snprintf(funs[i].return_name, sizeof funs[i].return_name, "%s", funs[i].return_names[0]);
            funs[i].return_has_type = funs[i].return_has_type_arr[0];
            snprintf(funs[i].return_type_spec, sizeof funs[i].return_type_spec, "%s",
                     funs[i].return_type_spec_arr[0]);
            if (format_version >= 12) {
                uint16_t tgl;
                if (pos + 1 > sec_len) {
                    goto fail;
                }
                funs[i].def_tag_has_section = sec[pos++];
                if (pos + 2 > sec_len) {
                    goto fail;
                }
                tgl = read_u16_le(sec + pos);
                pos += 2;
                funs[i].def_tag_canonical[0] = '\0';
                if (tgl > 0) {
                    if (tgl >= sizeof funs[i].def_tag_canonical || pos + tgl > sec_len) {
                        goto fail;
                    }
                    memcpy(funs[i].def_tag_canonical, sec + pos, tgl);
                    funs[i].def_tag_canonical[tgl] = '\0';
                    pos += tgl;
                }
            }
        } else {
            if (pos + 2 > sec_len) {
                goto fail;
            }
            rl = read_u16_le(sec + pos);
            pos += 2;
            if (rl >= sizeof funs[i].return_name || pos + rl + 4 > sec_len) {
                goto fail;
            }
            memcpy(funs[i].return_name, sec + pos, rl);
            funs[i].return_name[rl] = '\0';
            pos += rl;
            funs[i].return_count = 1;
            snprintf(funs[i].return_names[0], sizeof funs[i].return_names[0], "%s",
                     funs[i].return_name);
            funs[i].func_vcx_slots = read_u32_le(sec + pos);
            pos += 4;
            if (format_version >= 7) {
                int pi;
                for (pi = 0; pi < (int)funs[i].param_count; pi++) {
                    uint16_t tl;
                    if (pos + 2 > sec_len) {
                        goto fail;
                    }
                    tl = read_u16_le(sec + pos);
                    pos += 2;
                    funs[i].param_has_type[pi] = 0;
                    funs[i].param_type_spec[pi][0] = '\0';
                    if (tl > 0) {
                        if (tl >= sizeof funs[i].param_type_spec[pi] || pos + tl > sec_len) {
                            goto fail;
                        }
                        memcpy(funs[i].param_type_spec[pi], sec + pos, tl);
                        funs[i].param_type_spec[pi][tl] = '\0';
                        funs[i].param_has_type[pi] = 1;
                        pos += tl;
                    }
                }
                {
                    uint16_t rtl;
                    if (pos + 2 > sec_len) {
                        goto fail;
                    }
                    rtl = read_u16_le(sec + pos);
                    pos += 2;
                    funs[i].return_has_type = 0;
                    funs[i].return_type_spec[0] = '\0';
                    funs[i].return_has_type_arr[0] = 0;
                    funs[i].return_type_spec_arr[0][0] = '\0';
                    if (rtl > 0) {
                        if (rtl >= sizeof funs[i].return_type_spec || pos + rtl > sec_len) {
                            goto fail;
                        }
                        memcpy(funs[i].return_type_spec, sec + pos, rtl);
                        funs[i].return_type_spec[rtl] = '\0';
                        funs[i].return_has_type = 1;
                        funs[i].return_has_type_arr[0] = 1;
                        snprintf(funs[i].return_type_spec_arr[0],
                                 sizeof funs[i].return_type_spec_arr[0], "%s",
                                 funs[i].return_type_spec);
                        pos += rtl;
                    }
                }
            }
        }
    }
    if (pos != sec_len) {
        goto fail;
    }
    *out_funs = funs;
    *out_count = count;
    return 0;
fail:
    free(funs);
    return -1;
}

static int parse_fnun_section(const uint8_t *sec, size_t sec_len, uint16_t expect_blocks,
                              FlatFbNativeUnit **out_units, int *out_unit_count,
                              uint8_t **out_block_unit) {
    size_t pos = 0;
    uint32_t magic;
    uint16_t unit_count;
    int ui;

    if (!sec || !out_units || !out_unit_count || !out_block_unit) {
        return -1;
    }
    *out_units = NULL;
    *out_unit_count = 0;
    *out_block_unit = NULL;
    if (sec_len < 6) {
        return -1;
    }
    magic = read_u32_le(sec);
    if (magic != FLAT_FB_FNUN_MAGIC) {
        return -1;
    }
    unit_count = read_u16_le(sec + 4);
    pos = 6;
    if (unit_count == 0 || unit_count > FGIR_MAX_NATIVE_UNITS) {
        return -1;
    }
    *out_units = calloc(unit_count, sizeof(FlatFbNativeUnit));
    if (!*out_units) {
        return -1;
    }
    *out_unit_count = (int)unit_count;
    for (ui = 0; ui < (int)unit_count; ui++) {
        uint8_t dc;
        int di;
        if (pos + 1 > sec_len) {
            return -1;
        }
        dc = sec[pos++];
        if (dc > FGIR_MAX_OPTIONAL_NATIVES) {
            return -1;
        }
        (*out_units)[ui].decl_count = dc;
        for (di = 0; di < dc; di++) {
            uint8_t ml;
            uint8_t al;
            if (pos + 2 > sec_len) {
                return -1;
            }
            ml = sec[pos++];
            if (pos + ml + 1 > sec_len) {
                return -1;
            }
            if (ml >= FGIR_NATIVE_MODULE_LEN) {
                return -1;
            }
            memcpy((*out_units)[ui].decls[di].module, sec + pos, ml);
            (*out_units)[ui].decls[di].module[ml] = '\0';
            pos += ml;
            al = sec[pos++];
            if (pos + al > sec_len) {
                return -1;
            }
            if (al >= FGIR_NATIVE_ALIAS_LEN) {
                return -1;
            }
            if (al > 0) {
                memcpy((*out_units)[ui].decls[di].alias, sec + pos, al);
                (*out_units)[ui].decls[di].alias[al] = '\0';
                pos += al;
            } else {
                (*out_units)[ui].decls[di].alias[0] = '\0';
            }
        }
    }
    if (pos + 2 > sec_len) {
        return -1;
    }
    {
        uint16_t bc = read_u16_le(sec + pos);
        size_t i;
        pos += 2;
        if (bc != expect_blocks) {
            return -1;
        }
        if (pos + bc > sec_len) {
            return -1;
        }
        *out_block_unit = malloc(bc);
        if (!*out_block_unit) {
            return -1;
        }
        for (i = 0; i < (size_t)bc; i++) {
            uint8_t unit_id = sec[pos++];
            if (unit_id >= unit_count) return -1;
            (*out_block_unit)[i] = unit_id;
        }
    }
    return pos == sec_len ? 0 : -1;
}

static int parse_plin_section(const uint8_t *sec, size_t sec_len, FlatPanicSite **out_sites,
                               uint32_t *out_count) {
    uint32_t magic;
    uint32_t count;
    size_t pos = 0;
    FlatPanicSite *sites = NULL;
    uint32_t i;

    if (!sec || !out_sites || !out_count) {
        return -1;
    }
    *out_sites = NULL;
    *out_count = 0;
    if (sec_len < 8) {
        return -1;
    }
    magic = read_u32_le(sec);
    if (magic != FLAT_FB_PLIN_MAGIC) {
        return -1;
    }
    count = read_u32_le(sec + 4);
    pos = 8;
    if (count == 0) {
        return pos == sec_len ? 0 : -1;
    }
    sites = calloc((size_t)count, sizeof(FlatPanicSite));
    if (!sites) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        uint16_t ulen;
        if (pos + 6 > sec_len) {
            free(sites);
            return -1;
        }
        sites[i].ip = read_u32_le(sec + pos);
        pos += 4;
        ulen = read_u16_le(sec + pos);
        pos += 2;
        if (ulen == 0 || ulen >= FLAT_PANIC_LOC_MAX || pos + ulen > sec_len) {
            free(sites);
            return -1;
        }
        memcpy(sites[i].loc, sec + pos, ulen);
        sites[i].loc[ulen] = '\0';
        pos += ulen;
    }
    if (pos != sec_len) {
        free(sites);
        return -1;
    }
    *out_sites = sites;
    *out_count = count;
    return 0;
}

typedef struct { char module[FGIR_NATIVE_MODULE_LEN]; char function[32]; } FlatFb7NativeSymbol;

static int flat_fb_v7_parse_natv(const uint8_t *data, size_t length,
                                 FlatFb7NativeSymbol **out_symbols, uint32_t *out_count) {
    uint32_t count, i;
    size_t pos = 8u;
    FlatFb7NativeSymbol *items;
    if (!data || !out_symbols || !out_count || length < 8u || memcmp(data, "NATV", 4) != 0) return -1;
    *out_symbols = NULL; *out_count = 0;
    count = read_u32_le(data + 4);
    if (!count || count > 1000000u) return -1;
    items = (FlatFb7NativeSymbol *)calloc(count, sizeof(*items));
    if (!items) return -1;
    for (i = 0; i < count; ++i) {
        uint8_t ml, fl;
        if (pos >= length) goto fail;
        ml = data[pos++];
        if (!ml || ml >= sizeof items[i].module || pos + ml + 1u > length || memchr(data + pos, 0, ml)) goto fail;
        memcpy(items[i].module, data + pos, ml); items[i].module[ml] = 0; pos += ml;
        fl = data[pos++];
        if (!fl || fl >= sizeof items[i].function || pos + fl > length || memchr(data + pos, 0, fl)) goto fail;
        memcpy(items[i].function, data + pos, fl); items[i].function[fl] = 0; pos += fl;
    }
    if (pos != length) goto fail;
    *out_symbols = items; *out_count = count; return 0;
fail:
    free(items); return -1;
}

static uint32_t flat_fb_v7_label_hash(const char *label) {
    uint32_t h = 5381u;
    const unsigned char *p;
    for (p = (const unsigned char *)label; *p; ++p) h = h * 33u + *p;
    return h;
}

static int flat_fb_parse_v7_executable(uint8_t *buf, size_t fsize, FlatBytecode *out) {
    FlatFbV7Container container;
    FlatFbV7CodeView code_view;
    const FlatFbV7SectionView *code_section, *label_section, *bpar_section, *jbmx_section,
        *plin_section, *fnun_section, *ffun_section, *fnat_section, *natv_section, *schm_section;
    const FlatFbV7Code *code;
    FlatFb7NativeSymbol *native_symbols = NULL;
    uint32_t native_symbol_count = 0;
    size_t legacy_size = 48u;
    size_t *block_offsets = NULL, *instr_ips = NULL, *payload_sizes = NULL;
    uint32_t *instr_block_ids = NULL;
    uint32_t i, b;
    int rc = -1;

    memset(&container, 0, sizeof container);
    memset(&code_view, 0, sizeof code_view);
    if (flat_fb_v7_parse_container(buf, fsize, &container) != 0) {
        fprintf(stderr, "flvm: invalid FB7 container\n");
        goto done;
    }
    code_section = flat_fb_v7_find_section(&container, "CODE");
    label_section = flat_fb_v7_find_section(&container, "BLBL");
    bpar_section = flat_fb_v7_find_section(&container, "BPAR");
    jbmx_section = flat_fb_v7_find_section(&container, "JBMX");
    plin_section = flat_fb_v7_find_section(&container, "PLIN");
    fnun_section = flat_fb_v7_find_section(&container, "FNUN");
    ffun_section = flat_fb_v7_find_section(&container, "FFUN");
    fnat_section = flat_fb_v7_find_section(&container, "FNAT");
    natv_section = flat_fb_v7_find_section(&container, "NATV");
    schm_section = flat_fb_v7_find_section(&container, "SCHM");
    {
        const FlatFbV7SectionView *plmt_section = flat_fb_v7_find_section(&container, "PLMT");
        if (plmt_section) {
            if (plmt_section->length > (uint64_t)SIZE_MAX ||
                flat_fb_parse_plmt_section(plmt_section->data, (size_t)plmt_section->length,
                                           &out->runtime_limits, &out->runtime_limits_mask) != 0) {
                fprintf(stderr, "flvm: invalid FB7 PLMT section\n");
                goto done;
            }
        }
    }
    if (!code_section || !label_section || code_section->length > (uint64_t)SIZE_MAX ||
        label_section->length > (uint64_t)SIZE_MAX ||
        flat_fb_v7_parse_code(code_section->data, (size_t)code_section->length,
                              &code_view) != 0) {
        fprintf(stderr, "flvm: invalid or unsupported FB7 CODE/BLBL section\n");
        goto done;
    }
    code = &code_view.code;
    if (container.block_count == 0 || container.block_count > FGIR_MAX_BLOCKS ||
        container.var_slots > (uint32_t)FLAT_MAX_VARS ||
        code->block_count != container.block_count || code->blocks[0].block_id != 0 ||
        code->blocks[0].first_instruction != 0 || code->blocks[0].instruction_count == 0) {
        fprintf(stderr, "flvm: invalid FB7 block directory or variable-slot count\n");
        goto done;
    }

    out->block_labels = (char (*)[FGIR_MAX_LABEL])calloc(container.block_count, sizeof(*out->block_labels));
    if (!out->block_labels) { fprintf(stderr, "flvm: out of memory loading FB7 labels\n"); goto done; }
    {
        const uint8_t *p = label_section->data;
        size_t n = (size_t)label_section->length, pos = 6u;
        uint16_t count;
        if (n < 6u || read_u32_le(p) != FLAT_FB_LABEL_MAGIC) {
            fprintf(stderr, "flvm: invalid FB7 BLBL section\n"); goto done;
        }
        count = read_u16_le(p + 4);
        if (count != container.block_count) { fprintf(stderr, "flvm: FB7 BLBL count mismatch\n"); goto done; }
        for (b = 0; b < count; ++b) {
            uint16_t len;
            if (pos + 2u > n) { fprintf(stderr, "flvm: truncated FB7 BLBL section\n"); goto done; }
            len = read_u16_le(p + pos); pos += 2u;
            if (!len || len >= FGIR_MAX_LABEL || pos + len > n || memchr(p + pos, '\0', len) != NULL) {
                fprintf(stderr, "flvm: invalid FB7 block label\n"); goto done;
            }
            memcpy(out->block_labels[b], p + pos, len); out->block_labels[b][len] = '\0';
            {
                uint16_t li;
                if (out->block_labels[b][0] != '#') {
                    fprintf(stderr, "flvm: FB7 block label must start with #\n"); goto done;
                }
                for (li = 0; li < len; ++li) {
                    if (p[pos + li] <= 0x20u || p[pos + li] == 0x7fu) {
                        fprintf(stderr, "flvm: FB7 block label contains whitespace/control bytes\n"); goto done;
                    }
                }
            }
            pos += len;
            if ((b == 0 && strcmp(out->block_labels[b], "#main") != 0) ||
                (b > 0 && strcmp(out->block_labels[b], "#main") == 0)) {
                fprintf(stderr, "flvm: FB7-v21 requires #main first and #labels for all other blocks\n"); goto done;
            }
            {
                uint32_t prior;
                for (prior = 0; prior < b; ++prior) {
                    if (strcmp(out->block_labels[prior], out->block_labels[b]) == 0) {
                        fprintf(stderr, "flvm: duplicate FB7 block label\n"); goto done;
                    }
                }
            }
        }
        if (pos != n) { fprintf(stderr, "flvm: trailing bytes in FB7 BLBL section\n"); goto done; }
    }
    if (bpar_section) {
        if (bpar_section->length > (uint64_t)SIZE_MAX ||
            flat_fb_parse_block_params_section(bpar_section->data, (size_t)bpar_section->length,
                                               container.block_count, &out->block_params) != 0) {
            fprintf(stderr, "flvm: invalid FB7 BPAR section\n");
            goto done;
        }
    }
    if (jbmx_section) {
        if (jbmx_section->length > (uint64_t)SIZE_MAX ||
            flat_fb_parse_jbmx_section(jbmx_section->data, (size_t)jbmx_section->length,
                                     container.block_count, &out->jump_block_entry_max) != 0) {
            fprintf(stderr, "flvm: invalid FB7 JBMX section\n");
            goto done;
        }
    }
    if (plin_section) {
        if (plin_section->length > (uint64_t)SIZE_MAX ||
            parse_plin_section(plin_section->data, (size_t)plin_section->length,
                               &out->panic_sites, &out->panic_site_count) != 0) {
            fprintf(stderr, "flvm: invalid FB7 PLIN section\n"); goto done;
        }
    }
    if (fnun_section) {
        if (fnun_section->length > (uint64_t)SIZE_MAX ||
            parse_fnun_section(fnun_section->data, (size_t)fnun_section->length,
                               container.block_count, &out->native_units,
                               &out->native_unit_count, &out->block_native_unit) != 0) {
            fprintf(stderr, "flvm: invalid FB7 FNUN native declaration section\n"); goto done;
        }
    }
    if (ffun_section) {
        if (ffun_section->length > (uint64_t)SIZE_MAX ||
            parse_ffun_section(ffun_section->data, (size_t)ffun_section->length,
                               FLAT_FB_V7_FORMAT_VERSION, &out->functions,
                               &out->function_count) != 0) {
            fprintf(stderr, "flvm: invalid FB7 FFUN function catalog section\n"); goto done;
        }
    }
    if (fnat_section) {
        if (fnat_section->length > (uint64_t)SIZE_MAX ||
            flat_fb_parse_native_section(fnat_section->data, (size_t)fnat_section->length,
                                         out->optional_natives, FGIR_MAX_OPTIONAL_NATIVES,
                                         &out->optional_native_count) != 0) {
            fprintf(stderr, "flvm: invalid FB7 FNAT optional-native manifest section\n"); goto done;
        }
    }

    if (natv_section) {
        if (natv_section->length > (uint64_t)SIZE_MAX ||
            flat_fb_v7_parse_natv(natv_section->data, (size_t)natv_section->length,
                                  &native_symbols, &native_symbol_count) != 0) {
            fprintf(stderr, "flvm: invalid FB7 NATV native symbol catalog\n"); goto done;
        }
    }
    memset(&out->schemas, 0, sizeof out->schemas);
    if (schm_section) {
        if (schm_section->length > (uint64_t)SIZE_MAX ||
            flat_fb_parse_schm_section(schm_section->data, (size_t)schm_section->length,
                                       FLAT_FB_V7_FORMAT_VERSION, &out->schemas) != 0) {
            memset(&out->schemas, 0, sizeof out->schemas);
            fprintf(stderr, "flvm: invalid SCHM section\n"); goto done;
        }
    }

    block_offsets = (size_t *)calloc(code->block_count, sizeof(*block_offsets));
    instr_ips = (size_t *)calloc(code->instruction_count, sizeof(*instr_ips));
    payload_sizes = (size_t *)calloc(code->instruction_count, sizeof(*payload_sizes));
    instr_block_ids = (uint32_t *)calloc(code->instruction_count, sizeof(*instr_block_ids));
    if (!block_offsets || !instr_ips || !payload_sizes || !instr_block_ids) { fprintf(stderr, "flvm: out of memory adapting FB7 code\n"); goto done; }

    for (b = 0; b < code->block_count; ++b) {
        const FlatFbV7CodeBlock *cb = &code->blocks[b];
        if (cb->block_id != b || cb->flags || cb->instruction_count == 0 ||
            cb->first_instruction > code->instruction_count ||
            cb->instruction_count > code->instruction_count - cb->first_instruction) {
            fprintf(stderr, "flvm: invalid FB7 CODE block record\n"); goto done;
        }
        block_offsets[b] = legacy_size;
        for (i = cb->first_instruction; i < cb->first_instruction + cb->instruction_count; ++i) {
            const FlatFbV7CodeInstruction *in = &code->instructions[i];
            size_t payload_size = 0;
            instr_ips[i] = legacy_size;
            instr_block_ids[i] = b;
            if (in->opcode == FB7_OP_ASSIGN) {
                const FlatFbV7CodeOperand *line_op, *mod_op;
                const FlatFbV7CodeConstant *line;
                uint64_t mod;
                if ((in->operand_count != 2 && in->operand_count != 3)) { fprintf(stderr, "flvm: invalid FB7 ASSIGN operand shape\n"); goto done; }
                line_op = &code->operands[in->first_operand];
                mod_op = &code->operands[in->first_operand + 1u];
                if (line_op->kind != FB7_OPERAND_CONST || line_op->value >= code->constant_count ||
                    mod_op->kind != FB7_OPERAND_I64 || mod_op->value > FGIR_LINE_MOD_TILDE) {
                    fprintf(stderr, "flvm: invalid FB7 ASSIGN operands\n"); goto done;
                }
                mod = mod_op->value;
                if (in->operand_count == 3 && (mod != FGIR_LINE_MOD_TILDE ||
                    code->operands[in->first_operand + 2u].kind != FB7_OPERAND_BLOCK ||
                    code->operands[in->first_operand + 2u].value >= code->block_count ||
                    code->operands[in->first_operand + 2u].value == 0 ||
                    strncmp(out->block_labels[code->operands[in->first_operand + 2u].value], "#or.", 4) != 0)) {
                    fprintf(stderr, "flvm: invalid FB7 ASSIGN handler operand\n"); goto done;
                }
                line = &code->constants[line_op->value];
                if (line->kind != FB7_CONST_UTF8 || line->length == 0 ||
                    memchr(line->data, '\0', line->length) != NULL ||
                    line->length + 1u + 1u + (mod == FGIR_LINE_MOD_TILDE ? 4u : 0u) > 225u) {
                    fprintf(stderr, "flvm: invalid or oversized FB7 ASSIGN text constant\n"); goto done;
                }
                payload_size = 2u + line->length + (mod == FGIR_LINE_MOD_TILDE ? 4u : 0u);
            } else if (in->opcode == FB7_OP_GUARD) {
                const FlatFbV7CodeOperand *op;
                const FlatFbV7CodeConstant *expr;
                if (in->operand_count != 1 && in->operand_count != 2) { fprintf(stderr, "flvm: invalid FB7 GUARD operand shape\n"); goto done; }
                op = &code->operands[in->first_operand];
                if (op->kind != FB7_OPERAND_EXPR || op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 GUARD expression operand\n"); goto done;
                }
                if (in->operand_count == 2 && (code->operands[in->first_operand + 1u].kind != FB7_OPERAND_BLOCK ||
                    code->operands[in->first_operand + 1u].value >= code->block_count ||
                    code->operands[in->first_operand + 1u].value == 0 ||
                    strncmp(out->block_labels[code->operands[in->first_operand + 1u].value], "#or.", 4) != 0)) {
                    fprintf(stderr, "flvm: invalid FB7 GUARD handler block operand\n"); goto done;
                }
                expr = &code->constants[op->value];
                if (expr->kind != FB7_CONST_UTF8 || expr->length == 0 ||
                    expr->length + 5u > UINT8_MAX || memchr(expr->data, '\0', expr->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 GUARD expression constant\n"); goto done;
                }
                payload_size = 5u + expr->length;
            } else if (in->opcode == FB7_OP_PANIC) {
                if (in->operand_count > 1 ||
                    (in->operand_count == 1 &&
                     (code->operands[in->first_operand].kind != FB7_OPERAND_BLOCK ||
                      code->operands[in->first_operand].value >= code->block_count))) {
                    fprintf(stderr, "flvm: invalid FB7 PANIC handler operand\n"); goto done;
                }
                payload_size = 4u;
            } else if (in->opcode == FB7_OP_PANIC_RESET) {
                if (in->operand_count != 0) { fprintf(stderr, "flvm: FB7 PANIC_RESET must be operand-free\n"); goto done; }
            } else if (in->opcode == FB7_OP_PANIC_REASON || in->opcode == FB7_OP_PANIC_LOC) {
                const FlatFbV7CodeOperand *name_op;
                const FlatFbV7CodeConstant *name_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 panic-state operand shape\n"); goto done;
                }
                name_op = &code->operands[in->first_operand];
                if (name_op->kind != FB7_OPERAND_CONST || name_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 panic-state name operand\n"); goto done;
                }
                name_k = &code->constants[name_op->value];
                if (name_k->kind != FB7_CONST_UTF8 || name_k->length == 0 || name_k->length >= 64u ||
                    memchr(name_k->data, 0, name_k->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 panic-state name constant\n"); goto done;
                }
                payload_size = (size_t)name_k->length + 1u;
            } else if (in->opcode == FB7_OP_JUMP) {
                const FlatFbV7CodeOperand *target_op;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 JUMP operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count) {
                    fprintf(stderr, "flvm: invalid FB7 JUMP target block\n"); goto done;
                }
                payload_size = 4u;
            } else if (in->opcode == FB7_OP_CALL) {
                const FlatFbV7CodeOperand *target_op, *bind_op;
                const FlatFbV7CodeConstant *bind_k;
                if (in->operand_count != 2 || in->first_operand > code->operand_count ||
                    in->operand_count > code->operand_count - in->first_operand) {
                    fprintf(stderr, "flvm: invalid FB7 CALL operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                bind_op = &code->operands[in->first_operand + 1u];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count ||
                    bind_op->kind != FB7_OPERAND_CONST || bind_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 CALL operands\n"); goto done;
                }
                bind_k = &code->constants[bind_op->value];
                if (bind_k->kind != FB7_CONST_UTF8 || bind_k->length >= 64u ||
                    memchr(bind_k->data, 0, bind_k->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 CALL result-name constant\n"); goto done;
                }
                payload_size = 4u + bind_k->length + 1u;
            } else if (in->opcode == FB7_OP_CALL_BLOCK) {
                const FlatFbV7CodeOperand *payload_op;
                const FlatFbV7CodeConstant *payload_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_BLOCK operand shape\n"); goto done;
                }
                payload_op = &code->operands[in->first_operand];
                if (payload_op->kind != FB7_OPERAND_CONST || payload_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_BLOCK payload operand\n"); goto done;
                }
                payload_k = &code->constants[payload_op->value];
                if (payload_k->kind != FB7_CONST_BYTES || payload_k->length < 3u ||
                    payload_k->length > UINT8_MAX) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_BLOCK payload constant\n"); goto done;
                }
                {
                    const uint8_t *sep = (const uint8_t *)memchr(payload_k->data, 0, payload_k->length);
                    const uint8_t *end = payload_k->data + payload_k->length;
                    if (!sep || sep == payload_k->data || sep + 1 >= end ||
                        memchr(sep + 1, 0, (size_t)(end - (sep + 1))) != end - 1) {
                        fprintf(stderr, "flvm: malformed FB7 CALL_BLOCK payload\n"); goto done;
                    }
                }
                payload_size = payload_k->length;
            } else if (in->opcode == FB7_OP_CALL_FUNCTION) {
                const FlatFbV7CodeOperand *payload_op;
                const FlatFbV7CodeConstant *payload_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_FUNCTION operand shape\n"); goto done;
                }
                payload_op = &code->operands[in->first_operand];
                if (payload_op->kind != FB7_OPERAND_CONST || payload_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_FUNCTION payload operand\n"); goto done;
                }
                payload_k = &code->constants[payload_op->value];
                if (payload_k->kind != FB7_CONST_BYTES || payload_k->length < 4u ||
                    payload_k->length > UINT8_MAX) {
                    fprintf(stderr, "flvm: invalid FB7 CALL_FUNCTION payload constant\n"); goto done;
                }
                payload_size = payload_k->length;
            } else if (in->opcode == FB7_OP_RETURN || in->opcode == FB7_OP_NEXT) {
                if (in->operand_count != 0) {
                    fprintf(stderr, "flvm: FB7 RETURN/NEXT must be operand-free\n"); goto done;
                }
            } else if (in->opcode == FB7_OP_FREE) {
                const FlatFbV7CodeOperand *name_op;
                const FlatFbV7CodeConstant *name_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 FREE operand shape\n"); goto done;
                }
                name_op = &code->operands[in->first_operand];
                if (name_op->kind != FB7_OPERAND_CONST || name_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 FREE name operand\n"); goto done;
                }
                name_k = &code->constants[name_op->value];
                if (name_k->kind != FB7_CONST_UTF8 || name_k->length == 0 || name_k->length >= 64u ||
                    memchr(name_k->data, 0, name_k->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 FREE name constant\n"); goto done;
                }
                payload_size = (size_t)name_k->length + 1u;
            } else if (in->opcode == FB7_OP_LIST_PATH_DELETE) {
                const FlatFbV7CodeOperand *path_op;
                const FlatFbV7CodeConstant *path_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 LIST_PATH_DELETE operand shape\n"); goto done;
                }
                path_op = &code->operands[in->first_operand];
                if (path_op->kind != FB7_OPERAND_CONST || path_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 LIST_PATH_DELETE path operand\n"); goto done;
                }
                path_k = &code->constants[path_op->value];
                if (path_k->kind != FB7_CONST_UTF8 || path_k->length == 0 || path_k->length >= 384u ||
                    memchr(path_k->data, 0, path_k->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 LIST_PATH_DELETE path constant\n"); goto done;
                }
                payload_size = (size_t)path_k->length + 1u;
            } else if (in->opcode == FB7_OP_FREEZE) {
                const FlatFbV7CodeOperand *name_op;
                const FlatFbV7CodeConstant *name_k;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 FREEZE operand shape\n"); goto done;
                }
                name_op = &code->operands[in->first_operand];
                if (name_op->kind != FB7_OPERAND_CONST || name_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 FREEZE name operand\n"); goto done;
                }
                name_k = &code->constants[name_op->value];
                if (name_k->kind != FB7_CONST_UTF8 || name_k->length == 0 || name_k->length >= 64u ||
                    memchr(name_k->data, 0, name_k->length) != NULL) {
                    fprintf(stderr, "flvm: invalid FB7 FREEZE name constant\n"); goto done;
                }
                payload_size = (size_t)name_k->length + 1u;
            } else if (in->opcode == FB7_OP_FOREACH) {
                const FlatFbV7CodeOperand *target_op, *line_op;
                const FlatFbV7CodeConstant *line_k;
                if (in->operand_count != 2 || in->first_operand > code->operand_count ||
                    in->operand_count > code->operand_count - in->first_operand) {
                    fprintf(stderr, "flvm: invalid FB7 FOREACH operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                line_op = &code->operands[in->first_operand + 1u];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count ||
                    line_op->kind != FB7_OPERAND_CONST || line_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 FOREACH operands\n"); goto done;
                }
                line_k = &code->constants[line_op->value];
                if (line_k->kind != FB7_CONST_UTF8 || line_k->length == 0 ||
                    memchr(line_k->data, 0, line_k->length) != NULL ||
                    (size_t)line_k->length + 5u > UINT8_MAX) {
                    fprintf(stderr, "flvm: invalid FB7 FOREACH line constant\n"); goto done;
                }
                payload_size = 4u + (size_t)line_k->length + 1u;
            } else if (in->opcode == FB7_OP_FOR) {
                const FlatFbV7CodeOperand *target_op, *line_op;
                const FlatFbV7CodeConstant *line_k;
                if (in->operand_count != 2 || in->first_operand > code->operand_count ||
                    in->operand_count > code->operand_count - in->first_operand) {
                    fprintf(stderr, "flvm: invalid FB7 FOR operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                line_op = &code->operands[in->first_operand + 1u];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count ||
                    line_op->kind != FB7_OPERAND_CONST || line_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 FOR operands\n"); goto done;
                }
                line_k = &code->constants[line_op->value];
                if (line_k->kind != FB7_CONST_UTF8 || line_k->length == 0 ||
                    memchr(line_k->data, 0, line_k->length) != NULL ||
                    (size_t)line_k->length + 5u > UINT8_MAX) {
                    fprintf(stderr, "flvm: invalid FB7 FOR line constant\n"); goto done;
                }
                payload_size = 4u + (size_t)line_k->length + 1u;
            } else if (in->opcode == FB7_OP_WHILE || in->opcode == FB7_OP_DOWHILE) {
                const FlatFbV7CodeOperand *target_op, *cond_op, *var_op;
                const FlatFbV7CodeConstant *cond_k;
                if (in->operand_count != 3 || in->first_operand > code->operand_count ||
                    in->operand_count > code->operand_count - in->first_operand) {
                    fprintf(stderr, "flvm: invalid FB7 WHILE/DOWHILE operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                cond_op = &code->operands[in->first_operand + 1u];
                var_op = &code->operands[in->first_operand + 2u];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count ||
                    cond_op->kind != FB7_OPERAND_CONST || cond_op->value >= code->constant_count ||
                    var_op->kind != FB7_OPERAND_I64 || var_op->value > 1u) {
                    fprintf(stderr, "flvm: invalid FB7 WHILE/DOWHILE operands\n"); goto done;
                }
                cond_k = &code->constants[cond_op->value];
                if (cond_k->kind != FB7_CONST_UTF8 || cond_k->length == 0 ||
                    memchr(cond_k->data, 0, cond_k->length) != NULL || cond_k->length + 6u > UINT8_MAX) {
                    fprintf(stderr, "flvm: invalid FB7 WHILE/DOWHILE condition\n"); goto done;
                }
                payload_size = 5u + (size_t)cond_k->length + 1u;
            } else if (in->opcode == FB7_OP_LOOP) {
                const FlatFbV7CodeOperand *target_op;
                if (in->operand_count != 1 || in->first_operand >= code->operand_count) {
                    fprintf(stderr, "flvm: invalid FB7 LOOP operand shape\n"); goto done;
                }
                target_op = &code->operands[in->first_operand];
                if (target_op->kind != FB7_OPERAND_BLOCK || target_op->value >= code->block_count) {
                    fprintf(stderr, "flvm: invalid FB7 LOOP target\n"); goto done;
                }
                payload_size = 4u;
            } else if (in->opcode == FB7_OP_NATIVE) {
                const FlatFbV7CodeOperand *native_op, *args_op, *mod_op, *bind_op;
                const FlatFbV7CodeConstant *args_k, *bind_k;
                const FlatOptionalNativeDecl *decls = out->optional_natives;
                int decl_count = out->optional_native_count;
                uint16_t native_id;
                char call_line[FGIR_MAX_LINE], inner[FGIR_MAX_LINE];
                int ui = (out->block_native_unit && b < container.block_count) ? (int)out->block_native_unit[b] : -1;
                int call_len;
                if (!native_symbols || !native_symbol_count || (in->operand_count != 4 && in->operand_count != 5) ||
                    in->first_operand > code->operand_count || in->operand_count > code->operand_count - in->first_operand) {
                    fprintf(stderr, "flvm: invalid FB7 NATIVE operand shape/catalog\n"); goto done;
                }
                native_op = &code->operands[in->first_operand];
                args_op = &code->operands[in->first_operand + 1u];
                mod_op = &code->operands[in->first_operand + 2u];
                bind_op = &code->operands[in->first_operand + 3u];
                if (native_op->kind != FB7_OPERAND_NATIVE || native_op->value >= native_symbol_count ||
                    args_op->kind != FB7_OPERAND_CONST || args_op->value >= code->constant_count ||
                    mod_op->kind != FB7_OPERAND_I64 || mod_op->value > FGIR_LINE_MOD_TILDE ||
                    bind_op->kind != FB7_OPERAND_CONST || bind_op->value >= code->constant_count) {
                    fprintf(stderr, "flvm: invalid FB7 NATIVE operands\n"); goto done;
                }
                if (ui >= 0 && ui < out->native_unit_count) { decls = out->native_units[ui].decls; decl_count = out->native_units[ui].decl_count; }
                if (in->operand_count == 5 && (mod_op->value != FGIR_LINE_MOD_TILDE ||
                    code->operands[in->first_operand + 4u].kind != FB7_OPERAND_BLOCK ||
                    code->operands[in->first_operand + 4u].value >= code->block_count ||
                    code->operands[in->first_operand + 4u].value == 0 ||
                    strncmp(out->block_labels[code->operands[in->first_operand + 4u].value], "#or.", 4) != 0)) {
                    fprintf(stderr, "flvm: invalid FB7 NATIVE handler operand\n"); goto done;
                }
                args_k = &code->constants[args_op->value]; bind_k = &code->constants[bind_op->value];
                if (args_k->kind != FB7_CONST_UTF8 || args_k->length >= FGIR_MAX_LINE || memchr(args_k->data, 0, args_k->length) ||
                    bind_k->kind != FB7_CONST_UTF8 || bind_k->length >= 64u || memchr(bind_k->data, 0, bind_k->length)) {
                    fprintf(stderr, "flvm: invalid FB7 NATIVE argument/bind constants\n"); goto done;
                }
                call_len = snprintf(call_line, sizeof call_line, "%s.%s(%.*s)", native_symbols[native_op->value].module,
                                    native_symbols[native_op->value].function, (int)args_k->length, (const char *)args_k->data);
                if (call_len <= 0 || (size_t)call_len >= sizeof call_line ||
                    flat_native_split_call_manifest(call_line, decls, decl_count, &native_id, inner, sizeof inner) != 0) {
                    fprintf(stderr, "flvm: FB7 NATIVE symbol is not declared or unavailable\n"); goto done;
                }
                payload_size = 2u + strlen(inner) + 1u + bind_k->length + 1u + 1u + 4u;
                if (payload_size > UINT8_MAX) { fprintf(stderr, "flvm: FB7 NATIVE payload too large\n"); goto done; }
            } else if (in->opcode == FB7_OP_OK || in->opcode == FB7_OP_FAIL) {
                if (in->operand_count != 0) {
                    fprintf(stderr, "flvm: FB7 terminal instruction must be operand-free\n"); goto done;
                }
            } else {
                fprintf(stderr, "flvm: unsupported FB7 opcode %u in v22 execution slice\n", (unsigned)in->opcode);
                goto done;
            }
            if (payload_size > UINT8_MAX || legacy_size > SIZE_MAX - 2u - payload_size || legacy_size > UINT32_MAX) {
                fprintf(stderr, "flvm: FB7 adapted bytecode is too large\n"); goto done;
            }
            payload_sizes[i] = payload_size;
            legacy_size += 2u + payload_size;
        }
    }
    if (legacy_size > UINT32_MAX) { fprintf(stderr, "flvm: FB7 bytecode offset exceeds 32-bit range\n"); goto done; }

    out->data = (uint8_t *)calloc(legacy_size, 1u);
    out->blocks = (FlatBlockEntry *)calloc(code->block_count, sizeof(*out->blocks));
    if (!out->data || !out->blocks) { fprintf(stderr, "flvm: out of memory loading FB7 bytecode\n"); goto done; }
    for (b = 0; b < code->block_count; ++b) {
        out->blocks[b].block_id = strcmp(out->block_labels[b], "#main") == 0
                                      ? FLAT_FB_BLOCK_ID_MAIN
                                      : flat_fb_v7_label_hash(out->block_labels[b]);
        out->blocks[b].offset = (uint32_t)block_offsets[b];
    }
    for (i = 0; i < code->instruction_count; ++i) {
        const FlatFbV7CodeInstruction *in = &code->instructions[i];
        size_t ip = instr_ips[i], payload_size = payload_sizes[i];
        uint8_t *payload = out->data + ip + 2u;
        uint32_t handler_offset = 0;
        out->data[ip] = in->opcode == FB7_OP_ASSIGN ? OP_ASSIGN :
                        in->opcode == FB7_OP_GUARD ? OP_GUARD :
                        in->opcode == FB7_OP_NATIVE ? OP_NATIVE :
                        in->opcode == FB7_OP_CALL ? OP_CALL :
                        in->opcode == FB7_OP_JUMP ? OP_JUMP :
                        in->opcode == FB7_OP_RETURN ? OP_RETURN :
                        in->opcode == FB7_OP_FOREACH ? OP_FOREACH :
                        in->opcode == FB7_OP_FOR ? OP_FOR :
                        in->opcode == FB7_OP_WHILE ? OP_WHILE :
                        in->opcode == FB7_OP_DOWHILE ? OP_DOWHILE :
                        in->opcode == FB7_OP_LOOP ? OP_LOOP :
                        in->opcode == FB7_OP_NEXT ? OP_NEXT :
                        in->opcode == FB7_OP_FREE ? OP_FREE :
                        in->opcode == FB7_OP_FREEZE ? OP_FREEZE :
                        in->opcode == FB7_OP_LIST_PATH_DELETE ? OP_LIST_PATH_DELETE :
                        in->opcode == FB7_OP_CALL_BLOCK ? OP_CALL_BLOCK :
                        in->opcode == FB7_OP_CALL_FUNCTION ? OP_CALL_FUNCTION :
                        in->opcode == FB7_OP_PANIC ? OP_PANIC :
                        in->opcode == FB7_OP_PANIC_RESET ? OP_PANIC_RESET :
                        in->opcode == FB7_OP_PANIC_REASON ? OP_PANIC_REASON :
                        in->opcode == FB7_OP_PANIC_LOC ? OP_PANIC_LOC :
                        in->opcode == FB7_OP_OK ? OP_OK : OP_FAIL;
        if (in->opcode == FB7_OP_PANIC) {
            uint32_t handler_offset = 0;
            if (in->operand_count == 1) {
                const FlatFbV7CodeOperand *handler_op = &code->operands[in->first_operand];
                handler_offset = (uint32_t)block_offsets[handler_op->value];
            }
            memcpy(payload, &handler_offset, 4u);
        } else if (in->opcode == FB7_OP_PANIC_REASON || in->opcode == FB7_OP_PANIC_LOC) {
            const FlatFbV7CodeOperand *name_op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *name_k = &code->constants[name_op->value];
            if (name_k->length) memcpy(payload, name_k->data, name_k->length);
            payload[name_k->length] = 0;
        } else if (in->opcode == FB7_OP_JUMP) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
        } else if (in->opcode == FB7_OP_CALL) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *bind_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeConstant *bind_k = &code->constants[bind_op->value];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
            if (bind_k->length) memcpy(payload + 4u, bind_k->data, bind_k->length);
            payload[4u + bind_k->length] = 0;
        } else if (in->opcode == FB7_OP_CALL_BLOCK) {
            const FlatFbV7CodeOperand *payload_op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *payload_k = &code->constants[payload_op->value];
            memcpy(payload, payload_k->data, payload_k->length);
        } else if (in->opcode == FB7_OP_CALL_FUNCTION) {
            const FlatFbV7CodeOperand *payload_op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *payload_k = &code->constants[payload_op->value];
            memcpy(payload, payload_k->data, payload_k->length);
        } else if (in->opcode == FB7_OP_NATIVE) {
            const FlatFbV7CodeOperand *native_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *args_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeOperand *mod_op = &code->operands[in->first_operand + 2u];
            const FlatFbV7CodeOperand *bind_op = &code->operands[in->first_operand + 3u];
            const FlatFbV7CodeConstant *args_k = &code->constants[args_op->value];
            const FlatFbV7CodeConstant *bind_k = &code->constants[bind_op->value];
            uint32_t native_block = instr_block_ids[i];
            int ui = (out->block_native_unit && native_block < container.block_count) ? (int)out->block_native_unit[native_block] : -1;
            const FlatOptionalNativeDecl *decls = out->optional_natives;
            int decl_count = out->optional_native_count;
            uint16_t native_id;
            char call_line[FGIR_MAX_LINE], inner[FGIR_MAX_LINE];
            int call_len;
            size_t inner_len, pos = 0;
            uint8_t mod = (uint8_t)mod_op->value;
            if (ui >= 0 && ui < out->native_unit_count) { decls = out->native_units[ui].decls; decl_count = out->native_units[ui].decl_count; }
            call_len = snprintf(call_line, sizeof call_line, "%s.%s(%.*s)", native_symbols[native_op->value].module,
                                native_symbols[native_op->value].function, (int)args_k->length, (const char *)args_k->data);
            if (call_len <= 0 || (size_t)call_len >= sizeof call_line ||
                flat_native_split_call_manifest(call_line, decls, decl_count, &native_id, inner, sizeof inner) != 0) {
                fprintf(stderr, "flvm: FB7 NATIVE resolution failed\n"); goto done;
            }
            inner_len = strlen(inner);
            payload[pos++] = (uint8_t)(native_id & 0xffu); payload[pos++] = (uint8_t)(native_id >> 8);
            memcpy(payload + pos, inner, inner_len + 1u); pos += inner_len + 1u;
            if (bind_k->length) memcpy(payload + pos, bind_k->data, bind_k->length);
            pos += bind_k->length; payload[pos++] = 0; payload[pos++] = mod;
            if (mod == FGIR_LINE_MOD_TILDE && in->operand_count == 5)
                handler_offset = (uint32_t)block_offsets[code->operands[in->first_operand + 4u].value];
            memcpy(payload + pos, &handler_offset, 4u);
        } else if (in->opcode == FB7_OP_FOREACH) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *line_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeConstant *line_k = &code->constants[line_op->value];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
            memcpy(payload + 4u, line_k->data, line_k->length);
            payload[4u + line_k->length] = 0;
        } else if (in->opcode == FB7_OP_FOR) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *line_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeConstant *line_k = &code->constants[line_op->value];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
            memcpy(payload + 4u, line_k->data, line_k->length);
            payload[4u + line_k->length] = 0;
        } else if (in->opcode == FB7_OP_WHILE || in->opcode == FB7_OP_DOWHILE) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *cond_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeOperand *var_op = &code->operands[in->first_operand + 2u];
            const FlatFbV7CodeConstant *cond_k = &code->constants[cond_op->value];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
            payload[4] = (uint8_t)var_op->value;
            memcpy(payload + 5u, cond_k->data, cond_k->length);
            payload[5u + cond_k->length] = 0;
        } else if (in->opcode == FB7_OP_LOOP) {
            const FlatFbV7CodeOperand *target_op = &code->operands[in->first_operand];
            uint32_t target = (uint32_t)block_offsets[target_op->value];
            memcpy(payload, &target, 4u);
        } else if (in->opcode == FB7_OP_FREE || in->opcode == FB7_OP_FREEZE) {
            const FlatFbV7CodeOperand *name_op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *name_k = &code->constants[name_op->value];
            if (name_k->length) memcpy(payload, name_k->data, name_k->length);
            payload[name_k->length] = 0;
        } else if (in->opcode == FB7_OP_LIST_PATH_DELETE) {
            const FlatFbV7CodeOperand *path_op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *path_k = &code->constants[path_op->value];
            if (path_k->length) memcpy(payload, path_k->data, path_k->length);
            payload[path_k->length] = 0;
        } else if (in->opcode == FB7_OP_ASSIGN) {
            const FlatFbV7CodeOperand *line_op = &code->operands[in->first_operand];
            const FlatFbV7CodeOperand *mod_op = &code->operands[in->first_operand + 1u];
            const FlatFbV7CodeConstant *line = &code->constants[line_op->value];
            uint8_t mod = (uint8_t)mod_op->value;
            if (in->operand_count == 3) handler_offset = (uint32_t)block_offsets[code->operands[in->first_operand + 2u].value];
            payload[0] = mod;
            memcpy(payload + 1u, line->data, line->length);
            payload[1u + line->length] = 0;
            if (mod == FGIR_LINE_MOD_TILDE) {
                memcpy(payload + 2u + line->length, &handler_offset, 4u);
            }
        } else if (in->opcode == FB7_OP_GUARD) {
            const FlatFbV7CodeOperand *op = &code->operands[in->first_operand];
            const FlatFbV7CodeConstant *expr = &code->constants[op->value];
            if (in->operand_count == 2) handler_offset = (uint32_t)block_offsets[code->operands[in->first_operand + 1u].value];
            memcpy(payload, &handler_offset, 4u);
            memcpy(payload + 4u, expr->data, expr->length);
            payload[4u + expr->length] = 0;
        }
        out->data[ip + 1u] = (uint8_t)payload_size;
    }
    for (i = 0; i < out->panic_site_count; ++i) {
        uint32_t site_ip = out->panic_sites[i].ip;
        if ((i > 0 && out->panic_sites[i - 1u].ip >= site_ip) ||
            (size_t)site_ip + 2u > legacy_size ||
            (out->data[site_ip] != OP_ASSIGN && out->data[site_ip] != OP_GUARD &&
             out->data[site_ip] != OP_NATIVE && out->data[site_ip] != OP_CALL &&
             out->data[site_ip] != OP_CALL_BLOCK && out->data[site_ip] != OP_CALL_FUNCTION &&
             out->data[site_ip] != OP_JUMP &&
             out->data[site_ip] != OP_FOREACH && out->data[site_ip] != OP_FOR &&
             out->data[site_ip] != OP_WHILE && out->data[site_ip] != OP_DOWHILE &&
             out->data[site_ip] != OP_LOOP && out->data[site_ip] != OP_PANIC)) {
            fprintf(stderr, "flvm: FB7 PLIN references a non-executable panic site\n"); goto done;
        }
    }
    out->size = legacy_size;
    out->code_size = legacy_size;
    out->format_version = FLAT_FB_V7_FORMAT_VERSION;
    out->var_slots = container.var_slots;
    out->block_count = code->block_count;
    rc = 0;

done:
    free(block_offsets); free(instr_ips); free(payload_sizes); free(instr_block_ids);
    free(native_symbols);
    flat_fb_v7_free_code(&code_view);
    flat_fb_v7_free_container(&container);
    free(buf);
    if (rc != 0) flat_fb_free(out);
    return rc;
}

static int flat_fb_parse_loaded(uint8_t *buf, size_t fsize, FlatBytecode *out) {
    size_t dir_bytes;
    size_t header_size;
    size_t dir_offset;
    uint16_t count;
    uint32_t native_off = 0;
    FlatBlockEntry *blocks = NULL;
    size_t i;

    if (check_magic(buf, fsize) != 0) {
        free(buf);
        fprintf(stderr, "flvm: bad magic (expected FLAT)\n");
        return -1;
    }

    if (buf[4] == FLAT_FB_SENTINEL && buf[5] == FLAT_FB_V7_FORMAT_VERSION) {
        return flat_fb_parse_v7_executable(buf, fsize, out);
    }

    if (buf[4] != FLAT_FB_SENTINEL) {
        free(buf);
        fprintf(stderr, "flvm: unsupported .fb (legacy header without version); rebuild with "
                        "flc (format v%u required)\n", (unsigned)FLAT_FB_FORMAT_VERSION);
        return -1;
    }
    if (buf[5] < 3 || buf[5] > FLAT_FB_FORMAT_VERSION) {
        unsigned got = (unsigned)buf[5];
        free(buf);
        fprintf(stderr, "flvm: unsupported .fb format v%u (format v3–v%u required); rebuild with "
                        "flc\n", got, (unsigned)FLAT_FB_FORMAT_VERSION);
        return -1;
    }
    out->format_version = (int)buf[5];
    if (out->format_version >= 4 && fsize < FLAT_FB_HEADER_SIZE_V4) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    if (out->format_version >= 11 && fsize < FLAT_FB_HEADER_SIZE_V11) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    if (out->format_version >= 13 && fsize < FLAT_FB_HEADER_SIZE_V13) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    if (out->format_version >= 6 && out->format_version < 11 && fsize < FLAT_FB_HEADER_SIZE) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    if (out->format_version == 5 && fsize < FLAT_FB_HEADER_SIZE_V5) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    if (out->format_version == 3 && fsize < FLAT_FB_HEADER_SIZE_V3) {
        free(buf);
        fprintf(stderr, "flvm: truncated .fb header\n");
        return -1;
    }
    count = read_u16_le(buf + 6);
    native_off = read_u32_le(buf + 8);
    out->var_slots = read_u32_le(buf + 12);
    {
        uint32_t labels_off = read_u32_le(buf + 16);
        uint32_t fnun_off = 0;
        uint32_t ffun_off = 0;
        uint32_t schm_off = 0;
        uint32_t jbmx_off = 0;
        uint32_t plin_off = 0;

        if (out->format_version >= 4) {
            fnun_off = read_u32_le(buf + 20);
        }
        if (out->format_version >= 5) {
            ffun_off = read_u32_le(buf + 24);
        }
        if (out->format_version >= 6) {
            schm_off = read_u32_le(buf + 28);
        }
        if (out->format_version >= 11) {
            jbmx_off = read_u32_le(buf + 32);
        }
        if (out->format_version >= 13) {
            plin_off = read_u32_le(buf + 36);
        }
        /* v14 places BPAR immediately after the fixed-size JBMX section. */
        if (out->format_version >= 14 && jbmx_off == 0) {
            free(buf);
            fprintf(stderr, "flvm: missing JBMX/BPAR sections in v14 bytecode\n");
            return -1;
        }

        if (plin_off != 0 && plin_off <= fsize) {
            out->code_size = plin_off;
        } else if (labels_off != 0 && labels_off <= fsize) {
            out->code_size = labels_off;
        } else if (fnun_off != 0 && fnun_off <= fsize) {
            out->code_size = fnun_off;
        } else if (native_off != 0 && native_off <= fsize) {
            out->code_size = native_off;
        } else {
            out->code_size = fsize;
        }
        if (plin_off != 0 && plin_off < fsize && (labels_off == 0 || plin_off < labels_off)) {
            size_t plin_len = labels_off > plin_off ? (size_t)(labels_off - plin_off)
                                                      : (size_t)(fsize - plin_off);
            if (parse_plin_section(buf + plin_off, plin_len, &out->panic_sites,
                                    &out->panic_site_count) != 0) {
                free(buf);
                fprintf(stderr, "flvm: invalid PLIN section\n");
                return -1;
            }
        }
        if (labels_off != 0) {
            size_t label_len;
            if (labels_off >= fsize) {
                free(buf);
                fprintf(stderr, "flvm: block label offset out of range\n");
                return -1;
            }
            {
                uint32_t labels_end = (uint32_t)fsize;
                if (fnun_off != 0 && fnun_off > labels_off && fnun_off < labels_end) {
                    labels_end = fnun_off;
                }
                if (ffun_off != 0 && ffun_off > labels_off && ffun_off < labels_end) {
                    labels_end = ffun_off;
                }
                if (schm_off != 0 && schm_off > labels_off && schm_off < labels_end) {
                    labels_end = schm_off;
                }
                if (jbmx_off != 0 && jbmx_off > labels_off && jbmx_off < labels_end) {
                    labels_end = jbmx_off;
                }
                if (native_off != 0 && native_off > labels_off && native_off < labels_end) {
                    labels_end = native_off;
                }
                label_len = (size_t)(labels_end - labels_off);
            }
            out->block_labels = calloc(count, FGIR_MAX_LABEL);
            if (!out->block_labels) {
                free(buf);
                return -1;
            }
            if (parse_label_section(buf + labels_off, label_len, count, out->block_labels) != 0) {
                free(out->block_labels);
                out->block_labels = NULL;
                free(buf);
                fprintf(stderr, "flvm: invalid block label section\n");
                return -1;
            }
        }
        if (fnun_off != 0 && fnun_off < fsize) {
            size_t fnun_len;
            if (ffun_off != 0 && ffun_off > fnun_off) {
                fnun_len = (size_t)(ffun_off - fnun_off);
            } else if (schm_off != 0 && schm_off > fnun_off) {
                fnun_len = (size_t)(schm_off - fnun_off);
            } else if (native_off != 0 && native_off > fnun_off) {
                fnun_len = (size_t)(native_off - fnun_off);
            } else {
                fnun_len = (size_t)(fsize - fnun_off);
            }
            if (parse_fnun_section(buf + fnun_off, fnun_len, count, &out->native_units,
                                   &out->native_unit_count, &out->block_native_unit) != 0) {
                free(buf);
                fprintf(stderr, "flvm: invalid native unit section\n");
                return -1;
            }
        }
        if (ffun_off != 0 && ffun_off < fsize) {
            size_t ffun_len;
            if (schm_off != 0 && schm_off > ffun_off) {
                ffun_len = (size_t)(schm_off - ffun_off);
            } else if (native_off != 0 && native_off > ffun_off) {
                ffun_len = (size_t)(native_off - ffun_off);
            } else {
                ffun_len = (size_t)(fsize - ffun_off);
            }
            if (parse_ffun_section(buf + ffun_off, ffun_len, out->format_version, &out->functions,
                                   &out->function_count) !=
                0) {
                free(buf);
                fprintf(stderr, "flvm: invalid FFUN section\n");
                return -1;
            }
        }
        memset(&out->schemas, 0, sizeof out->schemas);
        if (schm_off != 0 && schm_off < fsize) {
            size_t schm_len;
            if (jbmx_off != 0 && jbmx_off > schm_off) {
                schm_len = (size_t)(jbmx_off - schm_off);
            } else if (native_off != 0 && native_off > schm_off) {
                schm_len = (size_t)(native_off - schm_off);
            } else {
                schm_len = (size_t)(fsize - schm_off);
            }
            if (flat_fb_parse_schm_section(buf + schm_off, schm_len, out->format_version,
                                           &out->schemas) != 0) {
                memset(&out->schemas, 0, sizeof out->schemas);
                free(buf);
                fprintf(stderr, "flvm: invalid SCHM section\n");
                return -1;
            }
        }
        if (jbmx_off != 0 && jbmx_off < fsize) {
            size_t jbmx_need = flat_fb_jbmx_section_size(count);
            size_t jbmx_len = out->format_version >= 14 ? jbmx_need :
                (native_off != 0 && native_off > jbmx_off ?
                 (size_t)(native_off - jbmx_off) : (size_t)(fsize - jbmx_off));
            if (flat_fb_parse_jbmx_section(buf + jbmx_off, jbmx_len, count,
                                           &out->jump_block_entry_max) != 0) {
                free(buf);
                fprintf(stderr, "flvm: invalid JBMX section\n");
                return -1;
            }
            if (out->format_version >= 14) {
                size_t bpar_start = (size_t)jbmx_off + jbmx_need;
                size_t bpar_len = native_off != 0 && native_off > bpar_start ?
                    (size_t)(native_off - bpar_start) : (size_t)(fsize - bpar_start);
                if (bpar_start >= fsize ||
                    flat_fb_parse_block_params_section(buf + bpar_start, bpar_len, count,
                                                       &out->block_params) != 0) {
                    free(buf);
                    fprintf(stderr, "flvm: invalid BPAR section\n");
                    return -1;
                }
            } else if (native_off == 0) {
                size_t tail = (size_t)jbmx_off + jbmx_need;
                if (tail < fsize) {
                    free(buf);
                    fprintf(stderr, "flvm: invalid SCHM section\n");
                    return -1;
                }
            }
        }
    }
    if (out->var_slots > (uint32_t)FLAT_MAX_VARS) {
        free(buf);
        fprintf(stderr, "flvm: var_slots %u exceeds FLAT_MAX_VARS (%d)\n",
                (unsigned)out->var_slots, FLAT_MAX_VARS);
        return -1;
    }
    if (out->format_version >= 13) {
        header_size = FLAT_FB_HEADER_SIZE_V13;
    } else if (out->format_version >= 11) {
        header_size = FLAT_FB_HEADER_SIZE_V11;
    } else if (out->format_version >= 6) {
        header_size = FLAT_FB_HEADER_SIZE;
    } else if (out->format_version >= 5) {
        header_size = FLAT_FB_HEADER_SIZE_V5;
    } else if (out->format_version >= 4) {
        header_size = FLAT_FB_HEADER_SIZE_V4;
    } else {
        header_size = FLAT_FB_HEADER_SIZE_V3;
    }
    dir_offset = header_size;

    if (count == 0) {
        free(buf);
        fprintf(stderr, "flvm: block_count is zero\n");
        return -1;
    }

    dir_bytes = (size_t)count * sizeof(FlatBlockEntry);
    if (header_size + dir_bytes > fsize) {
        free(buf);
        fprintf(stderr, "flvm: truncated block directory\n");
        return -1;
    }

    blocks = calloc(count, sizeof(FlatBlockEntry));
    if (!blocks) {
        free(buf);
        return -1;
    }

    for (i = 0; i < count; i++) {
        const uint8_t *ent = buf + dir_offset + i * 8;
        blocks[i].block_id = read_u32_le(ent);
        blocks[i].offset = read_u32_le(ent + 4);
        if (blocks[i].offset >= fsize) {
            free(blocks);
            free(buf);
            fprintf(stderr, "flvm: block offset out of range\n");
            return -1;
        }
    }

    if (native_off != 0) {
        if (native_off >= fsize) {
            free(blocks);
            free(buf);
            fprintf(stderr, "flvm: native section offset out of range\n");
            return -1;
        }
        if (flat_fb_parse_native_section(buf + native_off, fsize - native_off,
                                         out->optional_natives, FGIR_MAX_OPTIONAL_NATIVES,
                                         &out->optional_native_count) != 0) {
            free(blocks);
            free(buf);
            fprintf(stderr, "flvm: invalid optional native manifest\n");
            return -1;
        }
    }

    out->data = buf;
    out->size = fsize;
    out->blocks = blocks;
    out->block_count = count;
    return 0;
}

int flat_fb_load_buffer(const uint8_t *data, size_t len, FlatBytecode *out) {
    uint8_t *buf;

    if (!data || !out || len < FLAT_FB_MAGIC_SIZE + 2) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    buf = malloc(len);
    if (!buf) {
        return -1;
    }
    memcpy(buf, data, len);
    return flat_fb_parse_loaded(buf, len, out);
}

int flat_fb_load_file(const char *path, FlatBytecode *out) {
    FILE *f;
    long fsize;
    uint8_t *buf = NULL;

    if (!path || !out) {
        return -1;
    }
    memset(out, 0, sizeof *out);

    f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "flvm: cannot open %s\n", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    fsize = ftell(f);
    if (fsize < 0) {
        fclose(f);
        return -1;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    if ((size_t)fsize < FLAT_FB_MAGIC_SIZE + 2) {
        fprintf(stderr, "flvm: file too small (%s)\n", path);
        fclose(f);
        return -1;
    }
    buf = malloc((size_t)fsize);
    if (!buf) {
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)fsize, f) != (size_t)fsize) {
        free(buf);
        fclose(f);
        fprintf(stderr, "flvm: read error (%s)\n", path);
        return -1;
    }
    fclose(f);

    if (flat_fb_parse_loaded(buf, (size_t)fsize, out) != 0) {
        fprintf(stderr, "flvm: invalid bytecode (%s)\n", path);
        return -1;
    }
    return 0;
}

size_t flat_fb_jbmx_section_size(uint16_t block_count) {
    return 4u + 2u + (size_t)block_count * 4u;
}

int flat_fb_write_jbmx_section(FILE *f, uint16_t block_count, const uint32_t *limits) {
    uint32_t magic = FLAT_FB_JBMX_MAGIC;
    size_t i;

    if (!f || (block_count > 0 && !limits)) {
        return -1;
    }
    if (write_bytes(f, &magic, 4) != 0 || write_bytes(f, &block_count, 2) != 0) {
        return -1;
    }
    for (i = 0; i < (size_t)block_count; i++) {
        uint32_t lim = limits ? limits[i] : 0u;
        if (write_bytes(f, &lim, 4) != 0) {
            return -1;
        }
    }
    return 0;
}

int flat_fb_parse_jbmx_section(const uint8_t *sec, size_t sec_len, uint16_t block_count,
                               uint32_t **limits_out) {
    uint32_t magic;
    uint16_t n;
    size_t need;
    size_t i;
    uint32_t *lim = NULL;

    if (!limits_out) {
        return -1;
    }
    *limits_out = NULL;
    if (sec_len < 6) {
        return -1;
    }
    magic = read_u32_le(sec);
    if (magic != FLAT_FB_JBMX_MAGIC) {
        return -1;
    }
    n = read_u16_le(sec + 4);
    if (n != block_count) {
        return -1;
    }
    need = 6u + (size_t)n * 4u;
    if (sec_len < need) {
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    lim = calloc((size_t)n, sizeof(uint32_t));
    if (!lim) {
        return -1;
    }
    for (i = 0; i < (size_t)n; i++) {
        lim[i] = read_u32_le(sec + 6 + i * 4);
    }
    *limits_out = lim;
    return 0;
}

size_t flat_fb_plin_section_size(uint32_t site_count, const FlatPanicSite *sites) {
    size_t n = 8; /* magic + count */
    uint32_t i;

    (void)sites;
    for (i = 0; i < site_count; i++) {
        size_t ll = strlen(sites[i].loc);
        if (ll == 0 || ll >= FLAT_PANIC_LOC_MAX) {
            return 0;
        }
        n += 4 + 2 + ll;
    }
    return n;
}

int flat_fb_write_plin_section(FILE *f, uint32_t site_count, const FlatPanicSite *sites) {
    uint32_t magic = FLAT_FB_PLIN_MAGIC;
    uint32_t i;

    if (!f) {
        return -1;
    }
    if (write_bytes(f, &magic, 4) != 0 || write_bytes(f, &site_count, 4) != 0) {
        return -1;
    }
    for (i = 0; i < site_count; i++) {
        size_t ll = strlen(sites[i].loc);
        uint16_t ulen;

        if (ll == 0 || ll >= FLAT_PANIC_LOC_MAX) {
            return -1;
        }
        ulen = (uint16_t)ll;
        if (write_bytes(f, &sites[i].ip, 4) != 0 || write_bytes(f, &ulen, 2) != 0 ||
            write_bytes(f, sites[i].loc, ll) != 0) {
            return -1;
        }
    }
    return 0;
}

int flat_fb_panic_loc_at_ip(const FlatBytecode *bc, uint32_t ip, char *out, size_t out_sz) {
    const FlatPanicSite *best = NULL;
    uint32_t i;

    if (!out || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    if (!bc || !bc->panic_sites || bc->panic_site_count == 0) {
        return 0;
    }
    for (i = 0; i < bc->panic_site_count; i++) {
        if (bc->panic_sites[i].ip <= ip) {
            best = &bc->panic_sites[i];
        } else {
            break;
        }
    }
    if (best && best->loc[0]) {
        snprintf(out, out_sz, "%s", best->loc);
    }
    return 0;
}

int flat_fb_clone(const FlatBytecode *src, FlatBytecode *dst) {
    if (!src || !dst) {
        return -1;
    }
    memset(dst, 0, sizeof *dst);
    dst->format_version = src->format_version;
    dst->size = src->size;
    dst->code_size = src->code_size;
    dst->block_count = src->block_count;
    dst->var_slots = src->var_slots;
    dst->optional_native_count = src->optional_native_count;
    memcpy(dst->optional_natives, src->optional_natives, sizeof dst->optional_natives);
    dst->native_unit_count = src->native_unit_count;
    dst->function_count = src->function_count;
    dst->panic_site_count = src->panic_site_count;
    dst->schemas = src->schemas;
    dst->runtime_limits = src->runtime_limits;
    dst->runtime_limits_mask = src->runtime_limits_mask;

    if (src->data && src->size > 0) {
        dst->data = (uint8_t *)malloc(src->size);
        if (!dst->data) {
            return -1;
        }
        memcpy(dst->data, src->data, src->size);
    }
    if (src->block_count > 0 && src->blocks) {
        size_t n = (size_t)src->block_count * sizeof(*src->blocks);
        dst->blocks = (FlatBlockEntry *)malloc(n);
        if (!dst->blocks) {
            goto fail;
        }
        memcpy(dst->blocks, src->blocks, n);
    }
    if (src->block_count > 0 && src->block_labels) {
        size_t n = (size_t)src->block_count * sizeof(*src->block_labels);
        dst->block_labels = (char (*)[FGIR_MAX_LABEL])malloc(n);
        if (!dst->block_labels) {
            goto fail;
        }
        memcpy(dst->block_labels, src->block_labels, n);
    }
    if (src->block_count > 0 && src->block_params) {
        size_t n = (size_t)src->block_count * sizeof(*src->block_params);
        dst->block_params = (FlatFbBlockParams *)malloc(n);
        if (!dst->block_params) {
            goto fail;
        }
        memcpy(dst->block_params, src->block_params, n);
    }
    if (src->native_unit_count > 0 && src->native_units) {
        size_t n = (size_t)src->native_unit_count * sizeof(*src->native_units);
        dst->native_units = (FlatFbNativeUnit *)malloc(n);
        if (!dst->native_units) {
            goto fail;
        }
        memcpy(dst->native_units, src->native_units, n);
    }
    if (src->block_count > 0 && src->block_native_unit) {
        size_t n = (size_t)src->block_count;
        dst->block_native_unit = (uint8_t *)malloc(n);
        if (!dst->block_native_unit) {
            goto fail;
        }
        memcpy(dst->block_native_unit, src->block_native_unit, n);
    }
    if (src->function_count > 0 && src->functions) {
        size_t n = (size_t)src->function_count * sizeof(*src->functions);
        dst->functions = (FlatFbFunctionEntry *)malloc(n);
        if (!dst->functions) {
            goto fail;
        }
        memcpy(dst->functions, src->functions, n);
    }
    if (src->block_count > 0 && src->jump_block_entry_max) {
        size_t n = (size_t)src->block_count * sizeof(*src->jump_block_entry_max);
        dst->jump_block_entry_max = (uint32_t *)malloc(n);
        if (!dst->jump_block_entry_max) {
            goto fail;
        }
        memcpy(dst->jump_block_entry_max, src->jump_block_entry_max, n);
    }
    if (src->panic_site_count > 0 && src->panic_sites) {
        size_t n = (size_t)src->panic_site_count * sizeof(*src->panic_sites);
        dst->panic_sites = (FlatPanicSite *)malloc(n);
        if (!dst->panic_sites) {
            goto fail;
        }
        memcpy(dst->panic_sites, src->panic_sites, n);
    }
    return 0;
fail:
    flat_fb_free(dst);
    return -1;
}

int flat_fb_duplicate(const FlatBytecode *src, FlatBytecode *dst) {
    if (!src || !dst) {
        return -1;
    }
    if (src->data && src->size >= 4 && src->format_version != (int)FLAT_FB_V7_FORMAT_VERSION &&
        memcmp(src->data, FLAT_MAGIC, 4) == 0) {
        return flat_fb_load_buffer(src->data, src->size, dst);
    }
    return flat_fb_clone(src, dst);
}

void flat_fb_free(FlatBytecode *bc) {
    if (!bc) {
        return;
    }
    free(bc->data);
    free(bc->blocks);
    free(bc->block_labels);
    free(bc->block_params);
    free(bc->native_units);
    free(bc->block_native_unit);
    free(bc->jump_block_entry_max);
    free(bc->panic_sites);
    free(bc->functions);
    bc->functions = NULL;
    bc->function_count = 0;
    memset(bc, 0, sizeof *bc);
}

size_t flat_fb_ffun_section_size(uint16_t count, const FlatFbFunctionEntry *entries) {
    size_t n = 4 + 2;
    int i;

    if (count == 0 || !entries) {
        return n;
    }
    for (i = 0; i < (int)count; i++) {
        size_t nl = strlen(entries[i].name);
        int pi;
        int ri;
        uint8_t rc = entries[i].return_count;
        if (rc == 0) {
            rc = 1;
        }
        n += 2 + nl + 4 + 4 + 1 + 1;
        for (ri = 0; ri < (int)rc; ri++) {
            n += 2 + strlen(entries[i].return_names[ri]);
        }
        n += 4;
        for (pi = 0; pi < (int)entries[i].param_count; pi++) {
            n += 2 + strlen(entries[i].param_type_spec[pi]);
        }
        for (ri = 0; ri < (int)rc; ri++) {
            n += 2 + strlen(entries[i].return_type_spec_arr[ri]);
        }
        n += 1 + 2 + strlen(entries[i].def_tag_canonical);
        (void)nl;
    }
    return n;
}

int flat_fb_write_ffun_section(FILE *f, uint16_t count, const FlatFbFunctionEntry *entries) {
    uint32_t magic = FLAT_FB_FFUN_MAGIC;
    int i;
    int pi;

    if (!f || (count > 0 && !entries)) {
        return -1;
    }
    for (i = 0; i < (int)count; i++) {
        if (entries[i].param_count > FGIR_MAX_FUNC_PARAMS ||
            entries[i].return_count > FGIR_MAX_FUNC_RETURNS) {
            return -1;
        }
    }
    if (write_bytes(f, &magic, 4) != 0 || write_bytes(f, &count, 2) != 0) {
        return -1;
    }
    for (i = 0; i < (int)count; i++) {
        uint16_t nl = (uint16_t)strlen(entries[i].name);
        uint8_t rc = entries[i].return_count;
        int ri;
        if (rc == 0) {
            rc = 1;
        }
        if (write_bytes(f, &nl, 2) != 0 || write_bytes(f, entries[i].name, nl) != 0) {
            return -1;
        }
        if (write_bytes(f, &entries[i].impl_block_id, 4) != 0 ||
            write_bytes(f, &entries[i].executor_block_id, 4) != 0) {
            return -1;
        }
        {
            uint8_t pc = entries[i].param_count;
            if (write_bytes(f, &pc, 1) != 0) {
                return -1;
            }
        }
        if (write_bytes(f, &rc, 1) != 0) {
            return -1;
        }
        for (ri = 0; ri < (int)rc; ri++) {
            uint16_t rnl = (uint16_t)strlen(entries[i].return_names[ri]);
            if (write_bytes(f, &rnl, 2) != 0 || write_bytes(f, entries[i].return_names[ri], rnl) != 0) {
                return -1;
            }
        }
        if (write_bytes(f, &entries[i].func_vcx_slots, 4) != 0) {
            return -1;
        }
        for (pi = 0; pi < (int)entries[i].param_count; pi++) {
            uint16_t tl = (uint16_t)strlen(entries[i].param_type_spec[pi]);
            if (write_bytes(f, &tl, 2) != 0) {
                return -1;
            }
            if (tl > 0 && write_bytes(f, entries[i].param_type_spec[pi], tl) != 0) {
                return -1;
            }
        }
        for (ri = 0; ri < (int)rc; ri++) {
            uint16_t rtl = (uint16_t)strlen(entries[i].return_type_spec_arr[ri]);
            if (write_bytes(f, &rtl, 2) != 0) {
                return -1;
            }
            if (rtl > 0 && write_bytes(f, entries[i].return_type_spec_arr[ri], rtl) != 0) {
                return -1;
            }
        }
        {
            uint8_t th = entries[i].def_tag_has_section;
            uint16_t tgl = (uint16_t)strlen(entries[i].def_tag_canonical);
            if (write_bytes(f, &th, 1) != 0) {
                return -1;
            }
            if (write_bytes(f, &tgl, 2) != 0) {
                return -1;
            }
            if (tgl > 0 && write_bytes(f, entries[i].def_tag_canonical, tgl) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

int flat_fb_write_min_ok(const char *path) {
    FILE *f;
    const uint8_t magic[4] = { 'F', 'L', 'A', 'T' };
    const uint8_t sentinel[1] = { FLAT_FB_SENTINEL };
    const uint8_t version[1] = { FLAT_FB_FORMAT_VERSION };
    const uint8_t count[2] = { 1, 0 };
    const uint8_t native_off[4] = { 0, 0, 0, 0 };
    const uint8_t var_slots[4] = { 0, 0, 0, 0 };
    const uint8_t labels_off_bytes[4] = { 58, 0, 0, 0 };
    const uint8_t fnun_off_bytes[4] = { 71, 0, 0, 0 };
    const uint8_t ffun_off_bytes[4] = { 81, 0, 0, 0 };
    const uint8_t schm_off_bytes[4] = { 87, 0, 0, 0 };
    const uint8_t jbmx_off_bytes[4] = { 93, 0, 0, 0 };
    const uint8_t plin_off_bytes[4] = { 50, 0, 0, 0 };
    const uint8_t dir[8] = { 0, 0, 0, 0, 48, 0, 0, 0 };
    const uint32_t plin_magic = FLAT_FB_PLIN_MAGIC;
    const uint32_t plin_count = 0;
    const uint8_t code[2] = { OP_OK, 0 };
    const uint32_t blbl_magic = FLAT_FB_LABEL_MAGIC;
    const uint16_t blbl_count = 1;
    const uint16_t main_len = 5;
    const char main_label[] = "#main";
    const uint32_t fnun_magic = FLAT_FB_FNUN_MAGIC;
    const uint16_t unit_count = 1;
    const uint8_t zero_decl = 0;
    const uint16_t block_count = 1;
    const uint8_t block_unit = 0;
    const uint32_t ffun_magic = FLAT_FB_FFUN_MAGIC;
    const uint16_t ffun_count = 0;
    const uint32_t schm_magic = FLAT_FB_SCHM_MAGIC;
    const uint16_t schm_count = 0;
    const uint32_t jbmx_magic = FLAT_FB_JBMX_MAGIC;
    const uint32_t bpar_magic = FLAT_FB_BPAR_MAGIC;
    const uint32_t jbmx_limit = 0;

    f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "mkfb: cannot write %s\n", path);
        return -1;
    }
    if (write_bytes(f, magic, 4) != 0 || write_bytes(f, sentinel, 1) != 0 ||
        write_bytes(f, version, 1) != 0 || write_bytes(f, count, 2) != 0 ||
        write_bytes(f, native_off, 4) != 0 || write_bytes(f, var_slots, 4) != 0 ||
        write_bytes(f, labels_off_bytes, 4) != 0 || write_bytes(f, fnun_off_bytes, 4) != 0 ||
        write_bytes(f, ffun_off_bytes, 4) != 0 || write_bytes(f, schm_off_bytes, 4) != 0 ||
        write_bytes(f, jbmx_off_bytes, 4) != 0 || write_bytes(f, plin_off_bytes, 4) != 0 ||
        write_bytes(f, dir, 8) != 0 || write_bytes(f, code, 2) != 0 ||
        write_bytes(f, &plin_magic, 4) != 0 || write_bytes(f, &plin_count, 4) != 0 ||
        write_bytes(f, &blbl_magic, 4) != 0 ||
        write_bytes(f, &blbl_count, 2) != 0 || write_bytes(f, &main_len, 2) != 0 ||
        write_bytes(f, main_label, main_len) != 0 || write_bytes(f, &fnun_magic, 4) != 0 ||
        write_bytes(f, &unit_count, 2) != 0 || write_bytes(f, &zero_decl, 1) != 0 ||
        write_bytes(f, &block_count, 2) != 0 || write_bytes(f, &block_unit, 1) != 0 ||
        write_bytes(f, &ffun_magic, 4) != 0 || write_bytes(f, &ffun_count, 2) != 0 ||
        write_bytes(f, &schm_magic, 4) != 0 || write_bytes(f, &schm_count, 2) != 0 ||
        write_bytes(f, &jbmx_magic, 4) != 0 || write_bytes(f, &blbl_count, 2) != 0 ||
        write_bytes(f, &jbmx_limit, 4) != 0 || write_bytes(f, &bpar_magic, 4) != 0 ||
        write_bytes(f, &blbl_count, 2) != 0 || write_bytes(f, &zero_decl, 1) != 0) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}


