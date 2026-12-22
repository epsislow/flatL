#include "fb_format.h"

#include <stdlib.h>
#include <string.h>

static uint16_t fb7_get_u16le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t fb7_get_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t fb7_get_u64le(const uint8_t *p) {
    return (uint64_t)fb7_get_u32le(p) | ((uint64_t)fb7_get_u32le(p + 4) << 32);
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
        {'F','F','U','N'}, {'F','N','U','N'}, {'J','B','M','X'},
        {'P','L','I','N'}, {'S','C','H','M'}
    };
    size_t i;
    for (i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (memcmp(id, known[i], 4) == 0) return 1;
    }
    return 0;
}

static int fb7_bytes_zero(const uint8_t *p, uint64_t n) {
    uint64_t i;
    for (i = 0; i < n; i++) if (p[(size_t)i] != 0) return 0;
    return 1;
}

void flat_fb_v7_free_container(FlatFbV7Container *container) {
    if (!container) return;
    free(container->sections);
    memset(container, 0, sizeof(*container));
}

const FlatFbV7SectionView *flat_fb_v7_find_section(const FlatFbV7Container *container,
                                                   const char id[4]) {
    uint16_t lo = 0, hi;
    if (!container || !id || !container->sections) return NULL;
    hi = container->section_count;
    while (lo < hi) {
        uint16_t mid = (uint16_t)(lo + (uint16_t)((hi - lo) / 2));
        int cmp = fb7_fourcc_cmp(container->sections[mid].id, id);
        if (cmp == 0) return &container->sections[mid];
        if (cmp < 0) lo = (uint16_t)(mid + 1u);
        else hi = mid;
    }
    return NULL;
}

int flat_fb_v7_parse_container(const uint8_t *data, size_t len, FlatFbV7Container *out) {
    uint16_t block_count, section_count, i;
    uint32_t var_slots;
    uint64_t directory_offset, file_size, directory_bytes, directory_end;
    uint64_t previous_end;
    FlatFbV7Container parsed;
    int have_code = 0;

    if (!out) return -1;
    memset(out, 0, sizeof(*out));
    memset(&parsed, 0, sizeof(parsed));

    /* 1. Validate the fixed header before trusting any count or offset. */
    if (!data || len < FLAT_FB_V7_HEADER_SIZE ||
        memcmp(data, "FLAT", 4) != 0 || data[4] != FLAT_FB_SENTINEL ||
        data[5] != FLAT_FB_V7_FORMAT_VERSION ||
        fb7_get_u16le(data + 6) != FLAT_FB_V7_HEADER_SIZE ||
        fb7_get_u32le(data + 8) != 0 || fb7_get_u32le(data + 36) != 0) return -1;

    block_count = fb7_get_u16le(data + 12);
    section_count = fb7_get_u16le(data + 14);
    var_slots = fb7_get_u32le(data + 16);
    directory_offset = fb7_get_u64le(data + 20);
    file_size = fb7_get_u64le(data + 28);

    /* 2–3. Exact file length and implementation limits. */
    if (file_size != (uint64_t)len || block_count == 0 || section_count == 0 ||
        var_slots > FLAT_MAX_VARS) return -1;

    /* 4. Directory must immediately follow the fixed header. */
    if (directory_offset != FLAT_FB_V7_HEADER_SIZE ||
        (uint64_t)section_count > (UINT64_MAX - directory_offset) /
                                  FLAT_FB_V7_DIRECTORY_ENTRY_SIZE) return -1;
    directory_bytes = (uint64_t)section_count * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE;
    directory_end = directory_offset + directory_bytes;
    if (directory_end > file_size || directory_end > (uint64_t)SIZE_MAX) return -1;

    parsed.sections = (FlatFbV7SectionView *)calloc(section_count, sizeof(*parsed.sections));
    if (!parsed.sections) return -1;
    parsed.block_count = block_count;
    parsed.section_count = section_count;
    parsed.var_slots = var_slots;
    parsed.file_size = file_size;

    /* 5–6. Validate entries in canonical ID order and validate every byte range. */
    if (directory_end > UINT64_MAX - 7u) goto fail;
    previous_end = (directory_end + 7u) & ~UINT64_C(7);
    if (previous_end > file_size || !fb7_bytes_zero(data + (size_t)directory_end,
                                                     previous_end - directory_end)) goto fail;

    for (i = 0; i < section_count; i++) {
        const uint8_t *entry = data + (size_t)directory_offset +
                               (size_t)i * FLAT_FB_V7_DIRECTORY_ENTRY_SIZE;
        FlatFbV7SectionView *view = &parsed.sections[i];
        uint64_t end;
        int k;

        memcpy(view->id, entry, 4);
        for (k = 0; k < 4; k++) {
            unsigned char ch = (unsigned char)view->id[k];
            if (ch < 0x20u || ch > 0x7eu) goto fail;
        }
        view->flags = fb7_get_u32le(entry + 4);
        view->offset = fb7_get_u64le(entry + 8);
        view->length = fb7_get_u64le(entry + 16);

        if ((view->flags & ~FLAT_FB_V7_SECTION_REQUIRED) != 0 || view->length == 0 ||
            (view->offset & UINT64_C(7)) != 0 || view->offset != previous_end ||
            view->offset > file_size || view->length > file_size - view->offset) goto fail;
        if (i != 0 && fb7_fourcc_cmp(parsed.sections[i - 1].id, view->id) >= 0) goto fail;

        if (memcmp(view->id, FLAT_FB_V7_SECTION_CODE, 4) == 0) {
            if (have_code || view->flags != FLAT_FB_V7_SECTION_REQUIRED) goto fail;
            have_code = 1;
        } else if (fb7_section_known(view->id)) {
            if (view->flags != 0) goto fail;
        } else if (view->flags & FLAT_FB_V7_SECTION_REQUIRED) {
            /* Unknown required sections cannot be interpreted safely. */
            goto fail;
        }

        if (!fb7_bytes_zero(data + (size_t)previous_end, view->offset - previous_end)) goto fail;
        end = view->offset + view->length; /* Safe after the subtraction bound above. */
        view->data = data + (size_t)view->offset;
        previous_end = end;
        if (i + 1u < section_count) {
            uint64_t aligned_end;
            if (previous_end > UINT64_MAX - 7u) goto fail;
            aligned_end = (previous_end + 7u) & ~UINT64_C(7);
            if (aligned_end > file_size ||
                !fb7_bytes_zero(data + (size_t)previous_end, aligned_end - previous_end)) goto fail;
            previous_end = aligned_end;
        }
    }

    /* 7. Required CODE presence and exact EOF: no trailing alignment padding. */
    if (!have_code || parsed.sections[section_count - 1u].offset +
                      parsed.sections[section_count - 1u].length != file_size) goto fail;

    *out = parsed;
    return 0;

fail:
    flat_fb_v7_free_container(&parsed);
    return -1;
}
