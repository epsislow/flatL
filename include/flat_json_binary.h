#ifndef FLAT_JSON_BINARY_H
#define FLAT_JSON_BINARY_H

/*
 * Read-only, zero-copy access to FLJ1 binary JSON documents.
 *
 * The document and value handles are non-owning views. The input byte buffer
 * must remain alive and unchanged for the lifetime of every view.
 *
 * This API deliberately has no DBLM, LMDB, FlatValue, or runtime dependency.
 */
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum FlatJsonBinaryType {
    FLAT_JSON_BINARY_NULL = 0,
    FLAT_JSON_BINARY_BOOL = 1,
    FLAT_JSON_BINARY_NUMBER = 2,
    FLAT_JSON_BINARY_STRING = 3,
    FLAT_JSON_BINARY_OBJECT = 4,
    FLAT_JSON_BINARY_ARRAY = 5
} FlatJsonBinaryType;

typedef struct FlatJsonBinaryDoc {
    const uint8_t *bytes;
    size_t length;
    uint64_t root_offset;
    unsigned opened;
} FlatJsonBinaryDoc;

typedef struct FlatJsonBinaryValue {
    const FlatJsonBinaryDoc *doc;
    uint64_t offset;
    uint64_t length;
} FlatJsonBinaryValue;

typedef struct FlatJsonBinaryObjectIter {
    FlatJsonBinaryValue object;
    uint64_t index;
    uint64_t count;
} FlatJsonBinaryObjectIter;

typedef struct FlatJsonBinaryArrayIter {
    FlatJsonBinaryValue array;
    uint64_t index;
    uint64_t count;
} FlatJsonBinaryArrayIter;

/* Opens and fully validates a FLJ1 document. No allocation or copy occurs. */
int flat_json_binary_open(FlatJsonBinaryDoc *doc, const void *bytes, size_t length);
/* Opens a trusted, internally generated FLJ1 value without a recursive scan.
 * Accessors still enforce local bounds before exposing bytes or child views. */
int flat_json_binary_open_fast(FlatJsonBinaryDoc *doc, const void *bytes, size_t length);
void flat_json_binary_close(FlatJsonBinaryDoc *doc);
int flat_json_binary_root(const FlatJsonBinaryDoc *doc, FlatJsonBinaryValue *out);

/* Returns the type of an opened value after checking its local header. */
int flat_json_binary_type(const FlatJsonBinaryValue *value, FlatJsonBinaryType *out);

/* Scalar accessors. Return 0 on success and -1 for a type/argument mismatch. */
int flat_json_binary_bool(const FlatJsonBinaryValue *value, int *out);
int flat_json_binary_number_parts(const FlatJsonBinaryValue *value,
                                  uint8_t *number_class, uint8_t *number_storage,
                                  uint64_t *payload_bits);
int flat_json_binary_string(const FlatJsonBinaryValue *value,
                            const char **out_bytes, size_t *out_length);

/* Object accessors preserve the serialized member order. */
int flat_json_binary_object_count(const FlatJsonBinaryValue *value, uint64_t *out_count);
int flat_json_binary_object_at(const FlatJsonBinaryValue *value, uint64_t index,
                               const char **out_key, size_t *out_key_length,
                               FlatJsonBinaryValue *out_value);
int flat_json_binary_object_get(const FlatJsonBinaryValue *value,
                                const char *key, size_t key_length,
                                FlatJsonBinaryValue *out_value);

/* Array accessors. */
int flat_json_binary_array_count(const FlatJsonBinaryValue *value, uint64_t *out_count);
int flat_json_binary_array_get(const FlatJsonBinaryValue *value, uint64_t index,
                               FlatJsonBinaryValue *out_value);

/*
 * JSON Pointer navigation (RFC 6901): "" selects the current root; paths
 * beginning with "/" select members/elements. ~0 and ~1 are unescaped.
 */
int flat_json_binary_pointer_get(const FlatJsonBinaryValue *value,
                                 const char *pointer, size_t pointer_length,
                                 FlatJsonBinaryValue *out_value);

/* Allocation-free sequential iteration. next() returns 1, 0 at end, -1 on error. */
int flat_json_binary_object_iter_init(const FlatJsonBinaryValue *value,
                                      FlatJsonBinaryObjectIter *iter);
int flat_json_binary_object_iter_next(FlatJsonBinaryObjectIter *iter,
                                      const char **out_key, size_t *out_key_length,
                                      FlatJsonBinaryValue *out_value);
int flat_json_binary_array_iter_init(const FlatJsonBinaryValue *value,
                                     FlatJsonBinaryArrayIter *iter);
int flat_json_binary_array_iter_next(FlatJsonBinaryArrayIter *iter,
                                     FlatJsonBinaryValue *out_value);

#ifdef __cplusplus
}
#endif
#endif
