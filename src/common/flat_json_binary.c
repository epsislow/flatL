#include "flat_json_binary.h"

#include <limits.h>
#include <string.h>

#define FLJ1_HEADER_SIZE 32u
#define FLJ1_NODE_HEADER_SIZE 12u
#define FLJ1_OBJECT_ENTRY_SIZE 32u
#define FLJ1_ARRAY_ENTRY_SIZE 16u
#define FLJ1_MAX_DEPTH 128u
#define FLJ1_MAX_OBJECT_KEYS 128u
#define FLJ1_MAX_ARRAY_ITEMS 1024u
#define FLJ1_MAX_OBJECT_KEY_LENGTH 127u

enum {
    FLJ1_NODE_NULL = 0,
    FLJ1_NODE_BOOL = 1,
    FLJ1_NODE_NUMBER = 2,
    FLJ1_NODE_STRING = 3,
    FLJ1_NODE_OBJECT = 4,
    FLJ1_NODE_ARRAY = 5
};

static uint16_t flj1_read_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t flj1_read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t flj1_read_u64(const uint8_t *p) {
    uint64_t value = 0;
    int i;
    for (i = 7; i >= 0; --i) value = (value << 8) | p[i];
    return value;
}

static int flj1_range_ok(size_t total, uint64_t offset, uint64_t length) {
    return offset <= (uint64_t)total &&
           length <= (uint64_t)total - offset;
}

static int flj1_validate_node(const uint8_t *bytes, size_t total,
                              uint64_t offset, uint64_t node_length,
                              unsigned depth) {
    const uint8_t *node;
    uint64_t payload_length, end, directory_end, count, i, previous_end;
    uint8_t type;

    if (!bytes || depth > FLJ1_MAX_DEPTH ||
        node_length < FLJ1_NODE_HEADER_SIZE ||
        !flj1_range_ok(total, offset, node_length))
        return -1;

    node = bytes + (size_t)offset;
    type = node[0];
    payload_length = flj1_read_u64(node + 4);
    if (node[1] != 0 || flj1_read_u16(node + 2) != 0 ||
        payload_length != node_length - FLJ1_NODE_HEADER_SIZE)
        return -1;
    end = offset + node_length;

    switch (type) {
    case FLJ1_NODE_NULL:
        return payload_length == 0 ? 0 : -1;
    case FLJ1_NODE_BOOL:
        return payload_length == 1 && node[FLJ1_NODE_HEADER_SIZE] <= 1 ? 0 : -1;
    case FLJ1_NODE_NUMBER:
        if (payload_length != 10) return -1;
        if (node[FLJ1_NODE_HEADER_SIZE] > 1 ||
            node[FLJ1_NODE_HEADER_SIZE + 1] > 9)
            return -1;
        return 0;
    case FLJ1_NODE_STRING:
        return 0;
    case FLJ1_NODE_OBJECT:
        if (payload_length < 8) return -1;
        count = flj1_read_u64(node + FLJ1_NODE_HEADER_SIZE);
        if (count > FLJ1_MAX_OBJECT_KEYS ||
            count > (payload_length - 8) / FLJ1_OBJECT_ENTRY_SIZE)
            return -1;
        directory_end = offset + FLJ1_NODE_HEADER_SIZE + 8 +
                        count * FLJ1_OBJECT_ENTRY_SIZE;
        previous_end = directory_end;
        for (i = 0; i < count; ++i) {
            const uint8_t *entry = bytes + (size_t)(offset + FLJ1_NODE_HEADER_SIZE +
                                      8 + i * FLJ1_OBJECT_ENTRY_SIZE);
            uint64_t key_offset = flj1_read_u64(entry);
            uint32_t key_length = flj1_read_u32(entry + 8);
            uint64_t child_offset = flj1_read_u64(entry + 16);
            uint64_t child_length = flj1_read_u64(entry + 24);
            uint64_t key_end, child_end;
            if (flj1_read_u32(entry + 12) != 0 || key_length == 0 ||
                key_length > FLJ1_MAX_OBJECT_KEY_LENGTH ||
                !flj1_range_ok(total, key_offset, key_length) ||
                key_offset < previous_end ||
                key_offset > UINT64_MAX - key_length)
                return -1;
            key_end = key_offset + key_length;
            if (key_end > child_offset ||
                child_offset > UINT64_MAX - child_length ||
                !flj1_range_ok(total, child_offset, child_length) ||
                child_offset < directory_end)
                return -1;
            child_end = child_offset + child_length;
            if (key_end > end || child_end > end ||
                memchr(bytes + (size_t)key_offset, 0, key_length) != NULL ||
                flj1_validate_node(bytes, total, child_offset, child_length,
                                   depth + 1) != 0)
                return -1;
            previous_end = child_end;
        }
        return previous_end == end ? 0 : -1;
    case FLJ1_NODE_ARRAY:
        if (payload_length < 8) return -1;
        count = flj1_read_u64(node + FLJ1_NODE_HEADER_SIZE);
        if (count > FLJ1_MAX_ARRAY_ITEMS ||
            count > (payload_length - 8) / FLJ1_ARRAY_ENTRY_SIZE)
            return -1;
        directory_end = offset + FLJ1_NODE_HEADER_SIZE + 8 +
                        count * FLJ1_ARRAY_ENTRY_SIZE;
        previous_end = directory_end;
        for (i = 0; i < count; ++i) {
            const uint8_t *entry = bytes + (size_t)(offset + FLJ1_NODE_HEADER_SIZE +
                                      8 + i * FLJ1_ARRAY_ENTRY_SIZE);
            uint64_t child_offset = flj1_read_u64(entry);
            uint64_t child_length = flj1_read_u64(entry + 8);
            uint64_t child_end;
            if (child_offset < previous_end ||
                child_offset > UINT64_MAX - child_length ||
                !flj1_range_ok(total, child_offset, child_length))
                return -1;
            child_end = child_offset + child_length;
            if (child_end > end ||
                flj1_validate_node(bytes, total, child_offset, child_length,
                                   depth + 1) != 0)
                return -1;
            previous_end = child_end;
        }
        return previous_end == end ? 0 : -1;
    default:
        return -1;
    }
}

