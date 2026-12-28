#include "flat_number.h"
#include "flat_runtime_limits.h"
#include "flat_value.h"
#include "flat_mem_stats.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t *data;
    size_t len;
    int parent_id;
    size_t offset;
    int refcnt;
    unsigned char in_use;
} PoolSlot;

struct FlatStringPool {
    PoolSlot *slots;
    int slot_count; /* high-water mark of slot indices ever used */
    int slot_capacity;
    int *free_list;
    int free_n;
    int free_capacity;
    int live_count; /* in_use slots (owned + slice views), always <= FLAT_POOL_MAX_SLOTS */
    size_t total_bytes; /* owned bytes currently live */
    FlatMemAllocatorStats *allocator_stats;
    int32_t lim_max_inline;
    int32_t lim_max_slots;
    int32_t lim_max_total_bytes;
};

FlatStringPool *flat_pool_create(void) {
    FlatStringPool *pool = calloc(1, sizeof(FlatStringPool));

    if (pool) {
        pool->lim_max_inline = FLAT_INLINE_STR_MAX;
        pool->lim_max_slots = FLAT_POOL_MAX_SLOTS;
        pool->lim_max_total_bytes = (int32_t)FLAT_POOL_MAX_TOTAL;
    }
    return pool;
}

static int32_t pool_lim_slots(const FlatStringPool *pool) {
    return pool ? pool->lim_max_slots : FLAT_POOL_MAX_SLOTS;
}

static int32_t pool_lim_total(const FlatStringPool *pool) {
    return pool ? pool->lim_max_total_bytes : (int32_t)FLAT_POOL_MAX_TOTAL;
}

static int32_t pool_lim_inline(const FlatStringPool *pool) {
    return pool ? pool->lim_max_inline : FLAT_INLINE_STR_MAX;
}

void flat_pool_apply_runtime_limits(FlatStringPool *pool, const FlatRuntimeLimits *lim,
                                    uint8_t mask) {
    if (!pool) {
        return;
    }
    if (lim && (mask & FLAT_RLIMIT_STRING_MAX_INLINE)) {
        int32_t n = flat_runtime_limit_resolve(lim->string_max_inline);
        if (n > FLAT_INLINE_STR_MAX) {
            n = FLAT_INLINE_STR_MAX;
        }
        pool->lim_max_inline = n;
    }
    if (lim && (mask & FLAT_RLIMIT_STRING_POOL_SLOTS)) {
        pool->lim_max_slots = flat_runtime_limit_resolve(lim->string_pool_slots);
    }
    if (lim && (mask & FLAT_RLIMIT_STRING_POOL_TOTAL_BYTES)) {
        pool->lim_max_total_bytes = flat_runtime_limit_resolve(lim->string_pool_total_bytes);
    }
}

int32_t flat_pool_limit_inline_bytes(const FlatStringPool *pool) {
    return pool_lim_inline(pool);
}

int32_t flat_pool_limit_slots(const FlatStringPool *pool) {
    return pool_lim_slots(pool);
}

int32_t flat_pool_limit_total_bytes(const FlatStringPool *pool) {
    return pool_lim_total(pool);
}

void flat_pool_destroy(FlatStringPool *pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < pool->slot_count; i++) {
        PoolSlot *s = &pool->slots[i];
        if (s->in_use && s->parent_id < 0 && s->data) {
            free(s->data);
            flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, s->len);
        }
    }
    free(pool->slots);
    free(pool->free_list);
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
                            (size_t)pool->slot_capacity * sizeof(PoolSlot));
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
                            (size_t)pool->free_capacity * sizeof(int));
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, sizeof *pool);
    free(pool);
}

void flat_pool_set_allocator_stats(FlatStringPool *pool, FlatMemAllocatorStats *stats) {
    if (!pool || pool->allocator_stats == stats) return;
    pool->allocator_stats = stats;
    flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_STRING, sizeof *pool);
    if (pool->slot_capacity > 0) flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_STRING,
        (size_t)pool->slot_capacity * sizeof(PoolSlot));
    if (pool->free_capacity > 0) flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_STRING,
        (size_t)pool->free_capacity * sizeof(int));
}

