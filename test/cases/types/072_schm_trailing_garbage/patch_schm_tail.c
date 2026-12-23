#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read_u32_le(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_u32_le(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

int main(int argc, char **argv) {
    FILE *file;
    unsigned char *bytes;
    long file_size;
    uint32_t jbmx_offset;
    size_t size;

    if (argc != 2) return 2;
    file = fopen(argv[1], "rb");
    if (!file) return 3;
    if (fseek(file, 0, SEEK_END) != 0 || (file_size = ftell(file)) < 36 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 4;
    }
    size = (size_t)file_size;
    bytes = (unsigned char *)malloc(size + 1);
    if (!bytes) {
        fclose(file);
        return 5;
    }
    if (fread(bytes, 1, size, file) != size) {
        free(bytes);
        fclose(file);
        return 6;
    }
    fclose(file);

    if (size >= 40 && bytes[0] == 'F' && bytes[1] == 'L' && bytes[2] == 'A' &&
        bytes[3] == 'T' && bytes[5] == 15) {
        uint16_t section_count = (uint16_t)(bytes[14] | ((uint16_t)bytes[15] << 8));
        uint64_t dir_off = (uint64_t)read_u32_le(bytes + 20) |
                           ((uint64_t)read_u32_le(bytes + 24) << 32);
        uint16_t si;
        int found = 0;
        for (si = 0; si < section_count; ++si) {
            size_t ent = (size_t)dir_off + (size_t)si * 24u;
            uint64_t off, section_len;
            if (ent + 24u > size) { free(bytes); return 7; }
            if (memcmp(bytes + ent, "SCHM", 4) != 0) continue;
            off = (uint64_t)read_u32_le(bytes + ent + 8) |
                  ((uint64_t)read_u32_le(bytes + ent + 12) << 32);
            section_len = (uint64_t)read_u32_le(bytes + ent + 16) |
                          ((uint64_t)read_u32_le(bytes + ent + 20) << 32);
            if (off + section_len != size || section_len == UINT64_MAX) {
                free(bytes); return 7;
            }
            bytes = (unsigned char *)realloc(bytes, size + 1u);
            if (!bytes) return 8;
            bytes[size] = 0xff;
            section_len++;
            bytes[ent + 16] = (unsigned char)section_len;
            bytes[ent + 17] = (unsigned char)(section_len >> 8);
            bytes[ent + 18] = (unsigned char)(section_len >> 16);
            bytes[ent + 19] = (unsigned char)(section_len >> 24);
            bytes[ent + 20] = (unsigned char)(section_len >> 32);
            bytes[ent + 21] = (unsigned char)(section_len >> 40);
            bytes[ent + 22] = (unsigned char)(section_len >> 48);
            bytes[ent + 23] = (unsigned char)(section_len >> 56);
            size++;
            for (int k = 0; k < 8; ++k) bytes[28 + k] = (unsigned char)((uint64_t)size >> (8 * k));
            found = 1;
            break;
        }
        if (!found) { free(bytes); return 7; }
        file = fopen(argv[1], "wb");
        if (!file) { free(bytes); return 8; }
        {
            size_t written = fwrite(bytes, 1, size, file);
            int close_rc = fclose(file);
            free(bytes);
            return written == size && close_rc == 0 ? 0 : 9;
        }
    }

    /* v14+ stores jbmx_off at header bytes 32..35. Insert one byte exactly
     * between SCHM and JBMX and move the offset, so the loader must reject the
     * extra byte as SCHM trailing data (rather than blaming the final BPAR). */
    if (bytes[0] != 'F' || bytes[1] != 'L' || bytes[2] != 'A' ||
        bytes[3] != 'T' || bytes[5] < 14) {
        free(bytes);
        return 7;
    }
    jbmx_offset = read_u32_le(bytes + 32);
    if (jbmx_offset < 6 || jbmx_offset >= size || jbmx_offset == UINT32_MAX) {
        free(bytes);
        return 7;
    }
    for (size_t i = size; i > (size_t)jbmx_offset; --i)
        bytes[i] = bytes[i - 1];
    bytes[jbmx_offset] = 0xff;
    write_u32_le(bytes + 32, jbmx_offset + 1);

    file = fopen(argv[1], "wb");
    if (!file) {
        free(bytes);
        return 8;
    }
    {
        size_t written = fwrite(bytes, 1, size + 1, file);
        int close_rc = fclose(file);
        if (written != size + 1 || close_rc != 0) {
            free(bytes);
            return 9;
        }
    }
    free(bytes);
    return 0;
}