static int flj1_value_valid(const FlatJsonBinaryValue *value) {
    const FlatJsonBinaryDoc *doc;
    const uint8_t *node;
    if (!value || !(doc = value->doc) || !doc->opened || !doc->bytes ||
        value->length < FLJ1_NODE_HEADER_SIZE ||
        value->offset < doc->root_offset ||
        !flj1_range_ok(doc->length, value->offset, value->length))
        return 0;
    node = doc->bytes + (size_t)value->offset;
    return flj1_read_u64(node + 4) == value->length - FLJ1_NODE_HEADER_SIZE;
}

static int flj1_value_type_raw(const FlatJsonBinaryValue *value) {
    if (!flj1_value_valid(value)) return -1;
    if (value->doc->bytes[(size_t)value->offset + 1] != 0 ||
        flj1_read_u16(value->doc->bytes + (size_t)value->offset + 2) != 0)
        return -1;
    switch (value->doc->bytes[(size_t)value->offset]) {
    case FLJ1_NODE_NULL: return FLAT_JSON_BINARY_NULL;
    case FLJ1_NODE_BOOL: return FLAT_JSON_BINARY_BOOL;
    case FLJ1_NODE_NUMBER: return FLAT_JSON_BINARY_NUMBER;
    case FLJ1_NODE_STRING: return FLAT_JSON_BINARY_STRING;
    case FLJ1_NODE_OBJECT: return FLAT_JSON_BINARY_OBJECT;
    case FLJ1_NODE_ARRAY: return FLAT_JSON_BINARY_ARRAY;
    default: return -1;
    }
}