static int pool_slot_active(const FlatStringPool *pool, int id) {
    return pool && id >= 0 && id < pool->slot_count && pool->slots[id].in_use;
}

/* Resolve only active (in_use) slots. A slot that was released to refcnt 0 is no longer
 * in_use, so stale ids never resolve. Fresh allocations (refcnt 0, not yet bound) are
 * still active until the VM reaps idle slots at an instruction boundary. */
static const uint8_t *pool_resolve(const FlatStringPool *pool, int id, size_t *out_len) {
    const PoolSlot *s;
    if (!pool_slot_active(pool, id)) {
        return NULL;
    }
    s = &pool->slots[id];
    if (s->parent_id >= 0) {
        const uint8_t *base;
        if (!pool_slot_active(pool, s->parent_id)) {
            return NULL;
        }
        base = pool_resolve(pool, s->parent_id, NULL);
        if (!base || s->offset + s->len > pool->slots[s->parent_id].len) {
            return NULL;
        }
        if (out_len) {
            *out_len = s->len;
        }
        return base + s->offset;
    }
    if (out_len) {
        *out_len = s->len;
    }
    /* Owned empty slot: data may be NULL with len 0 (mem.ref_empty). Still readable. */
    if (!s->data && s->len == 0) {
        return (const uint8_t *)"";
    }
    if (!s->data) {
        return NULL;
    }
    return s->data;
}

const uint8_t *flat_pool_read(const FlatStringPool *pool, uint32_t id, size_t *out_len) {
    return pool_resolve(pool, (int)id, out_len);
}

int flat_pool_slot_in_use(const FlatStringPool *pool, uint32_t id) {
    return pool_slot_active(pool, (int)id) ? 1 : 0;
}

static void pool_slot_free(FlatStringPool *pool, int id);

void flat_pool_retain(FlatStringPool *pool, uint32_t id) {
    if (!pool_slot_active(pool, (int)id)) {
        return;
    }
    pool->slots[id].refcnt++;
}

void flat_pool_release(FlatStringPool *pool, uint32_t id) {
    PoolSlot *s;
    if (!pool_slot_active(pool, (int)id)) {
        return;
    }
    s = &pool->slots[id];
    if (s->refcnt > 0) {
        s->refcnt--;
    }
    if (s->refcnt == 0) {
        pool_slot_free(pool, (int)id);
    }
}

static void pool_slot_free(FlatStringPool *pool, int id) {
    PoolSlot *s = &pool->slots[id];
    int parent = s->parent_id;

    if (parent < 0) {
        if (s->data) {
            free(s->data);
            flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, s->len);
        }
        if (pool->total_bytes >= s->len) {
            pool->total_bytes -= s->len;
        } else {
            pool->total_bytes = 0;
        }
    }
    memset(s, 0, sizeof *s);
    s->parent_id = -1;
    pool->live_count--;
    pool->free_list[pool->free_n++] = id;
    if (parent >= 0) {
        flat_pool_release(pool, (uint32_t)parent); /* unpin parent */
    }
}

