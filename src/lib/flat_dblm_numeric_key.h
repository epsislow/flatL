#ifndef FLAT_DBLM_NUMERIC_KEY_H
#define FLAT_DBLM_NUMERIC_KEY_H

#include <stdint.h>
#include <string.h>

/* Encode signed int64 values in unsigned big-endian order. Flipping the sign
 * bit maps INT64_MIN..INT64_MAX monotonically onto 0..UINT64_MAX, allowing
 * LMDB's bytewise key comparator to perform numeric range ordering. */
static inline void flat_dblm_numeric_key_encode(int64_t value, unsigned char out[8]) {
    uint64_t ordered = ((uint64_t)value) ^ UINT64_C(0x8000000000000000);
    unsigned i;
    for (i = 0; i < 8; ++i) out[i] = (unsigned char)(ordered >> (56u - i * 8u));
}

static inline int64_t flat_dblm_numeric_key_decode(const unsigned char in[8]) {
    uint64_t ordered = 0;
    int64_t value;
    unsigned i;
    for (i = 0; i < 8; ++i) ordered = (ordered << 8) | in[i];
    ordered ^= UINT64_C(0x8000000000000000);
    memcpy(&value, &ordered, sizeof value);
    return value;
}

#endif
