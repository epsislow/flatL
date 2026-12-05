#include "flat_list_shape.h"
#include "flat_mem_stats.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    FlatValue *items;
    int len;
    int cap;
} ListBody;

typedef struct {
    char key[FLAT_OBJ_KEY_MAX + 1];
    FlatValue val;
} ObjEntry;

typedef struct {
    ObjEntry *entries;
    int len;
    int cap;
} ObjBody;

struct FlatCollectionPool {
    ListBody lists[FLAT_COLL_MAX_LISTS];
    int list_bind[FLAT_COLL_MAX_LISTS];
    unsigned char list_active[FLAT_COLL_MAX_LISTS];
    int list_free[FLAT_COLL_MAX_LISTS];
    int list_free_n;
    unsigned char list_sh_valid[FLAT_COLL_MAX_LISTS];
    unsigned char list_sh_rect[FLAT_COLL_MAX_LISTS];
    unsigned char list_sh_rank[FLAT_COLL_MAX_LISTS];
    unsigned char list_sh_dims_n[FLAT_COLL_MAX_LISTS];
    uint16_t list_sh_dims[FLAT_COLL_MAX_LISTS][FLAT_LIST_TYPED_MAX_RANK];
    unsigned char list_sh_elem_kind[FLAT_COLL_MAX_LISTS];
    unsigned char list_sh_elem_known[FLAT_COLL_MAX_LISTS];
    unsigned char list_sh_source[FLAT_COLL_MAX_LISTS];

    ObjBody objects[FLAT_COLL_MAX_OBJECTS];
    int obj_bind[FLAT_COLL_MAX_OBJECTS];
    unsigned char obj_active[FLAT_COLL_MAX_OBJECTS];
    int obj_free[FLAT_COLL_MAX_OBJECTS];
    int obj_free_n;

    FlatMemLiveStats *live;
    FlatMemAllocatorStats *allocator_stats;
};

static int list_slot_valid(const FlatCollectionPool *pool, uint32_t id) {
    return pool && id < (uint32_t)FLAT_COLL_MAX_LISTS && pool->list_active[id];
}

static int obj_slot_valid(const FlatCollectionPool *pool, uint32_t id) {
    return pool && id < (uint32_t)FLAT_COLL_MAX_OBJECTS && pool->obj_active[id];
}

static void elem_bind(FlatCollectionPool *pool, FlatStringPool *str_pool, const FlatValue *v) {
    flat_value_retain(pool, str_pool, v);
    flat_value_live_bind(pool ? pool->live : NULL, v);
}

static void elem_unbind(FlatCollectionPool *pool, FlatStringPool *str_pool, const FlatValue *v) {
    flat_value_live_unbind(pool ? pool->live : NULL, v);
    flat_value_release(pool, str_pool, v);
}

/* COW helpers allocate a new slot via *_empty, which reaps bindCount==0 collections.
   Literals parsed as call args ({}, []) are not bound yet — pin them until elem_bind. */
static void cow_pin_ephemeral(const FlatValue *v, FlatCollectionPool *coll,
                              FlatStringPool *str_pool) {
    if (v && (v->tag == VAL_LIST || v->tag == VAL_OBJECT)) {
        flat_value_retain(coll, str_pool, v);
    }
}

static void cow_unpin_ephemeral(const FlatValue *v, FlatCollectionPool *coll,
                                FlatStringPool *str_pool) {
    if (v && (v->tag == VAL_LIST || v->tag == VAL_OBJECT)) {
        flat_value_release(coll, str_pool, v);
    }
}

void flat_coll_set_live_stats(FlatCollectionPool *pool, FlatMemLiveStats *stats) {
    if (pool) pool->live = stats;
}

void flat_coll_set_allocator_stats(FlatCollectionPool *pool, FlatMemAllocatorStats *stats) {
    if (!pool || pool->allocator_stats == stats) return;
    pool->allocator_stats = stats;
    flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_COLLECTION, sizeof *pool);
}

static int coll_live_list_slots(const FlatCollectionPool *pool) {
    int i;
    int n = 0;
    if (!pool) {
        return 0;
    }
    for (i = 0; i < FLAT_COLL_MAX_LISTS; i++) {
        if (pool->list_active[i] && pool->list_bind[i] > 0) {
            n++;
        }
    }
    return n;
}