int flat_json_binary_open_fast(FlatJsonBinaryDoc *doc, const void *input, size_t length) {
    const uint8_t *bytes = (const uint8_t *)input;
    uint64_t total, root, node_length;
    const uint8_t *node;
    if (!doc) return -1;
    memset(doc, 0, sizeof(*doc));
    if (!bytes || length < FLJ1_HEADER_SIZE + FLJ1_NODE_HEADER_SIZE ||
        memcmp(bytes, "FLJ1", 4) != 0 ||
        flj1_read_u16(bytes + 4) != 1 ||
        flj1_read_u16(bytes + 6) != 0 ||
        flj1_read_u64(bytes + 24) != 0)
        return -1;
    total = flj1_read_u64(bytes + 8);
    root = flj1_read_u64(bytes + 16);
    if (total != (uint64_t)length || root != FLJ1_HEADER_SIZE ||
        !flj1_range_ok(length, root, FLJ1_NODE_HEADER_SIZE))
        return -1;
    node_length = total - root;
    node = bytes + (size_t)root;
    if (node[1] != 0 || flj1_read_u16(node + 2) != 0 ||
        flj1_read_u64(node + 4) != node_length - FLJ1_NODE_HEADER_SIZE ||
        node[0] > FLJ1_NODE_ARRAY)
        return -1;
    doc->bytes = bytes;
    doc->length = length;
    doc->root_offset = root;
    doc->opened = 1;
    return 0;
}

int flat_json_binary_open(FlatJsonBinaryDoc *doc, const void *input, size_t length) {
    const uint8_t *bytes = (const uint8_t *)input;
    uint64_t total, root, node_length;
    if (!doc) return -1;
    memset(doc, 0, sizeof(*doc));
    if (!bytes || length < FLJ1_HEADER_SIZE ||
        memcmp(bytes, "FLJ1", 4) != 0 ||
        flj1_read_u16(bytes + 4) != 1 ||
        flj1_read_u16(bytes + 6) != 0 ||
        flj1_read_u64(bytes + 24) != 0)
        return -1;
    total = flj1_read_u64(bytes + 8);
    root = flj1_read_u64(bytes + 16);
    if (total != (uint64_t)length || root != FLJ1_HEADER_SIZE ||
        !flj1_range_ok(length, root, FLJ1_NODE_HEADER_SIZE))
        return -1;
    node_length = total - root;
    if (flj1_validate_node(bytes, length, root, node_length, 0) != 0)
        return -1;
    doc->bytes = bytes;
    doc->length = length;
    doc->root_offset = root;
    doc->opened = 1;
    return 0;
}

void flat_json_binary_close(FlatJsonBinaryDoc *doc) {
    if (doc) memset(doc, 0, sizeof(*doc));
}

int flat_json_binary_root(const FlatJsonBinaryDoc *doc, FlatJsonBinaryValue *out) {
    if (!doc || !doc->opened || !out) return -1;
    out->doc = doc;
    out->offset = doc->root_offset;
    out->length = (uint64_t)doc->length - doc->root_offset;
    return 0;
}

int flat_json_binary_type(const FlatJsonBinaryValue *value, FlatJsonBinaryType *out) {
    int type;
    if (!out || (type = flj1_value_type_raw(value)) < 0) return -1;
    *out = (FlatJsonBinaryType)type;
    return 0;
}

int flat_json_binary_bool(const FlatJsonBinaryValue *value, int *out) {
    const uint8_t *node;
    if (!out || flj1_value_type_raw(value) != FLAT_JSON_BINARY_BOOL ||
        value->length != FLJ1_NODE_HEADER_SIZE + 1)
        return -1;
    node = value->doc->bytes + (size_t)value->offset;
    if (node[FLJ1_NODE_HEADER_SIZE] > 1) return -1;
    *out = node[FLJ1_NODE_HEADER_SIZE] != 0;
    return 0;
}

