#include "fb_format.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned get_u32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}
static unsigned long long get_u64(const unsigned char *p) {
    return (unsigned long long)get_u32(p) | ((unsigned long long)get_u32(p + 4) << 32);
}
static void put_u32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}
static void put_u64(unsigned char *p, unsigned long long v) {
    put_u32(p, (unsigned)v); put_u32(p + 4, (unsigned)(v >> 32));
}

static unsigned char *make_image(size_t *size_out) {
    static const unsigned char code[] = {0x10, 0x20, 0x30};
    static const unsigned char meta[] = {0xa1, 0xb2};
    FlatFbV7Section sections[2];
    FILE *f = tmpfile();
    long n;
    unsigned char *buf;
    assert(f != NULL);
    memset(sections, 0, sizeof(sections));
    memcpy(sections[0].id, "CODE", 4);
    sections[0].flags = FLAT_FB_V7_SECTION_REQUIRED;
    sections[0].data = code;
    sections[0].length = sizeof(code);
    memcpy(sections[1].id, "BLBL", 4);
    sections[1].data = meta;
    sections[1].length = sizeof(meta);
    assert(flat_fb_v7_write_container(f, 2, 9, sections, 2) == 0);
    assert(fflush(f) == 0 && fseek(f, 0, SEEK_END) == 0);
    n = ftell(f); assert(n > 0);
    assert(fseek(f, 0, SEEK_SET) == 0);
    buf = (unsigned char *)malloc((size_t)n); assert(buf != NULL);
    assert(fread(buf, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    *size_out = (size_t)n;
    return buf;
}

int main(void) {
    size_t len;
    unsigned char *image = make_image(&len);
    FlatFbV7Container parsed;
    const FlatFbV7SectionView *code, *blbl;
    unsigned char *bad;

    memset(&parsed, 0, sizeof(parsed));
    assert(flat_fb_v7_parse_container(image, len, &parsed) == 0);
    assert(parsed.block_count == 2 && parsed.section_count == 2 && parsed.var_slots == 9);
    assert(parsed.file_size == len);
    code = flat_fb_v7_find_section(&parsed, "CODE");
    blbl = flat_fb_v7_find_section(&parsed, "BLBL");
    assert(code && code->flags == FLAT_FB_V7_SECTION_REQUIRED && code->length == 3);
    assert(code->data[0] == 0x10 && code->data[2] == 0x30);
    assert(blbl && blbl->flags == 0 && blbl->length == 2);
    assert(flat_fb_v7_find_section(&parsed, "MISS") == NULL);
    flat_fb_v7_free_container(&parsed);

    /* Reject truncated and extended images. */
    assert(flat_fb_v7_parse_container(image, len - 1, &parsed) == -1);
    bad = (unsigned char *)malloc(len + 1); assert(bad != NULL);
    memcpy(bad, image, len); bad[len] = 0;
    assert(flat_fb_v7_parse_container(bad, len + 1, &parsed) == -1);
    free(bad);

    /* Header flags, reserved bytes, counts and directory offset are strict. */
    bad = (unsigned char *)malloc(len); assert(bad != NULL);
    memcpy(bad, image, len); put_u32(bad + 8, 1);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    memcpy(bad, image, len); put_u32(bad + 36, 1);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    memcpy(bad, image, len); put_u64(bad + 20, 41);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    memcpy(bad, image, len); put_u64(bad + 28, len - 1);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);

    /* Directory ordering/uniqueness, required flags and bounds. */
    memcpy(bad, image, len);
    { unsigned char tmp[24]; memcpy(tmp, bad + 40, 24); memcpy(bad + 40, bad + 64, 24); memcpy(bad + 64, tmp, 24); }
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    memcpy(bad, image, len); put_u64(bad + 48, get_u64(bad + 72));
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    memcpy(bad, image, len); put_u32(bad + 44, FLAT_FB_V7_SECTION_REQUIRED);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1); /* BLBL is optional. */
    memcpy(bad, image, len); put_u64(bad + 56, (unsigned long long)len + 1);
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);

    /* Unknown optional sections are safely exposed/skippable; required ones fail. */
    {
        static const unsigned char code[] = {0x44};
        static const unsigned char ext[] = {0x55};
        FlatFbV7Section sections[2];
        FILE *f = tmpfile();
        long n;
        unsigned char *unknown_image;
        memset(sections, 0, sizeof(sections));
        memcpy(sections[0].id, "CODE", 4);
        sections[0].flags = FLAT_FB_V7_SECTION_REQUIRED;
        sections[0].data = code; sections[0].length = sizeof(code);
        memcpy(sections[1].id, "XTRA", 4);
        sections[1].data = ext; sections[1].length = sizeof(ext);
        assert(f != NULL && flat_fb_v7_write_container(f, 1, 0, sections, 2) == 0);
        assert(fflush(f) == 0 && fseek(f, 0, SEEK_END) == 0);
        n = ftell(f); assert(n > 0 && fseek(f, 0, SEEK_SET) == 0);
        unknown_image = (unsigned char *)malloc((size_t)n); assert(unknown_image != NULL);
        assert(fread(unknown_image, 1, (size_t)n, f) == (size_t)n);
        fclose(f);
        assert(flat_fb_v7_parse_container(unknown_image, (size_t)n, &parsed) == 0);
        assert(flat_fb_v7_find_section(&parsed, "XTRA") != NULL);
        flat_fb_v7_free_container(&parsed);
        /* XTRA is the second directory entry. */
        put_u32(unknown_image + 40 + 24 + 4, FLAT_FB_V7_SECTION_REQUIRED);
        assert(flat_fb_v7_parse_container(unknown_image, (size_t)n, &parsed) == -1);
        free(unknown_image);
    }

    /* Padding must be zero. In this image BLBL ends at 90 and CODE starts at 96. */
    memcpy(bad, image, len); bad[90] = 0x7f;
    assert(flat_fb_v7_parse_container(bad, len, &parsed) == -1);
    free(bad);
    free(image);
    return 0;
}