static int coll_live_obj_slots(const FlatCollectionPool *pool) {
    int i;
    int n = 0;
    if (!pool) {
        return 0;
    }
    for (i = 0; i < FLAT_COLL_MAX_OBJECTS; i++) {
        if (pool->obj_active[i] && pool->obj_bind[i] > 0) {
            n++;
        }
    }
    return n;
}

static void list_body_release_elements(FlatCollectionPool *coll, FlatStringPool *pool,
                                         const ListBody *lb) {
    int i;
    if (!lb) {
        return;
    }
    for (i = 0; i < lb->len; i++) {
        elem_unbind(coll, pool, &lb->items[i]);
    }
}

static void obj_body_release_entries(FlatCollectionPool *coll, FlatStringPool *pool,
                                     const ObjBody *ob) {
    int i;
    if (!ob) {
        return;
    }
    for (i = 0; i < ob->len; i++) {
        elem_unbind(coll, pool, &ob->entries[i].val);
    }
}

static void list_slot_destroy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t id) {
    ListBody *lb;

    if (!pool || !list_slot_valid(pool, id)) {
        return;
    }
    lb = &pool->lists[id];
    list_body_release_elements(pool, str_pool, lb);
    if (lb->items) {
        free(lb->items);
        flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                (size_t)lb->cap * sizeof(FlatValue));
    }
    memset(lb, 0, sizeof *lb);
    pool->list_bind[id] = 0;
    pool->list_active[id] = 0;
    flat_coll_shape_slot_clear(pool, id);
    if (pool->list_free_n < FLAT_COLL_MAX_LISTS) {
        pool->list_free[pool->list_free_n++] = (int)id;
    }
}

static void obj_slot_destroy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t id) {
    ObjBody *ob;

    if (!pool || !obj_slot_valid(pool, id)) {
        return;
    }
    ob = &pool->objects[id];
    obj_body_release_entries(pool, str_pool, ob);
    if (ob->entries) {
        free(ob->entries);
        flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                (size_t)ob->cap * sizeof(ObjEntry));
    }
    memset(ob, 0, sizeof *ob);
    pool->obj_bind[id] = 0;
    pool->obj_active[id] = 0;
    if (pool->obj_free_n < FLAT_COLL_MAX_OBJECTS) {
        pool->obj_free[pool->obj_free_n++] = (int)id;
    }
}

static void coll_retain_list(FlatCollectionPool *pool, uint32_t id) {
    if (list_slot_valid(pool, id)) {
        pool->list_bind[id]++;
    }
}

static void coll_release_list(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t id) {
    if (!list_slot_valid(pool, id)) {
        return;
    }
    if (pool->list_bind[id] > 0) {
        pool->list_bind[id]--;
    }
    if (pool->list_bind[id] == 0) {
        list_slot_destroy(pool, str_pool, id);
    }
}

static void coll_retain_obj(FlatCollectionPool *pool, uint32_t id) {
    if (obj_slot_valid(pool, id)) {
        pool->obj_bind[id]++;
    }
}

static void coll_release_obj(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t id) {
    if (!obj_slot_valid(pool, id)) {
        return;
    }
    if (pool->obj_bind[id] > 0) {
        pool->obj_bind[id]--;
    }
    if (pool->obj_bind[id] == 0) {
        obj_slot_destroy(pool, str_pool, id);
    }
}

static void list_reap_idle_slots(FlatCollectionPool *pool, FlatStringPool *str_pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < FLAT_COLL_MAX_LISTS; i++) {
        if (pool->list_active[i] && pool->list_bind[i] == 0) {
            list_slot_destroy(pool, str_pool, (uint32_t)i);
        }
    }
}

static void obj_reap_idle_slots(FlatCollectionPool *pool, FlatStringPool *str_pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < FLAT_COLL_MAX_OBJECTS; i++) {
        if (pool->obj_active[i] && pool->obj_bind[i] == 0) {
            obj_slot_destroy(pool, str_pool, (uint32_t)i);
        }
    }
}

