#ifndef FLAT_DBLM_KEY_SEGMENTS_H
#define FLAT_DBLM_KEY_SEGMENTS_H
#include <stddef.h>
#include <stdint.h>
#define FLAT_DBLM_KEY_TAG_FIELD_MAX 255u
typedef enum { FLAT_DBLM_TAG_BOOL=0, FLAT_DBLM_TAG_INT=1, FLAT_DBLM_TAG_STRING=2 } FlatDblmTagKind;
typedef struct {
    FlatDblmTagKind kind;
    char *field;
    int boolean_value;
    int64_t integer_value;
    char *string_value;
} FlatDblmKeyTag;
typedef struct {
    FlatDblmKeyTag *tags;
    size_t count;
    int opted_out;
} FlatDblmKeySegments;
/* Parses a primary key's slash-separated Key Tags. '#' at byte zero opts out.
 * On error returns -1 and sets err to dblm.key_tag.syntax:<reason>@<byte>.
 * The result owns all strings and must be released with destroy(). */
int flat_dblm_key_segments_parse(const char *key, size_t key_len,
                                 FlatDblmKeySegments *out,
                                 char *err, size_t err_size);
void flat_dblm_key_segments_destroy(FlatDblmKeySegments *segments);
#endif
