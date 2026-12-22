#include "fb_format.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned u16(const unsigned char *p) { return p[0] | ((unsigned)p[1] << 8); }
static unsigned u32(const unsigned char *p) { return p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24); }
static unsigned long long u64(const unsigned char *p) { return (unsigned long long)u32(p) | ((unsigned long long)u32(p+4) << 32); }
int main(void) {
    static const unsigned char code[] = {0x01, 0x02, 0x03};
    static const unsigned char meta[] = {0xaa, 0xbb};
    FlatFbV7Section sections[2];
    FILE *f = tmpfile();
    unsigned char buf[128];
    size_t n;
    assert(f != NULL);
    memset(sections, 0, sizeof(sections));
    memcpy(sections[0].id, "CODE", 4); sections[0].flags = FLAT_FB_V7_SECTION_REQUIRED;
    sections[0].data = code; sections[0].length = sizeof(code);
    memcpy(sections[1].id, "BLBL", 4); sections[1].data = meta; sections[1].length = sizeof(meta);
    assert(flat_fb_v7_write_container(f, 1, 7, sections, 2) == 0);
    assert(fflush(f) == 0 && fseek(f, 0, SEEK_SET) == 0);
    n = fread(buf, 1, sizeof(buf), f);
    assert(n == 99);
    assert(memcmp(buf, "FLAT", 4) == 0 && buf[4] == 0xff && buf[5] == 15);
    assert(u16(buf + 6) == 40 && u32(buf + 8) == 0);
    assert(u16(buf + 12) == 1 && u16(buf + 14) == 2 && u32(buf + 16) == 7);
    assert(u64(buf + 20) == 40 && u64(buf + 28) == n && u32(buf + 36) == 0);
    assert(memcmp(buf + 40, "BLBL", 4) == 0 && u64(buf + 48) == 88 && u64(buf + 56) == 2);
    assert(memcmp(buf + 64, "CODE", 4) == 0 && u32(buf + 68) == 1 && u64(buf + 72) == 96 && u64(buf + 80) == 3);
    assert(buf[88] == 0xaa && buf[89] == 0xbb && buf[90] == 0 && buf[91] == 0 && buf[92] == 0 && buf[93] == 0 && buf[94] == 0 && buf[95] == 0);
    assert(buf[96] == 0x01 && buf[97] == 0x02 && buf[98] == 0x03);
    fclose(f);

    f = tmpfile(); assert(f != NULL);
    assert(flat_fb_v7_write_container(f, 1, 0, sections, 1) == 0); /* CODE-only */
    fclose(f);
    f = tmpfile(); assert(f != NULL);
    {
        FlatFbV7Section dup[2] = {sections[0], sections[0]};
        assert(flat_fb_v7_write_container(f, 1, 0, dup, 2) == -1);
    }
    fclose(f);
    f = tmpfile(); assert(f != NULL);
    {
        FlatFbV7Section no_code = sections[1];
        assert(flat_fb_v7_write_container(f, 1, 0, &no_code, 1) == -1);
        no_code = sections[0]; no_code.length = 0;
        assert(flat_fb_v7_write_container(f, 1, 0, &no_code, 1) == -1);
        no_code = sections[0]; memcpy(no_code.id, "ZZZZ", 4);
        no_code.flags = FLAT_FB_V7_SECTION_REQUIRED;
        assert(flat_fb_v7_write_container(f, 1, 0, &no_code, 1) == -1);
        no_code.flags = 0; /* unknown optional sections are permitted with CODE */
        {
            FlatFbV7Section with_unknown[2] = {sections[0], no_code};
            assert(flat_fb_v7_write_container(f, 1, 0, with_unknown, 2) == 0);
        }
    }
    fclose(f);
    return 0;
}