int flat_json_binary_number_parts(const FlatJsonBinaryValue *value,
                                  uint8_t *number_class, uint8_t *number_storage,
                                  uint64_t *payload_bits) {
    const uint8_t *p;
    if (!number_class || !number_storage || !payload_bits ||
        flj1_value_type_raw(value) != FLAT_JSON_BINARY_NUMBER ||
        value->length != FLJ1_NODE_HEADER_SIZE + 10)
        return -1;
    p = value->doc->bytes + (size_t)value->offset + FLJ1_NODE_HEADER_SIZE;
    if (p[0] > 1 || p[1] > 9) return -1;
    *number_class = p[0];
    *number_storage = p[1];
    *payload_bits = flj1_read_u64(p + 2);
    return 0;
}

int flat_json_binary_string(const FlatJsonBinaryValue *value,
                            const char **out_bytes, size_t *out_length) {
    uint64_t payload;
    if (!out_bytes || !out_length ||
        flj1_value_type_raw(value) != FLAT_JSON_BINARY_STRING)
        return -1;
    payload = value->length - FLJ1_NODE_HEADER_SIZE;
    if (payload > SIZE_MAX) return -1;
    *out_bytes = (const char *)(value->doc->bytes +
                               (size_t)value->offset + FLJ1_NODE_HEADER_SIZE);
    *out_length = (size_t)payload;
    return 0;
}

static int flj1_container_count(const FlatJsonBinaryValue *value,
                                uint8_t expected_type, uint64_t *out_count) {
    const uint8_t *node;
    uint64_t payload;
    if (!out_count || flj1_value_type_raw(value) != expected_type) return -1;
    node = value->doc->bytes + (size_t)value->offset;
    payload = value->length - FLJ1_NODE_HEADER_SIZE;
    if (payload < 8) return -1;
    *out_count = flj1_read_u64(node + FLJ1_NODE_HEADER_SIZE);
    if (expected_type == FLJ1_NODE_OBJECT) {
        if (*out_count > FLJ1_MAX_OBJECT_KEYS ||
            *out_count > (payload - 8) / FLJ1_OBJECT_ENTRY_SIZE)
            return -1;
    } else if (*out_count > FLJ1_MAX_ARRAY_ITEMS ||
               *out_count > (payload - 8) / FLJ1_ARRAY_ENTRY_SIZE) {
        return -1;
    }
    return 0;
}

int flat_json_binary_object_count(const FlatJsonBinaryValue *value, uint64_t *out_count) {
    return flj1_container_count(value, FLJ1_NODE_OBJECT, out_count);
}

int flat_json_binary_array_count(const FlatJsonBinaryValue *value, uint64_t *out_count) {
    return flj1_container_count(value, FLJ1_NODE_ARRAY, out_count);
}

/* Bytewise key order matching the FLJ1 encoder's canonical object directory. */
static int flj1_key_compare(const char *a, size_t a_len,
                            const char *b, size_t b_len) {
    size_t common = a_len < b_len ? a_len : b_len;
    int cmp = common ? memcmp(a, b, common) : 0;
    if (cmp != 0) return cmp;
    if (a_len < b_len) return -1;
    if (a_len > b_len) return 1;
    return 0;
}

int flat_json_binary_object_at(const FlatJsonBinaryValue *value, uint64_t index,
                               const char **out_key, size_t *out_key_length,
                               FlatJsonBinaryValue *out_value) {
    const uint8_t *node, *entry;
    uint64_t count, key_offset, child_offset, child_length;
    uint32_t key_length;
    uint64_t node_end, directory_end, key_end, child_end;
    if (!out_key || !out_key_length || !out_value ||
        flat_json_binary_object_count(value, &count) != 0 || index >= count)
        return -1;
    node = value->doc->bytes + (size_t)value->offset;
    entry = node + FLJ1_NODE_HEADER_SIZE + 8 +
            (size_t)index * FLJ1_OBJECT_ENTRY_SIZE;
    key_offset = flj1_read_u64(entry);
    key_length = flj1_read_u32(entry + 8);
    child_offset = flj1_read_u64(entry + 16);
    child_length = flj1_read_u64(entry + 24);
    node_end = value->offset + value->length;
    directory_end = value->offset + FLJ1_NODE_HEADER_SIZE + 8 +
                    count * FLJ1_OBJECT_ENTRY_SIZE;
    if (key_length == 0 || key_length > FLJ1_MAX_OBJECT_KEY_LENGTH ||
        flj1_read_u32(entry + 12) != 0 ||
        key_offset < directory_end || key_offset > UINT64_MAX - key_length ||
        (key_end = key_offset + key_length) > node_end ||
        child_offset < key_end || child_offset < directory_end ||
        child_offset > UINT64_MAX - child_length ||
        (child_end = child_offset + child_length) > node_end ||
        child_length < FLJ1_NODE_HEADER_SIZE ||
        !flj1_range_ok(value->doc->length, key_offset, key_length) ||
        !flj1_range_ok(value->doc->length, child_offset, child_length) ||
        memchr(value->doc->bytes + (size_t)key_offset, 0, key_length) != NULL)
        return -1;
    *out_key = (const char *)(value->doc->bytes + (size_t)key_offset);
    *out_key_length = (size_t)key_length;
    out_value->doc = value->doc;
    out_value->offset = child_offset;
    out_value->length = child_length;
    return 0;
}

