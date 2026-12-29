#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read_u32_le(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int load_file(const char *path, unsigned char **out, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    long size;
    unsigned char *data;
    if (!fp) {
        fprintf(stderr, "cannot open %s: %s\n", path, strerror(errno));
        return 0;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 0 ||
        fseek(fp, 0, SEEK_SET) != 0) {
        fprintf(stderr, "cannot size %s\n", path);
        fclose(fp);
        return 0;
    }
    data = (unsigned char *)malloc(size ? (size_t)size : 1);
    if (!data) { fclose(fp); return 0; }
    if (size && fread(data, 1, (size_t)size, fp) != (size_t)size) {
        fprintf(stderr, "cannot read %s\n", path);
        free(data); fclose(fp); return 0;
    }
    fclose(fp);
    *out = data;
    *out_len = (size_t)size;
    return 1;
}

static int save_file(const char *path, const unsigned char *data, size_t len) {
    FILE *fp = fopen(path, "wb");
    int ok;
    if (!fp) {
        fprintf(stderr, "cannot write %s: %s\n", path, strerror(errno));
        return 0;
    }
    ok = len == 0 || fwrite(data, 1, len, fp) == len;
    if (fclose(fp) != 0) ok = 0;
    return ok;
}

int main(int argc, char **argv) {
    unsigned char *data = NULL;
    size_t len = 0, i;
    uint32_t schm_off;
    const char *mode;
    if (argc != 3) {
        fprintf(stderr, "usage: %s <bad-kind|bad-schema-id|bad-cycle|truncate> <file>\n", argv[0]);
        return 2;
    }
    mode = argv[1];
    if (!load_file(argv[2], &data, &len)) return 1;
    if (len < 32) { free(data); return 1; }
    if (len >= 40 && memcmp(data, "FLAT", 4) == 0 && data[5] == 15) {
        uint16_t section_count = (uint16_t)(data[14] | ((uint16_t)data[15] << 8));
        uint64_t dir_off = (uint64_t)read_u32_le(data + 20) |
                           ((uint64_t)read_u32_le(data + 24) << 32);
        uint16_t si;
        schm_off = 0;
        for (si = 0; si < section_count; ++si) {
            size_t ent = (size_t)dir_off + (size_t)si * 24u;
            uint64_t off;
            if (ent + 24u > len) { free(data); return 1; }
            if (memcmp(data + ent, "SCHM", 4) != 0) continue;
            off = (uint64_t)read_u32_le(data + ent + 8) |
                  ((uint64_t)read_u32_le(data + ent + 12) << 32);
            if (off >= len) { free(data); return 1; }
            schm_off = (uint32_t)off;
            break;
        }
    } else {
        schm_off = read_u32_le(data + 28);
    }
    if (schm_off == 0 || schm_off >= len) { free(data); return 1; }

    if (strcmp(mode, "bad-kind") == 0) {
        for (i = schm_off; i + 1 < len; ++i) {
            if (data[i] == (unsigned char)'q') { data[i + 1] = 255; break; }
        }
        if (i + 1 >= len) { free(data); return 1; }
    } else if (strcmp(mode, "bad-schema-id") == 0) {
        for (i = schm_off; i + 3 < len; ++i) {
            if (data[i] == 0x78 && data[i + 1] == 0x10) {
                data[i + 2] = 99; data[i + 3] = 0; break;
            }
        }
        if (i + 3 >= len) { free(data); return 1; }
    } else if (strcmp(mode, "bad-cycle") == 0) {
        size_t pos = (size_t)schm_off + 6u;
        uint16_t schema_count;
        uint16_t si;
        int found = 0;
        if (pos > len) { free(data); return 1; }
        schema_count = (uint16_t)(data[schm_off + 4] | ((uint16_t)data[schm_off + 5] << 8));
        for (si = 0; si < schema_count && !found; ++si) {
            uint16_t name_len, field_count, fi;
            if (pos + 2 > len) { free(data); return 1; }
            name_len = (uint16_t)(data[pos] | ((uint16_t)data[pos + 1] << 8));
            pos += 2;
            if (name_len > len - pos) { free(data); return 1; }
            pos += name_len;
            if (pos + 2 > len) { free(data); return 1; }
            field_count = (uint16_t)(data[pos] | ((uint16_t)data[pos + 1] << 8));
            pos += 2;
            for (fi = 0; fi < field_count; ++fi) {
                uint16_t key_len;
                size_t kind_pos, sid_pos;
                if (pos + 2 > len) { free(data); return 1; }
                key_len = (uint16_t)(data[pos] | ((uint16_t)data[pos + 1] << 8));
                pos += 2;
                if (key_len > len - pos) { free(data); return 1; }
                pos += key_len;
                kind_pos = pos;
                sid_pos = kind_pos + 1u + (data[5] >= 8 ? 2u : 1u);
                if (sid_pos + 2u > len) { free(data); return 1; }
                if (data[kind_pos] == 16u) {
                    data[sid_pos] = (unsigned char)si;
                    data[sid_pos + 1] = 0;
                    found = 1;
                    break;
                }
                pos += data[5] >= 8 ? 8u : 7u;
                if (data[5] >= 15) {
                    /* FB7 v15 appends list-slot/rank/axis metadata to each field. */
                    pos += 15u;
                }
            }
        }
        if (!found) { free(data); return 1; }
    } else if (strcmp(mode, "truncate") == 0) {
        if (len >= 40 && data[5] == 15) {
            uint16_t section_count = (uint16_t)(data[14] | ((uint16_t)data[15] << 8));
            uint64_t dir_off = (uint64_t)read_u32_le(data + 20) |
                               ((uint64_t)read_u32_le(data + 24) << 32);
            uint16_t si;
            int found = 0;
            for (si = 0; si < section_count; ++si) {
                size_t ent = (size_t)dir_off + (size_t)si * 24u;
                uint64_t off, slen;
                if (memcmp(data + ent, "SCHM", 4) != 0) continue;
                off = (uint64_t)read_u32_le(data + ent + 8) |
                      ((uint64_t)read_u32_le(data + ent + 12) << 32);
                slen = (uint64_t)read_u32_le(data + ent + 16) |
                       ((uint64_t)read_u32_le(data + ent + 20) << 32);
                if (off + slen != len || slen <= 6) { free(data); return 1; }
                slen--;
                data[ent + 16] = (unsigned char)slen;
                data[ent + 17] = (unsigned char)(slen >> 8);
                data[ent + 18] = (unsigned char)(slen >> 16);
                data[ent + 19] = (unsigned char)(slen >> 24);
                data[ent + 20] = (unsigned char)(slen >> 32);
                data[ent + 21] = (unsigned char)(slen >> 40);
                data[ent + 22] = (unsigned char)(slen >> 48);
                data[ent + 23] = (unsigned char)(slen >> 56);
                len--;
                data[28] = (unsigned char)len;
                data[29] = (unsigned char)(len >> 8);
                data[30] = (unsigned char)(len >> 16);
                data[31] = (unsigned char)(len >> 24);
                data[32] = (unsigned char)((uint64_t)len >> 32);
                data[33] = (unsigned char)((uint64_t)len >> 40);
                data[34] = (unsigned char)((uint64_t)len >> 48);
                data[35] = (unsigned char)((uint64_t)len >> 56);
                found = 1;
                break;
            }
            if (!found) { free(data); return 1; }
        } else {
            size_t trunc = (size_t)schm_off + 8;
            if (trunc >= len) { free(data); return 1; }
            len = trunc;
        }
    } else {
        fprintf(stderr, "unknown mutation mode: %s\n", mode);
        free(data); return 2;
    }
    if (!save_file(argv[2], data, len)) { free(data); return 1; }
    free(data);
    return 0;
}
