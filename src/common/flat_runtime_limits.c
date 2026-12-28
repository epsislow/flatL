#include "flat_runtime_limits.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int32_t flat_runtime_limit_resolve(int32_t configured) {
    if (configured == FLAT_RUNTIME_LIMIT_UNLIMITED) {
        return INT32_MAX / 4;
    }
    return configured;
}

void flat_runtime_limits_clear(FlatRuntimeLimits *lim) {
    if (lim) {
        memset(lim, 0, sizeof *lim);
    }
}

static int parse_limit_value(const char *p, int32_t *out, char *err, size_t err_size) {
    char *end = NULL;
    long v;

    while (*p && isspace((unsigned char)*p)) {
        p++;
    }
    if (*p == '\0') {
        snprintf(err, err_size, "expected limit value after directive");
        return -1;
    }
    v = strtol(p, &end, 10);
    if (end == p) {
        snprintf(err, err_size, "bad limit value");
        return -1;
    }
    while (end && *end && isspace((unsigned char)*end)) {
        end++;
    }
    if (end && *end != '\0') {
        snprintf(err, err_size, "bad limit value");
        return -1;
    }
    if (v == 0 || v < FLAT_RUNTIME_LIMIT_UNLIMITED || v > INT32_MAX) {
        snprintf(err, err_size, "limit must be -1 or a positive integer");
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

typedef struct {
    const char *suffix;
    uint8_t mask_bit;
    size_t offset;
} LimitDirective;

static const LimitDirective k_limits[] = {
    {"list:maxElements", FLAT_RLIMIT_LIST_MAX_ELEMENTS,
     offsetof(FlatRuntimeLimits, list_max_elements)},
    {"list:maxLive", FLAT_RLIMIT_LIST_MAX_LIVE, offsetof(FlatRuntimeLimits, list_max_live)},
    {"obj:maxFields", FLAT_RLIMIT_OBJ_MAX_FIELDS, offsetof(FlatRuntimeLimits, obj_max_fields)},
    {"obj:maxLive", FLAT_RLIMIT_OBJ_MAX_LIVE, offsetof(FlatRuntimeLimits, obj_max_live)},
    {"string:maxInline", FLAT_RLIMIT_STRING_MAX_INLINE,
     offsetof(FlatRuntimeLimits, string_max_inline)},
    {"string:poolSlots", FLAT_RLIMIT_STRING_POOL_SLOTS,
     offsetof(FlatRuntimeLimits, string_pool_slots)},
    {"string:poolTotalBytes", FLAT_RLIMIT_STRING_POOL_TOTAL_BYTES,
     offsetof(FlatRuntimeLimits, string_pool_total_bytes)},
};

int flat_runtime_limits_parse_line(const char *line, FlatRuntimeLimits *lim, uint8_t *mask_inout,
                                   char *err, size_t err_size) {
    const char *p;
    size_t i;

    if (!line) {
        return 0;
    }
    p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (*p != '@') {
        return 0;
    }
    p++;
    for (i = 0; i < sizeof k_limits / sizeof k_limits[0]; i++) {
        size_t n = strlen(k_limits[i].suffix);
        if (strncmp(p, k_limits[i].suffix, n) != 0) {
            continue;
        }
        if (p[n] != '\0' && !isspace((unsigned char)p[n])) {
            continue;
        }
        if (!lim || !mask_inout) {
            return 1;
        }
        if (*mask_inout & k_limits[i].mask_bit) {
            snprintf(err, err_size, "duplicate @%s directive", k_limits[i].suffix);
            return -1;
        }
        {
            int32_t *field = (int32_t *)((char *)lim + k_limits[i].offset);
            if (parse_limit_value(p + n, field, err, err_size) != 0) {
                return -1;
            }
            *mask_inout = (uint8_t)(*mask_inout | k_limits[i].mask_bit);
        }
        return 1;
    }
    return 0;
}

size_t flat_fb_plmt_section_size(void) {
    return 4u + 2u + 2u + 7u * 4u;
}

int flat_fb_write_plmt_section(void *buf, size_t buf_sz, const FlatRuntimeLimits *lim,
                               uint8_t mask) {
    uint8_t *b = buf;
    const int32_t *vals;
    int i;

    if (!buf || buf_sz < flat_fb_plmt_section_size() || !lim) {
        return -1;
    }
    b[0] = (uint8_t)(FLAT_FB_PLMT_MAGIC);
    b[1] = (uint8_t)(FLAT_FB_PLMT_MAGIC >> 8);
    b[2] = (uint8_t)(FLAT_FB_PLMT_MAGIC >> 16);
    b[3] = (uint8_t)(FLAT_FB_PLMT_MAGIC >> 24);
    b[4] = (uint8_t)FLAT_FB_PLMT_VERSION;
    b[5] = 0;
    b[6] = mask;
    b[7] = 0;
    vals = &lim->list_max_elements;
    for (i = 0; i < 7; i++) {
        int32_t v = vals[i];
        size_t off = 8u + (size_t)i * 4u;
        b[off] = (uint8_t)v;
        b[off + 1] = (uint8_t)((uint32_t)v >> 8);
        b[off + 2] = (uint8_t)((uint32_t)v >> 16);
        b[off + 3] = (uint8_t)((uint32_t)v >> 24);
    }
    return 0;
}

size_t flat_fb_plmt_section_file_size(void) {
    return flat_fb_plmt_section_size();
}

int flat_fb_write_plmt_section_file(FILE *f, const FlatRuntimeLimits *lim, uint8_t mask) {
    uint8_t buf[40];

    if (!f || !lim || mask == 0) {
        return 0;
    }
    if (flat_fb_write_plmt_section(buf, sizeof buf, lim, mask) != 0) {
        return -1;
    }
    return fwrite(buf, 1, flat_fb_plmt_section_size(), f) == flat_fb_plmt_section_size() ? 0 : -1;
}

int flat_fb_parse_plmt_section(const uint8_t *sec, size_t sec_len, FlatRuntimeLimits *lim_out,
                               uint8_t *mask_out) {
    uint32_t magic;
    uint16_t ver;
    int i;

    if (!sec || !lim_out || !mask_out || sec_len < flat_fb_plmt_section_size()) {
        return -1;
    }
    magic = (uint32_t)sec[0] | ((uint32_t)sec[1] << 8) | ((uint32_t)sec[2] << 16) |
            ((uint32_t)sec[3] << 24);
    if (magic != FLAT_FB_PLMT_MAGIC) {
        return -1;
    }
    ver = (uint16_t)sec[4] | ((uint16_t)sec[5] << 8);
    if (ver != FLAT_FB_PLMT_VERSION) {
        return -1;
    }
    *mask_out = sec[6];
    flat_runtime_limits_clear(lim_out);
    for (i = 0; i < 7; i++) {
        size_t off = 8u + (size_t)i * 4u;
        int32_t v = (int32_t)((uint32_t)sec[off] | ((uint32_t)sec[off + 1] << 8) |
                              ((uint32_t)sec[off + 2] << 16) | ((uint32_t)sec[off + 3] << 24));
        ((int32_t *)lim_out)[i] = v;
    }
    return 0;
}