static int list_slot_alloc(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t *out_id) {
    uint32_t id;

    if (!pool || !out_id) {
        return -1;
    }
    list_reap_idle_slots(pool, str_pool);
    if (coll_live_list_slots(pool) >= FLAT_COLL_MAX_LISTS) {
        return -1;
    }
    if (pool->list_free_n > 0) {
        id = (uint32_t)pool->list_free[--pool->list_free_n];
    } else {
        for (id = 0; id < (uint32_t)FLAT_COLL_MAX_LISTS; id++) {
            if (!pool->list_active[id]) {
                break;
            }
        }
        if (id >= (uint32_t)FLAT_COLL_MAX_LISTS) {
            return -1;
        }
    }
    memset(&pool->lists[id], 0, sizeof pool->lists[id]);
    pool->list_bind[id] = 0;
    pool->list_active[id] = 1;
    flat_coll_shape_slot_clear(pool, id);
    *out_id = id;
    return 0;
}

static int list_id_in_set(uint32_t id, const uint32_t *ids, int ids_n) {
    int i;

    if (!ids || ids_n <= 0) {
        return 0;
    }
    for (i = 0; i < ids_n; i++) {
        if (ids[i] == id) {
            return 1;
        }
    }
    return 0;
}

static int list_slot_alloc_avoid(FlatCollectionPool *pool, FlatStringPool *str_pool,
                                 const uint32_t *avoid, int avoid_n, uint32_t *out_id) {
    int i;
    uint32_t id;

    if (!pool || !out_id) {
        return -1;
    }
    list_reap_idle_slots(pool, str_pool);
    if (coll_live_list_slots(pool) >= FLAT_COLL_MAX_LISTS) {
        return -1;
    }
    for (i = pool->list_free_n - 1; i >= 0; i--) {
        id = (uint32_t)pool->list_free[i];
        if (pool->list_active[id]) {
            continue;
        }
        if (list_id_in_set(id, avoid, avoid_n)) {
            continue;
        }
        pool->list_free[i] = pool->list_free[--pool->list_free_n];
        goto activate;
    }
    for (id = 0; id < (uint32_t)FLAT_COLL_MAX_LISTS; id++) {
        if (!pool->list_active[id] && !list_id_in_set(id, avoid, avoid_n)) {
            goto activate;
        }
    }
    return -1;

activate:
    memset(&pool->lists[id], 0, sizeof pool->lists[id]);
    pool->list_bind[id] = 0;
    pool->list_active[id] = 1;
    flat_coll_shape_slot_clear(pool, id);
    *out_id = id;
    return 0;
}

static int obj_slot_alloc(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t *out_id) {
    uint32_t id;

    if (!pool || !out_id) {
        return -1;
    }
    obj_reap_idle_slots(pool, str_pool);
    if (coll_live_obj_slots(pool) >= FLAT_COLL_MAX_OBJECTS) {
        return -1;
    }
    if (pool->obj_free_n > 0) {
        id = (uint32_t)pool->obj_free[--pool->obj_free_n];
    } else {
        for (id = 0; id < (uint32_t)FLAT_COLL_MAX_OBJECTS; id++) {
            if (!pool->obj_active[id]) {
                break;
            }
        }
        if (id >= (uint32_t)FLAT_COLL_MAX_OBJECTS) {
            return -1;
        }
    }
    memset(&pool->objects[id], 0, sizeof pool->objects[id]);
    pool->obj_bind[id] = 0;
    pool->obj_active[id] = 1;
    *out_id = id;
    return 0;
}

void flat_coll_reap_idle(FlatCollectionPool *pool, FlatStringPool *str_pool) {
    list_reap_idle_slots(pool, str_pool);
    obj_reap_idle_slots(pool, str_pool);
}

int flat_coll_live_list_count(const FlatCollectionPool *pool) {
    return coll_live_list_slots(pool);
}

int flat_coll_live_object_count(const FlatCollectionPool *pool) {
    return coll_live_obj_slots(pool);
}

FlatCollectionPool *flat_coll_create(void) {
    return calloc(1, sizeof(FlatCollectionPool));
}