static int pool_slots_reserve(FlatStringPool *pool, int need) {
    int cap;
    int max_slots;
    PoolSlot *slots;
    int *free_list;

    if (need <= pool->slot_capacity && need <= pool->free_capacity) {
        return 0;
    }
    max_slots = pool_lim_slots(pool);
    if (need > max_slots) {
        return -1;
    }
    cap = pool->slot_capacity > pool->free_capacity ? pool->slot_capacity : pool->free_capacity;
    if (cap < need) {
        cap = need;
    }
    while (cap < need) {
        cap *= 2;
    }
    if (cap > max_slots) {
        cap = max_slots;
    }
    if (cap < need) {
        return -1;
    }
    slots = (PoolSlot *)calloc((size_t)cap, sizeof(PoolSlot));
    free_list = (int *)malloc((size_t)cap * sizeof(int));
    if (!slots || !free_list) {
        free(slots);
        free(free_list);
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    if (pool->slot_count > 0) memcpy(slots, pool->slots, (size_t)pool->slot_count * sizeof(PoolSlot));
    if (pool->free_n > 0) memcpy(free_list, pool->free_list, (size_t)pool->free_n * sizeof(int));
    free(pool->slots);
    free(pool->free_list);
    if (pool->slot_capacity > 0) {
        flat_mem_allocator_resize(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
            (size_t)pool->slot_capacity * sizeof(PoolSlot), (size_t)cap * sizeof(PoolSlot));
    } else {
        flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
                                 (size_t)cap * sizeof(PoolSlot));
    }
    if (pool->free_capacity > 0) {
        flat_mem_allocator_resize(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
            (size_t)pool->free_capacity * sizeof(int), (size_t)cap * sizeof(int));
    } else {
        flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
                                 (size_t)cap * sizeof(int));
    }
    pool->slots = slots;
    pool->free_list = free_list;
    pool->slot_capacity = cap;
    pool->free_capacity = cap;
    return 0;
}

static int pool_slot_take(FlatStringPool *pool, uint32_t *out_id) {
    int id;
    if (pool->live_count >= pool_lim_slots(pool)) {
        return -1;
    }
    if (pool->free_n == 0 && pool->slot_count >= pool->slot_capacity &&
        pool_slots_reserve(pool, pool->slot_count + 1) != 0) return -1;
    if (pool->free_n > 0) {
        id = pool->free_list[--pool->free_n];
    } else if (pool->slot_count < pool_lim_slots(pool)) {
        id = pool->slot_count++;
    } else {
        return -1;
    }
    memset(&pool->slots[id], 0, sizeof pool->slots[id]);
    pool->slots[id].parent_id = -1;
    pool->slots[id].in_use = 1;
    pool->live_count++;
    *out_id = (uint32_t)id;
    return 0;
}

