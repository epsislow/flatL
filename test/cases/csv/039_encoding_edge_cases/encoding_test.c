#include "flat_csv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "encoding test failed at line %d: %s\n", __LINE__, #expr); \
        return 1; \
    } \
} while (0)

static int expect_utf16(const unsigned char *src, size_t src_len,
                        const unsigned char *expected, size_t expected_len) {
    char *out = NULL;
    size_t out_len = 0;
    int rc = flat_csv_utf16_to_utf8(src, src_len, FLAT_CSV_ENC_UTF16_LE, &out, &out_len);
    int ok = rc == 0 && out_len == expected_len &&
             (expected_len == 0 || memcmp(out, expected, expected_len) == 0);
    free(out);
    return ok;
}

static int rejects_utf8(const unsigned char *src, size_t src_len) {
    unsigned char *out = NULL;
    size_t out_len = 0;
    int rc = flat_csv_utf8_to_utf16((const char *)src, src_len,
                                    FLAT_CSV_ENC_UTF16_LE, &out, &out_len);
    free(out);
    return rc != 0;
}

int main(void) {
    static const unsigned char bom_only[] = {0xff, 0xfe};
    static const unsigned char bad_high_then_ascii[] = {
        0xff, 0xfe, 0x00, 0xd8, 0x41, 0x00, 0x0a, 0x00, 0x7f
    };
    static const unsigned char expected_bad_high_then_ascii[] = {
        0xef, 0xbf, 0xbd, 'A', '\n', 0xef, 0xbf, 0xbd
    };
    static const unsigned char lone_low[] = {0x00, 0xdc};
    static const unsigned char expected_replacement[] = {0xef, 0xbf, 0xbd};
    static const unsigned char valid_pair[] = {0x3d, 0xd8, 0x00, 0xde};
    static const unsigned char expected_emoji[] = {0xf0, 0x9f, 0x98, 0x80};
    static const unsigned char valid_utf8[] = {
        'A', 0xc2, 0xa2, 0xe2, 0x82, 0xac, 0xf0, 0x9f, 0x98, 0x80
    };
    static const unsigned char overlong_2[] = {0xc0, 0x80};
    static const unsigned char overlong_3[] = {0xe0, 0x80, 0x80};
    static const unsigned char surrogate_utf8[] = {0xed, 0xa0, 0x80};
    static const unsigned char above_unicode[] = {0xf4, 0x90, 0x80, 0x80};
    static const unsigned char invalid_lead[] = {0xf5, 0x80, 0x80, 0x80};
    static const unsigned char truncated[] = {0xe2, 0x82};
    unsigned char *encoded = NULL;
    size_t encoded_len = 0;
    char *empty = NULL;
    size_t empty_len = 1;

    CHECK(flat_csv_utf16_to_utf8(NULL, 0, FLAT_CSV_ENC_UTF16_LE,
                                 &empty, &empty_len) == 0);
    CHECK(empty != NULL && empty_len == 0 && empty[0] == '\0');
    free(empty);
    CHECK(expect_utf16(bom_only, sizeof bom_only, (const unsigned char *)"", 0));
    CHECK(expect_utf16(bad_high_then_ascii, sizeof bad_high_then_ascii,
                       expected_bad_high_then_ascii, sizeof expected_bad_high_then_ascii));
    CHECK(expect_utf16(lone_low, sizeof lone_low, expected_replacement,
                       sizeof expected_replacement));
    CHECK(expect_utf16(valid_pair, sizeof valid_pair, expected_emoji, sizeof expected_emoji));

    CHECK(flat_csv_utf8_to_utf16((const char *)valid_utf8, sizeof valid_utf8,
                                 FLAT_CSV_ENC_UTF16_LE, &encoded, &encoded_len) == 0);
    CHECK(encoded != NULL && encoded_len == 12);
    CHECK(encoded[0] == 0xff && encoded[1] == 0xfe);
    free(encoded);

    CHECK(rejects_utf8(overlong_2, sizeof overlong_2));
    CHECK(rejects_utf8(overlong_3, sizeof overlong_3));
    CHECK(rejects_utf8(surrogate_utf8, sizeof surrogate_utf8));
    CHECK(rejects_utf8(above_unicode, sizeof above_unicode));
    CHECK(rejects_utf8(invalid_lead, sizeof invalid_lead));
    CHECK(rejects_utf8(truncated, sizeof truncated));

    puts("csv-encoding-edge-cases-ok");
    return 0;
}
