#ifndef FLAT_RUNTIME_LIMITS_H
#define FLAT_RUNTIME_LIMITS_H

#include <stddef.h>
#include <stdint.h>

typedef struct FlatCollectionPool FlatCollectionPool;
typedef struct FlatStringPool FlatStringPool;

#define FLAT_RUNTIME_LIMIT_UNLIMITED (-1)

#define FLAT_RLIMIT_LIST_MAX_ELEMENTS (1u << 0)
#define FLAT_RLIMIT_LIST_MAX_LIVE (1u << 1)
#define FLAT_RLIMIT_OBJ_MAX_FIELDS (1u << 2)
#define FLAT_RLIMIT_OBJ_MAX_LIVE (1u << 3)
#define FLAT_RLIMIT_STRING_MAX_INLINE (1u << 4)
#define FLAT_RLIMIT_STRING_POOL_SLOTS (1u << 5)
#define FLAT_RLIMIT_STRING_POOL_TOTAL_BYTES (1u << 6)

typedef struct FlatRuntimeLimits {
    int32_t list_max_elements;
    int32_t list_max_live;
    int32_t obj_max_fields;
    int32_t obj_max_live;
    int32_t string_max_inline;
    int32_t string_pool_slots;
    int32_t string_pool_total_bytes;
} FlatRuntimeLimits;

void flat_runtime_limits_clear(FlatRuntimeLimits *lim);

/* Returns 1 if line consumed, 0 if not a pool-limit @ directive, -1 on error. */
int flat_runtime_limits_parse_line(const char *line, FlatRuntimeLimits *lim, uint8_t *mask_inout,
                                   char *err, size_t err_size);

int32_t flat_runtime_limit_resolve(int32_t configured);

void flat_coll_apply_runtime_limits(FlatCollectionPool *coll, const FlatRuntimeLimits *lim,
                                    uint8_t mask);
void flat_pool_apply_runtime_limits(FlatStringPool *pool, const FlatRuntimeLimits *lim,
                                    uint8_t mask);

int32_t flat_coll_limit_list_elems(const FlatCollectionPool *coll);
int32_t flat_coll_limit_list_live(const FlatCollectionPool *coll);
int32_t flat_coll_limit_obj_fields(const FlatCollectionPool *coll);
int32_t flat_coll_limit_obj_live(const FlatCollectionPool *coll);

int32_t flat_pool_limit_inline_bytes(const FlatStringPool *pool);
int32_t flat_pool_limit_slots(const FlatStringPool *pool);
int32_t flat_pool_limit_total_bytes(const FlatStringPool *pool);

#define FLAT_FB_PLMT_MAGIC 0x504c4d54u /* PLMT */
#define FLAT_FB_PLMT_VERSION 1u

size_t flat_fb_plmt_section_size(void);
int flat_fb_write_plmt_section(void *buf, size_t buf_sz, const FlatRuntimeLimits *lim,
                               uint8_t mask);
int flat_fb_parse_plmt_section(const uint8_t *sec, size_t sec_len, FlatRuntimeLimits *lim_out,
                               uint8_t *mask_out);

#endif