int flat_json_binary_object_get(const FlatJsonBinaryValue *value,
                                const char *key, size_t key_length,
                                FlatJsonBinaryValue *out_value) {
    uint64_t count, lo, hi;
    if ((!key && key_length) || !out_value ||
        flat_json_binary_object_count(value, &count) != 0)
        return -1;
    lo = 0;
    hi = count;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2u;
        const char *candidate;
        size_t candidate_length;
        FlatJsonBinaryValue child;
        int cmp;
        if (flat_json_binary_object_at(value, mid, &candidate, &candidate_length,
                                       &child) != 0)
            return -1;
        cmp = flj1_key_compare(candidate, candidate_length, key, key_length);
        if (cmp == 0) {
            *out_value = child;
            return 0;
        }
        if (cmp < 0) lo = mid + 1u;
        else hi = mid;
    }
    return 1;
}

int flat_json_binary_array_get(const FlatJsonBinaryValue *value, uint64_t index,
                               FlatJsonBinaryValue *out_value) {
    const uint8_t *node, *entry;
    uint64_t count, child_offset, child_length, directory_end, node_end;
    if (!out_value || flat_json_binary_array_count(value, &count) != 0 ||
        index >= count)
        return -1;
    node = value->doc->bytes + (size_t)value->offset;
    entry = node + FLJ1_NODE_HEADER_SIZE + 8 +
            (size_t)index * FLJ1_ARRAY_ENTRY_SIZE;
    child_offset = flj1_read_u64(entry);
    child_length = flj1_read_u64(entry + 8);
    directory_end = value->offset + FLJ1_NODE_HEADER_SIZE + 8 +
                    count * FLJ1_ARRAY_ENTRY_SIZE;
    node_end = value->offset + value->length;
    if (child_offset < directory_end || child_length < FLJ1_NODE_HEADER_SIZE ||
        child_offset > UINT64_MAX - child_length ||
        child_offset + child_length > node_end ||
        !flj1_range_ok(value->doc->length, child_offset, child_length))
        return -1;
    out_value->doc = value->doc;
    out_value->offset = child_offset;
    out_value->length = child_length;
    return 0;
}

static int flj1_pointer_segment_valid(const char *segment, size_t length) {
    size_t i;
    for (i = 0; i < length; ++i) {
        if (segment[i] == '~') {
            if (i + 1 >= length ||
                (segment[i + 1] != '0' && segment[i + 1] != '1'))
                return 0;
            ++i;
        }
    }
    return 1;
}

static int flj1_pointer_segment_equal(const char *key, size_t key_length,
                                      const char *segment, size_t segment_length) {
    size_t i = 0, j = 0;
    while (i < key_length && j < segment_length) {
        unsigned char expected = (unsigned char)segment[j++];
        if (expected == '~') {
            expected = segment[j++] == '0' ? '~' : '/';
        }
        if ((unsigned char)key[i++] != expected) return 0;
    }
    return i == key_length && j == segment_length;
}