void flat_coll_destroy(FlatCollectionPool *pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < FLAT_COLL_MAX_LISTS; i++) {
        if (pool->list_active[i]) {
            pool->list_bind[i] = 1;
            list_slot_destroy(pool, NULL, (uint32_t)i);
        }
    }
    for (i = 0; i < FLAT_COLL_MAX_OBJECTS; i++) {
        if (pool->obj_active[i]) {
            pool->obj_bind[i] = 1;
            obj_slot_destroy(pool, NULL, (uint32_t)i);
        }
    }
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof *pool);
    free(pool);
}

static int list_grow(FlatCollectionPool *pool, ListBody *lb, int need) {
    FlatValue *n;
    int ncap;
    if (need <= lb->cap) {
        return 0;
    }
    ncap = lb->cap ? lb->cap * 2 : 8;
    while (ncap < need) {
        ncap *= 2;
    }
    if (ncap > FLAT_LIST_MAX_ELEMS) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    n = realloc(lb->items, (size_t)ncap * sizeof(FlatValue));
    if (!n) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    if (lb->cap == 0) flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                               (size_t)ncap * sizeof(FlatValue));
    else flat_mem_allocator_resize(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                   (size_t)lb->cap * sizeof(FlatValue),
                                   (size_t)ncap * sizeof(FlatValue));
    lb->items = n;
    lb->cap = ncap;
    return 0;
}

static int obj_grow(FlatCollectionPool *pool, ObjBody *ob, int need) {
    ObjEntry *n;
    int ncap;
    if (need <= ob->cap) {
        return 0;
    }
    ncap = ob->cap ? ob->cap * 2 : 8;
    while (ncap < need) {
        ncap *= 2;
    }
    if (ncap > FLAT_OBJ_MAX_KEYS) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    n = realloc(ob->entries, (size_t)ncap * sizeof(ObjEntry));
    if (!n) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    if (ob->cap == 0) flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                               (size_t)ncap * sizeof(ObjEntry));
    else flat_mem_allocator_resize(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                   (size_t)ob->cap * sizeof(ObjEntry),
                                   (size_t)ncap * sizeof(ObjEntry));
    ob->entries = n;
    ob->cap = ncap;
    return 0;
}

int flat_list_empty(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t *out_id) {
    return list_slot_alloc(pool, str_pool, out_id);
}

int flat_list_len(const FlatCollectionPool *pool, uint32_t list_id, int *out_len) {
    if (!pool || !out_len || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    *out_len = pool->lists[list_id].len;
    return 0;
}

int flat_list_get(const FlatCollectionPool *pool, uint32_t list_id, int index, FlatValue *out) {
    const ListBody *lb;
    if (!pool || !out || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    lb = &pool->lists[list_id];
    if (index < 0 || index >= lb->len) {
        return -1;
    }
    *out = lb->items[index];
    return 0;
}

static int list_clone_append(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t src_id,
                             const FlatValue *extra, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int i;

    if (!pool || !out_id || !list_slot_valid(pool, src_id)) {
        return -1;
    }
    src = &pool->lists[src_id];
    flat_value_set_list(&src_pin, src_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (extra) {
        cow_pin_ephemeral(extra, pool, str_pool);
    }
    if (src->len + (extra ? 1 : 0) > FLAT_LIST_MAX_ELEMS) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        if (extra) {
            cow_unpin_ephemeral(extra, pool, str_pool);
        }
        return -1;
    }
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        if (extra) {
            cow_unpin_ephemeral(extra, pool, str_pool);
        }
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (list_grow(pool, dst, src->len + (extra ? 1 : 0)) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        if (extra) {
            cow_unpin_ephemeral(extra, pool, str_pool);
        }
        return -1;
    }
    for (i = 0; i < src->len; i++) {
        dst->items[i] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i]);
    }
    dst->len = src->len;
    if (extra) {
        dst->items[dst->len++] = *extra;
        elem_bind(pool, str_pool, extra);
        cow_unpin_ephemeral(extra, pool, str_pool);
    }
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_list_push_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                        const FlatValue *item, uint32_t *out_id) {
    return list_clone_append(pool, str_pool, list_id, item, out_id);
}

