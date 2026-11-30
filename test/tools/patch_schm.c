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
        fprintf(stderr, "usage: %s <bad-kind|bad-schema-id|truncate> <file>\n", argv[0]);
        return 2;
    }
    mode = argv[1];
    if (!load_file(argv[2], &data, &len)) return 1;
    if (len < 32) { free(data); return 1; }
    schm_off = read_u32_le(data + 28);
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
    } else if (strcmp(mode, "truncate") == 0) {
        size_t trunc = (size_t)schm_off + 8;
        if (trunc >= len) { free(data); return 1; }
        len = trunc;
    } else {
        fprintf(stderr, "unknown mutation mode: %s\n", mode);
        free(data); return 2;
    }
    if (!save_file(argv[2], data, len)) { free(data); return 1; }
    free(data);
    return 0;
}
