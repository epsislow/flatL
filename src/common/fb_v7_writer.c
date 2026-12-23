#include "fb_format.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- FB7 v1 container writer (format byte 15) ---------------- */

typedef struct {
    FlatFbV7Section section;
    uint64_t offset;
} FlatFbV7WriteEntry;

static void fb7_put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void fb7_put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void fb7_put_u64le(uint8_t *p, uint64_t v) {
    fb7_put_u32le(p, (uint32_t)(v & UINT64_C(0xffffffff)));
    fb7_put_u32le(p + 4, (uint32_t)(v >> 32));
}

static int fb7_fourcc_cmp(const char a[4], const char b[4]) {
    int i;
    for (i = 0; i < 4; i++) {
        unsigned char av = (unsigned char)a[i];
        unsigned char bv = (unsigned char)b[i];
        if (av < bv) return -1;
        if (av > bv) return 1;
    }
    return 0;
}

static int fb7_section_known(const char id[4]) {
    static const char known[][4] = {
        {'B','P','A','R'}, {'B','L','B','L'}, {'C','O','D','E'},
        {'F','F','U','N'}, {'F','N','A','T'}, {'F','N','U','N'}, {'J','B','M','X'},
        {'P','L','I','N'}, {'S','C','H','M'}
    };
    size_t i;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (memcmp(id, known[i], 4) == 0) return 1;
    }
    return 0;
}

static int fb7_write_zeros(FILE *f, uint64_t count) {
    static const uint8_t zeros[8] = {0};
    while (count != 0) {
        size_t n = count > sizeof(zeros) ? sizeof(zeros) : (size_t)count;
        if (fwrite(zeros, 1, n, f) != n) return -1;
        count -= n;
    }
    return 0;
}

int flat_fb_v7_write_container(FILE *f, uint16_t block_count, uint32_t var_slots,
                               const FlatFbV7Section *sections, uint16_t section_count) {
    FlatFbV7WriteEntry *entries = NULL;
    uint8_t header[FLAT_FB_V7_HEADER_SIZE];
    uint8_t *directory = NULL;
    uint64_t dir_end, cursor, file_size;
    uint16_t i, j;
    int have_code = 0;
    long start;
    int rc = -1;

    if (!f || !sections || section_count == 0 || block_count == 0 ||
        var_slots > FLAT_MAX_VARS) return -1;
    start = ftell(f);
    if (start != 0) return -1;
    dir_end = FLAT_FB_V7_HEADER_SIZE +
              (uint64_t)section_count * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE;
    if (dir_end > UINT64_MAX - 7u) return -1;
    cursor = (dir_end + 7u) & ~UINT64_C(7);

    entries = (FlatFbV7WriteEntry *)calloc(section_count, sizeof(*entries));
    directory = (uint8_t *)calloc(section_count, FLAT_FB_V7_DIRECTORY_ENTRY_SIZE);
    if (!entries || !directory) goto done;

    for (i = 0; i < section_count; i++) {
        const FlatFbV7Section *src = &sections[i];
        {
            int k;
            for (k = 0; k < 4; k++) {
                unsigned char ch = (unsigned char)src->id[k];
                if (ch < 0x20u || ch > 0x7eu) goto done;
            }
        }
        if ((src->flags & ~FLAT_FB_V7_SECTION_REQUIRED) != 0 ||
            src->length == 0 || !src->data ||
            src->length > (uint64_t)SIZE_MAX || cursor > UINT64_MAX - src->length) goto done;
        if (memcmp(src->id, FLAT_FB_V7_SECTION_CODE, 4) == 0) {
            if (have_code || src->flags != FLAT_FB_V7_SECTION_REQUIRED) goto done;
            have_code = 1;
        } else if (fb7_section_known(src->id)) {
            /* v2 registry marks every currently-known metadata section optional. */
            if (src->flags != 0) goto done;
        } else if (src->flags != 0) {
            /* Unknown required sections cannot be emitted by this writer. */
            goto done;
        }
        entries[i].section = *src;
    }
    if (!have_code) goto done;

    /* Canonical ascending FourCC order; insertion sort is sufficient (<= 65535). */
    for (i = 1; i < section_count; i++) {
        FlatFbV7WriteEntry item = entries[i];
        j = i;
        while (j > 0 && fb7_fourcc_cmp(entries[j - 1].section.id, item.section.id) > 0) {
            entries[j] = entries[j - 1];
            j--;
        }
        entries[j] = item;
    }
    for (i = 1; i < section_count; i++) {
        if (fb7_fourcc_cmp(entries[i - 1].section.id, entries[i].section.id) == 0) goto done;
    }

    for (i = 0; i < section_count; i++) {
        entries[i].offset = cursor;
        if (entries[i].section.length > UINT64_MAX - cursor) goto done;
        cursor += entries[i].section.length;
        if (i + 1u < section_count) {
            if (cursor > UINT64_MAX - 7u) goto done;
            cursor = (cursor + 7u) & ~UINT64_C(7);
        }
    }
    file_size = cursor;
    if (file_size > (uint64_t)SIZE_MAX) goto done;

    memset(header, 0, sizeof(header));
    memcpy(header, "FLAT", 4);
    header[4] = FLAT_FB_SENTINEL;
    header[5] = FLAT_FB_V7_FORMAT_VERSION;
    fb7_put_u16le(header + 6, FLAT_FB_V7_HEADER_SIZE);
    fb7_put_u32le(header + 8, 0);
    fb7_put_u16le(header + 12, block_count);
    fb7_put_u16le(header + 14, section_count);
    fb7_put_u32le(header + 16, var_slots);
    fb7_put_u64le(header + 20, FLAT_FB_V7_HEADER_SIZE);
    fb7_put_u64le(header + 28, file_size);
    fb7_put_u32le(header + 36, 0);

    for (i = 0; i < section_count; i++) {
        uint8_t *entry = directory + (size_t)i * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE;
        memcpy(entry, entries[i].section.id, 4);
        fb7_put_u32le(entry + 4, entries[i].section.flags);
        fb7_put_u64le(entry + 8, entries[i].offset);
        fb7_put_u64le(entry + 16, entries[i].section.length);
    }

    if (fwrite(header, 1, sizeof(header), f) != sizeof(header) ||
        fwrite(directory, 1, (size_t)section_count * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE, f) !=
            (size_t)section_count * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE) goto done;
    cursor = dir_end;
    if (fb7_write_zeros(f, entries[0].offset - cursor) != 0) goto done;
    cursor = entries[0].offset;
    for (i = 0; i < section_count; i++) {
        if (cursor > entries[i].offset) goto done;
        if (fb7_write_zeros(f, entries[i].offset - cursor) != 0) goto done;
        cursor = entries[i].offset;
        if (fwrite(entries[i].section.data, 1, (size_t)entries[i].section.length, f) !=
            (size_t)entries[i].section.length) goto done;
        cursor += entries[i].section.length;
    }
    if (fflush(f) != 0) goto done;
    rc = 0;

done:
    free(entries);
    free(directory);
    return rc;
}