int flat_list_insert_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                          int index, const FlatValue *item, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int i;

    if (!pool || !item || !out_id || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    src = &pool->lists[list_id];
    if (index < 0 || index > src->len) {
        return -1;
    }
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    cow_pin_ephemeral(item, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(item, pool, str_pool);
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (list_grow(pool, dst, src->len + 1) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(item, pool, str_pool);
        return -1;
    }
    for (i = 0; i < index; i++) {
        dst->items[i] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i]);
    }
    dst->items[index] = *item;
    elem_bind(pool, str_pool, item);
    for (i = index; i < src->len; i++) {
        dst->items[i + 1] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i + 1]);
    }
    dst->len = src->len + 1;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    cow_unpin_ephemeral(item, pool, str_pool);
    return 0;
}

int flat_list_prepend_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                           const FlatValue *item, uint32_t *out_id) {
    return flat_list_insert_copy(pool, str_pool, list_id, 0, item, out_id);
}

int flat_list_set_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                       int index, const FlatValue *val, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int i;

    if (!pool || !val || !out_id || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    src = &pool->lists[list_id];
    if (index < 0 || index >= src->len) {
        return -1;
    }
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    cow_pin_ephemeral(val, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(val, pool, str_pool);
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (list_grow(pool, dst, src->len) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(val, pool, str_pool);
        return -1;
    }
    for (i = 0; i < src->len; i++) {
        dst->items[i] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i]);
    }
    dst->len = src->len;
    elem_unbind(pool, str_pool, &dst->items[index]); /* drop the copy made above */
    dst->items[index] = *val;
    elem_bind(pool, str_pool, val);
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    cow_unpin_ephemeral(val, pool, str_pool);
    return 0;
}

int flat_list_remove_at_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                             int index, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int i;

    if (!pool || !out_id || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    src = &pool->lists[list_id];
    if (index < 0 || index >= src->len) {
        return -1;
    }
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (src->len - 1 > 0 && list_grow(pool, dst, src->len - 1) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    for (i = 0; i < index; i++) {
        dst->items[i] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i]);
    }
    for (i = index + 1; i < src->len; i++) {
        dst->items[i - 1] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[i - 1]);
    }
    dst->len = src->len - 1;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_list_slice_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                         int start, int end, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int n;
    int i;

    if (!pool || !out_id || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    src = &pool->lists[list_id];
    if (start < 0 || end < start || end > src->len) {
        return -1;
    }
    n = end - start;
    /* flat_list_empty() reaps every unbound list. Keep the source alive while
       allocating the destination, otherwise an ephemeral source can be freed
       and its slot immediately reused as the empty destination. */
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (n > 0 && list_grow(pool, dst, n) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    for (i = 0; i < n; i++) {
        dst->items[i] = src->items[start + i];
        elem_bind(pool, str_pool, &dst->items[i]);
    }
    dst->len = n;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_list_splice_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t list_id,
                          int start, int count, uint32_t *out_id) {
    const ListBody *src;
    ListBody *dst;
    FlatValue src_pin;
    int new_len;
    int i;
    int j;

    if (!pool || !out_id || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    src = &pool->lists[list_id];
    if (start < 0 || count < 0 || start + count > src->len) {
        return -1;
    }
    new_len = src->len - count;
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = &pool->lists[*out_id];
    if (new_len > 0 && list_grow(pool, dst, new_len) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    j = 0;
    for (i = 0; i < src->len; i++) {
        if (i >= start && i < start + count) {
            continue;
        }
        dst->items[j] = src->items[i];
        elem_bind(pool, str_pool, &dst->items[j]);
        j++;
    }
    dst->len = new_len;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_list_index_of(const FlatCollectionPool *pool, const FlatStringPool *str_pool,
                       uint32_t list_id, const FlatValue *needle, int *out_index) {
    const ListBody *lb;
    int i;

    if (!pool || !needle || !out_index || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    lb = &pool->lists[list_id];
    for (i = 0; i < lb->len; i++) {
        if (flat_value_equals(&lb->items[i], needle, str_pool)) {
            *out_index = i;
            return 0;
        }
    }
    *out_index = -1;
    return 0;
}

int flat_list_build(FlatCollectionPool *pool, FlatStringPool *str_pool, const FlatValue *items,
                    int count, uint32_t *out_id) {
    ListBody *lb;
    int i;

    if (!pool || !out_id || count < 0 || count > FLAT_LIST_MAX_ELEMS) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        cow_pin_ephemeral(&items[i], pool, str_pool);
    }
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&items[i], pool, str_pool);
        }
        return -1;
    }
    lb = &pool->lists[*out_id];
    if (count == 0) {
        return 0;
    }
    if (list_grow(pool, lb, count) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&items[i], pool, str_pool);
        }
        return -1;
    }
    for (i = 0; i < count; i++) {
        lb->items[i] = items[i];
        elem_bind(pool, str_pool, &lb->items[i]);
        cow_unpin_ephemeral(&items[i], pool, str_pool);
    }
    lb->len = count;
    return 0;
}