static int flj1_pointer_array_index(const char *segment, size_t length,
                                    uint64_t *out_index) {
    uint64_t value = 0;
    size_t i;
    if (!segment || !length || !out_index ||
        (length > 1 && segment[0] == '0'))
        return -1;
    for (i = 0; i < length; ++i) {
        unsigned digit = (unsigned char)segment[i] - (unsigned)'0';
        if (digit > 9 || value > (UINT64_MAX - digit) / 10) return -1;
        value = value * 10 + digit;
    }
    *out_index = value;
    return 0;
}

int flat_json_binary_pointer_get(const FlatJsonBinaryValue *value,
                                 const char *pointer, size_t pointer_length,
                                 FlatJsonBinaryValue *out_value) {
    size_t pos = 0;
    FlatJsonBinaryValue current;
    if (!flj1_value_valid(value) || (!pointer && pointer_length) || !out_value)
        return -1;
    if (pointer_length && pointer[0] != '/') return -1;
    current = *value;
    if (pointer_length == 0) {
        *out_value = current;
        return 0;
    }
    while (pos < pointer_length) {
        size_t start, end;
        FlatJsonBinaryType type;
        if (pointer[pos] != '/') return -1;
        start = ++pos;
        while (pos < pointer_length && pointer[pos] != '/') ++pos;
        end = pos;
        if (!flj1_pointer_segment_valid(pointer + start, end - start) ||
            flat_json_binary_type(&current, &type) != 0)
            return -1;
        if (type == FLAT_JSON_BINARY_OBJECT) {
            uint64_t count, i;
            int found = 0;
            if (flat_json_binary_object_count(&current, &count) != 0) return -1;
            for (i = 0; i < count; ++i) {
                const char *key;
                size_t key_length;
                FlatJsonBinaryValue child;
                if (flat_json_binary_object_at(&current, i, &key, &key_length,
                                               &child) != 0)
                    return -1;
                if (flj1_pointer_segment_equal(key, key_length,
                                               pointer + start, end - start)) {
                    current = child;
                    found = 1;
                    break;
                }
            }
            if (!found) return 1;
        } else if (type == FLAT_JSON_BINARY_ARRAY) {
            uint64_t index, count;
            if (flj1_pointer_array_index(pointer + start, end - start, &index) != 0)
                return -1;
            if (flat_json_binary_array_count(&current, &count) != 0) return -1;
            if (index >= count) return 1;
            if (flat_json_binary_array_get(&current, index, &current) != 0)
                return -1;
        } else {
            return 1;
        }
    }
    *out_value = current;
    return 0;
}

int flat_json_binary_object_iter_init(const FlatJsonBinaryValue *value,
                                      FlatJsonBinaryObjectIter *iter) {
    if (!iter || flat_json_binary_object_count(value, &iter->count) != 0)
        return -1;
    iter->object = *value;
    iter->index = 0;
    return 0;
}

int flat_json_binary_object_iter_next(FlatJsonBinaryObjectIter *iter,
                                      const char **out_key, size_t *out_key_length,
                                      FlatJsonBinaryValue *out_value) {
    if (!iter || iter->index > iter->count) return -1;
    if (iter->index == iter->count) return 0;
    if (flat_json_binary_object_at(&iter->object, iter->index, out_key,
                                   out_key_length, out_value) != 0)
        return -1;
    ++iter->index;
    return 1;
}

int flat_json_binary_array_iter_init(const FlatJsonBinaryValue *value,
                                     FlatJsonBinaryArrayIter *iter) {
    if (!iter || flat_json_binary_array_count(value, &iter->count) != 0)
        return -1;
    iter->array = *value;
    iter->index = 0;
    return 0;
}

int flat_json_binary_array_iter_next(FlatJsonBinaryArrayIter *iter,
                                     FlatJsonBinaryValue *out_value) {
    if (!iter || iter->index > iter->count) return -1;
    if (iter->index == iter->count) return 0;
    if (flat_json_binary_array_get(&iter->array, iter->index, out_value) != 0)
        return -1;
    ++iter->index;
    return 1;
}