int flat_pool_alloc_copy(FlatStringPool *pool, const void *data, size_t len, uint32_t *out_id) {
    PoolSlot *s;
    uint8_t *copy;
    uint32_t id;

    if (!pool || !data || !out_id || len == 0) {
        return -1;
    }
    if (len > FLAT_POOL_MAX_CHUNK || pool->total_bytes + (size_t)len > (size_t)pool_lim_total(pool) ||
        pool->live_count >= pool_lim_slots(pool)) {
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    copy = malloc(len);
    if (!copy) {
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    memcpy(copy, data, len);
    if (pool_slot_take(pool, &id) != 0) {
        free(copy);
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    s = &pool->slots[id];
    s->data = copy;
    s->len = len;
    s->refcnt = 0; /* first bind comes from flat_value_retain */
    pool->total_bytes += len;
    flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, len);
    *out_id = id;
    return 0;
}

int flat_pool_alloc_take(FlatStringPool *pool, void *data, size_t len, uint32_t *out_id) {
    PoolSlot *slot;
    uint32_t id;
    if (!pool || !data || !out_id || len == 0 ||
        len > FLAT_POOL_MAX_CHUNK || pool->total_bytes > (size_t)pool_lim_total(pool) - len ||
        pool_slot_take(pool, &id) != 0) {
        if (pool) flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    slot = &pool->slots[id];
    slot->data = (uint8_t *)data;
    slot->len = len;
    slot->refcnt = 0;
    pool->total_bytes += len;
    flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, len);
    *out_id = id;
    return 0;
}

int flat_pool_alloc_empty(FlatStringPool *pool, uint32_t *out_id) {
    PoolSlot *s;
    uint32_t id;

    if (!pool || !out_id) {
        return -1;
    }
    if (pool->live_count >= pool_lim_slots(pool)) {
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    if (pool_slot_take(pool, &id) != 0) {
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    s = &pool->slots[id];
    s->data = NULL;
    s->len = 0;
    s->refcnt = 0;
    *out_id = id;
    return 0;
}

int flat_pool_clear_owned(FlatStringPool *pool, uint32_t id) {
    PoolSlot *s;

    if (!pool || !pool_slot_active(pool, (int)id)) {
        return -1;
    }
    s = &pool->slots[id];
    if (s->parent_id >= 0) {
        return -1;
    }
    if (s->data) {
        if (pool->total_bytes >= s->len) {
            pool->total_bytes -= s->len;
        } else {
            pool->total_bytes = 0;
        }
        free(s->data);
        flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, s->len);
        s->data = NULL;
    }
    s->len = 0;
    return 0;
}

int flat_pool_append(FlatStringPool *pool, uint32_t id, const void *data, size_t len) {
    PoolSlot *s;
    uint8_t *grown;

    if (!pool || !data || len == 0 || !pool_slot_active(pool, (int)id)) {
        return -1;
    }
    s = &pool->slots[id];
    if (s->parent_id >= 0) {
        return -1;
    }
    if (s->len + len > FLAT_POOL_MAX_CHUNK ||
        pool->total_bytes + len > (size_t)pool_lim_total(pool)) {
        return -1;
    }
    grown = realloc(s->data, s->len + len);
    if (!grown) {
        flat_mem_allocator_fail(pool->allocator_stats);
        return -1;
    }
    memcpy(grown + s->len, data, len);
    pool->total_bytes += len;
    if (!s->data && s->len == 0)
        flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_STRING, len);
    else
        flat_mem_allocator_resize(pool->allocator_stats, FLAT_MEM_ALLOC_STRING,
                                  s->len, s->len + len);
    s->data = grown;
    s->len += len;
    return 0;
}

int flat_pool_slice(FlatStringPool *pool, uint32_t parent_id, size_t offset, size_t len,
                    uint32_t *out_id) {
    PoolSlot *s;
    uint32_t id;
    size_t plen;

    if (!pool || !out_id || !pool_slot_active(pool, (int)parent_id)) {
        return -1;
    }
    plen = pool->slots[parent_id].len;
    if (offset > plen || len > plen - offset) {
        return -1;
    }
    if (pool_slot_take(pool, &id) != 0) {
        return -1;
    }
    s = &pool->slots[id];
    s->data = NULL;
    s->len = len;
    s->parent_id = (int)parent_id;
    s->offset = offset;
    s->refcnt = 0;
    pool->slots[parent_id].refcnt++; /* pin parent while the view lives */
    *out_id = id;
    return 0;
}

int flat_pool_live_slot_count(const FlatStringPool *pool) {
    return pool ? pool->live_count : 0;
}

size_t flat_pool_bytes_used(const FlatStringPool *pool) {
    return pool ? pool->total_bytes : 0;
}

void flat_pool_reap_idle(FlatStringPool *pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < pool->slot_count; i++) {
        if (pool->slots[i].in_use && pool->slots[i].refcnt == 0) {
            pool_slot_free(pool, i);
        }
    }
}

int flat_value_set_bool(FlatValue *v, int b) {
    if (!v) {
        return -1;
    }
    v->tag = VAL_BOOL;
    v->u.boolean = b ? 1 : 0;
    return 0;
}

int flat_value_set_number(FlatValue *v, double n) {
    if (!v) {
        return -1;
    }
    flat_number_init_legacy_double(v, n);
    return 0;
}

int flat_value_set_str_inline(FlatValue *v, const char *s, size_t len) {
    if (!v || !s) {
        return -1;
    }
    if (len > FLAT_INLINE_STR_MAX) {
        return -1;
    }
    v->tag = VAL_STR_INLINE;
    memcpy(v->u.ins.bytes, s, len);
    v->u.ins.bytes[len] = '\0';
    v->u.ins.len = len;
    return 0;
}

int flat_value_set_str_ref(FlatValue *v, uint32_t ref_id) {
    if (!v) {
        return -1;
    }
    v->tag = VAL_STR_REF;
    v->u.ref_id = ref_id;
    return 0;
}

int flat_value_str_equal_cstr(const FlatValue *v, const FlatStringPool *pool, const char *lit,
                              size_t lit_len) {
    if (!v || !lit) {
        return 0;
    }
    if (v->tag == VAL_STR_INLINE) {
        return v->u.ins.len == lit_len && memcmp(v->u.ins.bytes, lit, lit_len) == 0;
    }
    if (v->tag == VAL_STR_REF && pool) {
        size_t len = 0;
        const uint8_t *p = pool_resolve(pool, (int)v->u.ref_id, &len);
        return p && len == lit_len && memcmp(p, lit, lit_len) == 0;
    }
    return 0;
}

static int str_values_equal(const FlatValue *a, const FlatValue *b, const FlatStringPool *pool) {
    size_t la = 0, lb = 0;
    const uint8_t *pa = NULL;
    const uint8_t *pb = NULL;

    if (a->tag == VAL_STR_INLINE) {
        pa = (const uint8_t *)a->u.ins.bytes;
        la = a->u.ins.len;
    } else if (a->tag == VAL_STR_REF) {
        pa = pool_resolve(pool, (int)a->u.ref_id, &la);
    } else {
        return 0;
    }
    if (b->tag == VAL_STR_INLINE) {
        pb = (const uint8_t *)b->u.ins.bytes;
        lb = b->u.ins.len;
    } else if (b->tag == VAL_STR_REF) {
        pb = pool_resolve(pool, (int)b->u.ref_id, &lb);
    } else {
        return 0;
    }
    return pa && pb && la == lb && memcmp(pa, pb, la) == 0;
}

int flat_value_equals(const FlatValue *a, const FlatValue *b, const FlatStringPool *pool) {
    if (!a || !b) {
        return 0;
    }
    if (a->tag == VAL_STR_INLINE || a->tag == VAL_STR_REF) {
        if (b->tag == VAL_STR_INLINE || b->tag == VAL_STR_REF) {
            return str_values_equal(a, b, pool);
        }
        return 0;
    }
    if (a->tag != b->tag) {
        return 0;
    }
    switch (a->tag) {
    case VAL_BOOL:
        return a->u.boolean == b->u.boolean;
    case VAL_NUMBER:
        return flat_number_equals(a, b);
    case VAL_LIST:
    case VAL_OBJECT:
        return a->u.coll_id == b->u.coll_id;
    case VAL_NULL:
        return 1;
    default:
        return 0;
    }
}

int flat_value_set_null(FlatValue *v) {
    if (!v) {
        return -1;
    }
    v->tag = VAL_NULL;
    return 0;
}

int flat_value_compare_number(const FlatValue *v, double rhs, int op) {
    FlatValue tmp;
    char panic[32];
    int rc;

    if (!v || v->tag != VAL_NUMBER) {
        return 0;
    }
    flat_number_init_legacy_double(&tmp, rhs);
    rc = flat_number_compare_rel(v, &tmp, op, panic, sizeof panic);
    if (rc == -2) {
        return 0;
    }
    return rc ? 1 : 0;
}

int flat_value_get_cstr(const FlatValue *v, const FlatStringPool *pool, char *buf, size_t buf_size) {
    if (!v || !buf || buf_size == 0) {
        return -1;
    }
    if (v->tag == VAL_STR_INLINE) {
        size_t n = v->u.ins.len;
        if (n >= buf_size) {
            n = buf_size - 1;
        }
        memcpy(buf, v->u.ins.bytes, n);
        buf[n] = '\0';
        return 0;
    }
    if (v->tag == VAL_STR_REF && pool) {
        size_t len = 0;
        const uint8_t *p = pool_resolve(pool, (int)v->u.ref_id, &len);
        size_t n;
        if (!p) {
            buf[0] = '\0';
            return -1;
        }
        n = len;
        if (n >= buf_size) {
            n = buf_size - 1;
        }
        memcpy(buf, p, n);
        buf[n] = '\0';
        return 0;
    }
    buf[0] = '\0';
    return -1;
}