int flat_list_build_disjoint(FlatCollectionPool *pool, FlatStringPool *str_pool,
                             const FlatValue *items, int count, const uint32_t *avoid, int avoid_n,
                             uint32_t *out_id) {
    ListBody *lb;
    int i;

    if (!pool || !out_id || count < 0 || count > FLAT_LIST_MAX_ELEMS) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        cow_pin_ephemeral(&items[i], pool, str_pool);
    }
    if (list_slot_alloc_avoid(pool, str_pool, avoid, avoid_n, out_id) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&items[i], pool, str_pool);
        }
        return -1;
    }
    lb = &pool->lists[*out_id];
    if (count == 0) {
        return 0;
    }
    if (list_grow(pool, lb, count) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&items[i], pool, str_pool);
        }
        return -1;
    }
    for (i = 0; i < count; i++) {
        lb->items[i] = items[i];
        elem_bind(pool, str_pool, &lb->items[i]);
        cow_unpin_ephemeral(&items[i], pool, str_pool);
    }
    lb->len = count;
    return 0;
}

int flat_obj_empty(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t *out_id) {
    return obj_slot_alloc(pool, str_pool, out_id);
}

static int obj_find(const ObjBody *ob, const char *key) {
    int i;
    for (i = 0; i < ob->len; i++) {
        if (strcmp(ob->entries[i].key, key) == 0) {
            return i;
        }
    }
    return -1;
}

