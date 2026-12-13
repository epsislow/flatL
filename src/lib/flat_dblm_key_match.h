#ifndef FLAT_DBLM_KEY_MATCH_H
#define FLAT_DBLM_KEY_MATCH_H
#include "flat_dblm_key_query.h"
#include "flat_dblm_key_segments.h"
#include <stddef.h>
/* Evaluates a parsed Key Tags AST against parsed primary-key tags.
 * Returns 0 and writes 0/1 to matched, or -1 for an invalid AST/input.
 * The AST and segment list remain owned by their respective callers. */
int flat_dblm_key_query_match(const FlatDblmKeyQuery *query,
                              const FlatDblmKeySegments *segments,
                              int *matched, char *err, size_t err_size);
#endif
