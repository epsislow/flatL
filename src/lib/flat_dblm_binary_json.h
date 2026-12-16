#ifndef FLAT_DBLM_BINARY_JSON_H
#define FLAT_DBLM_BINARY_JSON_H
#include "flat_value.h"
#include "flat_json_binary.h"
#include <stddef.h>
#include <stdint.h>
/* Standalone format-1 codec. Returned buffers are owned by the caller (free()). */
int flat_dblm_bjson_encode(const FlatValue *value, const FlatStringPool *strings,
                           const FlatCollectionPool *collections,
                           uint8_t **out_bytes, size_t *out_len);
int flat_dblm_bjson_decode(const void *bytes, size_t len, FlatStringPool *strings,
                           FlatCollectionPool *collections, FlatValue *out_value);
/* Decode only a previously validated non-owning FLJ1 subtree view. */
int flat_dblm_bjson_decode_view(const FlatJsonBinaryValue *view,
                                FlatStringPool *strings,
                                FlatCollectionPool *collections,
                                FlatValue *out_value);
#endif