int flat_obj_len(const FlatCollectionPool *pool, uint32_t obj_id, int *out_len) {
    if (!pool || !out_len || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    *out_len = pool->objects[obj_id].len;
    return 0;
}

int flat_obj_entry_at(const FlatCollectionPool *pool, uint32_t obj_id, int index,
                      const char **out_key, FlatValue *out_val) {
    const ObjBody *ob;
    if (!pool || index < 0 || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    ob = &pool->objects[obj_id];
    if (index >= ob->len) {
        return -1;
    }
    if (out_key) {
        *out_key = ob->entries[index].key;
    }
    if (out_val) {
        *out_val = ob->entries[index].val;
    }
    return 0;
}

int flat_obj_get(const FlatCollectionPool *pool, uint32_t obj_id, const char *key,
                 FlatValue *out) {
    const ObjBody *ob;
    int ix;

    if (!pool || !key || !out || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    ob = &pool->objects[obj_id];
    ix = obj_find(ob, key);
    if (ix < 0) {
        return -1;
    }
    *out = ob->entries[ix].val;
    return 0;
}

int flat_obj_set_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t obj_id,
                      const char *key, const FlatValue *val, uint32_t *out_id) {
    const ObjBody *src;
    ObjBody *dst;
    FlatValue src_pin;
    int i;
    int ix;

    if (!pool || !key || !val || !out_id || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    if (strlen(key) > FLAT_OBJ_KEY_MAX) {
        return -1;
    }
    src = &pool->objects[obj_id];
    flat_value_set_object(&src_pin, obj_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    cow_pin_ephemeral(val, pool, str_pool);
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(val, pool, str_pool);
        return -1;
    }
    dst = &pool->objects[*out_id];
    if (obj_grow(pool, dst, src->len + 1) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(val, pool, str_pool);
        return -1;
    }
    for (i = 0; i < src->len; i++) {
        dst->entries[i] = src->entries[i];
        elem_bind(pool, str_pool, &dst->entries[i].val);
    }
    dst->len = src->len;
    ix = obj_find(dst, key);
    if (ix >= 0) {
        elem_unbind(pool, str_pool, &dst->entries[ix].val); /* drop the copy made above */
        dst->entries[ix].val = *val;
        elem_bind(pool, str_pool, val);
    } else {
        if (dst->len >= FLAT_OBJ_MAX_KEYS) {
            cow_unpin_ephemeral(&src_pin, pool, str_pool);
            cow_unpin_ephemeral(val, pool, str_pool);
            return -1;
        }
        snprintf(dst->entries[dst->len].key, sizeof dst->entries[dst->len].key, "%s", key);
        dst->entries[dst->len].val = *val;
        elem_bind(pool, str_pool, val);
        dst->len++;
    }
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    cow_unpin_ephemeral(val, pool, str_pool);
    return 0;
}

int flat_obj_clone_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t obj_id,
                        uint32_t *out_id) {
    const ObjBody *src;
    ObjBody *dst;
    FlatValue src_pin;
    int i;

    if (!pool || !out_id || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    src = &pool->objects[obj_id];
    flat_value_set_object(&src_pin, obj_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = &pool->objects[*out_id];
    if (src->len > 0 && obj_grow(pool, dst, src->len) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    for (i = 0; i < src->len; i++) {
        dst->entries[i] = src->entries[i];
        elem_bind(pool, str_pool, &dst->entries[i].val);
    }
    dst->len = src->len;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_obj_remove_copy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t obj_id,
                         const char *key, uint32_t *out_id) {
    const ObjBody *src;
    ObjBody *dst;
    FlatValue src_pin;
    int i;
    int ix;
    int dst_i;

    if (!pool || !key || !out_id || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    if (strlen(key) > FLAT_OBJ_KEY_MAX) {
        return -1;
    }
    src = &pool->objects[obj_id];
    ix = obj_find(src, key);
    if (ix < 0) {
        return flat_obj_clone_copy(pool, str_pool, obj_id, out_id);
    }
    flat_value_set_object(&src_pin, obj_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = &pool->objects[*out_id];
    if (src->len - 1 > 0 && obj_grow(pool, dst, src->len - 1) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst_i = 0;
    for (i = 0; i < src->len; i++) {
        if (i == ix) {
            continue;
        }
        dst->entries[dst_i] = src->entries[i];
        elem_bind(pool, str_pool, &dst->entries[dst_i].val);
        dst_i++;
    }
    dst->len = dst_i;
    cow_unpin_ephemeral(&src_pin, pool, str_pool);
    return 0;
}

int flat_obj_build(FlatCollectionPool *pool, FlatStringPool *str_pool,
                   const char (*keys)[FLAT_OBJ_KEY_MAX + 1], const FlatValue *vals, int count,
                   uint32_t *out_id) {
    ObjBody *ob;
    int i;

    if (!pool || !keys || !vals || !out_id || count < 0 || count > FLAT_OBJ_MAX_KEYS) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        cow_pin_ephemeral(&vals[i], pool, str_pool);
    }
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&vals[i], pool, str_pool);
        }
        return -1;
    }
    ob = &pool->objects[*out_id];
    if (count == 0) {
        return 0;
    }
    if (obj_grow(pool, ob, count) != 0) {
        for (i = 0; i < count; i++) {
            cow_unpin_ephemeral(&vals[i], pool, str_pool);
        }
        return -1;
    }
    for (i = 0; i < count; i++) {
        snprintf(ob->entries[i].key, sizeof ob->entries[i].key, "%s", keys[i]);
        ob->entries[i].val = vals[i];
        elem_bind(pool, str_pool, &vals[i]);
        cow_unpin_ephemeral(&vals[i], pool, str_pool);
    }
    ob->len = count;
    return 0;
}

void flat_value_retain(FlatCollectionPool *coll, FlatStringPool *pool, const FlatValue *v) {
    if (!v) {
        return;
    }
    switch (v->tag) {
    case VAL_STR_REF:
        flat_pool_retain(pool, v->u.ref_id);
        break;
    case VAL_LIST:
        coll_retain_list(coll, v->u.coll_id);
        break;
    case VAL_OBJECT:
        coll_retain_obj(coll, v->u.coll_id);
        break;
    default:
        break;
    }
}

void flat_value_release(FlatCollectionPool *coll, FlatStringPool *pool, const FlatValue *v) {
    if (!v) {
        return;
    }
    switch (v->tag) {
    case VAL_STR_REF:
        flat_pool_release(pool, v->u.ref_id);
        break;
    case VAL_LIST:
        coll_release_list(coll, pool, v->u.coll_id);
        break;
    case VAL_OBJECT:
        coll_release_obj(coll, pool, v->u.coll_id);
        break;
    default:
        break;
    }
}

int flat_value_set_list(FlatValue *v, uint32_t list_id) {
    if (!v) {
        return -1;
    }
    v->tag = VAL_LIST;
    v->u.coll_id = list_id;
    return 0;
}

int flat_value_set_object(FlatValue *v, uint32_t obj_id) {
    if (!v) {
        return -1;
    }
    v->tag = VAL_OBJECT;
    v->u.coll_id = obj_id;
    return 0;
}

void flat_coll_shape_slot_clear(FlatCollectionPool *pool, uint32_t id) {
    if (!pool || id >= (uint32_t)FLAT_COLL_MAX_LISTS) {
        return;
    }
    pool->list_sh_valid[id] = 0;
    pool->list_sh_rect[id] = 0;
    pool->list_sh_rank[id] = 0;
    pool->list_sh_dims_n[id] = 0;
    pool->list_sh_elem_kind[id] = (unsigned char)FLAT_SLOT_TYPE_NONE;
    pool->list_sh_elem_known[id] = 0;
    pool->list_sh_source[id] = (unsigned char)FLAT_LIST_SHAPE_SRC_NONE;
    memset(pool->list_sh_dims[id], 0, sizeof pool->list_sh_dims[id]);
}

int flat_coll_shape_slot_read(const FlatCollectionPool *pool, uint32_t id, FlatListShapeInfo *out) {
    int i;

    if (!pool || !out || id >= (uint32_t)FLAT_COLL_MAX_LISTS || !pool->list_sh_valid[id]) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    out->valid = 1;
    out->rect = pool->list_sh_rect[id];
    out->rank = pool->list_sh_rank[id];
    out->dims_n = pool->list_sh_dims_n[id];
    for (i = 0; i < (int)out->dims_n && i < FLAT_LIST_TYPED_MAX_RANK; i++) {
        out->dims[i] = pool->list_sh_dims[id][i];
    }
    out->elem_kind = (FlatSlotTypeKind)pool->list_sh_elem_kind[id];
    out->elem_known = pool->list_sh_elem_known[id];
    out->source = (FlatListShapeSource)pool->list_sh_source[id];
    return 0;
}

void flat_coll_shape_slot_write(FlatCollectionPool *pool, uint32_t id, const FlatListShapeInfo *info) {
    int i;

    if (!pool || !info || id >= (uint32_t)FLAT_COLL_MAX_LISTS) {
        return;
    }
    if (!info->valid) {
        flat_coll_shape_slot_clear(pool, id);
        return;
    }
    pool->list_sh_valid[id] = 1;
    pool->list_sh_rect[id] = info->rect;
    pool->list_sh_rank[id] = info->rank;
    pool->list_sh_dims_n[id] = info->dims_n;
    memset(pool->list_sh_dims[id], 0, sizeof pool->list_sh_dims[id]);
    for (i = 0; i < (int)info->dims_n && i < FLAT_LIST_TYPED_MAX_RANK; i++) {
        pool->list_sh_dims[id][i] = info->dims[i];
    }
    pool->list_sh_elem_kind[id] = (unsigned char)info->elem_kind;
    pool->list_sh_elem_known[id] = info->elem_known;
    pool->list_sh_source[id] = (unsigned char)info->source;
}
