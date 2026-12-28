#include "flat_list_shape.h"
#include "flat_mem_stats.h"
#include "flat_runtime_limits.h"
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
    ListBody **lists;
    int *list_bind;
    unsigned char *list_active;
    int *list_free;
    int list_free_n;
    int list_capacity;
    unsigned char *list_sh_valid;
    unsigned char *list_sh_rect;
    unsigned char *list_sh_rank;
    unsigned char *list_sh_dims_n;
    uint16_t (*list_sh_dims)[FLAT_LIST_TYPED_MAX_RANK];
    unsigned char *list_sh_elem_kind;
    unsigned char *list_sh_elem_known;
    unsigned char *list_sh_source;

    ObjBody **objects;
    int *obj_bind;
    unsigned char *obj_active;
    int *obj_free;
    int obj_free_n;
    int obj_capacity;

    FlatMemLiveStats *live;
    FlatMemAllocatorStats *allocator_stats;
    int32_t lim_list_elems;
    int32_t lim_list_live;
    int32_t lim_obj_fields;
    int32_t lim_obj_live;
};

static int32_t coll_lim_list_elems(const FlatCollectionPool *p) {
    return p ? p->lim_list_elems : FLAT_LIST_MAX_ELEMS;
}

static int32_t coll_lim_list_live(const FlatCollectionPool *p) {
    return p ? p->lim_list_live : FLAT_COLL_MAX_LISTS;
}

static int32_t coll_lim_obj_fields(const FlatCollectionPool *p) {
    return p ? p->lim_obj_fields : FLAT_OBJ_MAX_KEYS;
}

static int32_t coll_lim_obj_live(const FlatCollectionPool *p) {
    return p ? p->lim_obj_live : FLAT_COLL_MAX_OBJECTS;
}

static int list_reserve(FlatCollectionPool *p, int need) {
    int cap;
    int max_live;
    ListBody **lists; int *binds, *free_ids;
    unsigned char *active, *valid, *rect, *rank, *dims_n, *kind, *known, *source;
    uint16_t (*dims)[FLAT_LIST_TYPED_MAX_RANK];
    size_t oldb, newb;
    if (need <= p->list_capacity) {
        return 0;
    }
    max_live = coll_lim_list_live(p);
    if (need > max_live) {
        return -1;
    }
    cap = p->list_capacity ? p->list_capacity * 2 : need;
    while (cap < need) {
        cap *= 2;
    }
    if (cap > max_live) {
        cap = max_live;
    }
    if (cap < need) {
        return -1;
    }
    lists=calloc((size_t)cap,sizeof(*lists)); binds=calloc((size_t)cap,sizeof(*binds));
    free_ids=malloc((size_t)cap*sizeof(*free_ids)); active=calloc((size_t)cap,1);
    valid=calloc((size_t)cap,1); rect=calloc((size_t)cap,1); rank=calloc((size_t)cap,1);
    dims_n=calloc((size_t)cap,1); dims=calloc((size_t)cap,sizeof(*dims));
    kind=calloc((size_t)cap,1); known=calloc((size_t)cap,1); source=calloc((size_t)cap,1);
    if (!lists||!binds||!free_ids||!active||!valid||!rect||!rank||!dims_n||!dims||!kind||!known||!source) goto fail;
    if (p->list_capacity) {
#define CPY(dst,src,type) memcpy((dst),(src),(size_t)p->list_capacity*sizeof(type))
        CPY(lists,p->lists,ListBody *); CPY(binds,p->list_bind,int); CPY(active,p->list_active,unsigned char);
        CPY(valid,p->list_sh_valid,unsigned char); CPY(rect,p->list_sh_rect,unsigned char);
        CPY(rank,p->list_sh_rank,unsigned char); CPY(dims_n,p->list_sh_dims_n,unsigned char);
        CPY(dims,p->list_sh_dims,uint16_t[FLAT_LIST_TYPED_MAX_RANK]);
        CPY(kind,p->list_sh_elem_kind,unsigned char); CPY(known,p->list_sh_elem_known,unsigned char);
        CPY(source,p->list_sh_source,unsigned char);
#undef CPY
    }
    if (p->list_free_n) memcpy(free_ids,p->list_free,(size_t)p->list_free_n*sizeof(int));
    oldb=(size_t)p->list_capacity*(sizeof(ListBody *)+sizeof(int)*2+sizeof(unsigned char)*8+sizeof(uint16_t)*FLAT_LIST_TYPED_MAX_RANK);
    newb=(size_t)cap*(sizeof(ListBody *)+sizeof(int)*2+sizeof(unsigned char)*8+sizeof(uint16_t)*FLAT_LIST_TYPED_MAX_RANK);
    free(p->lists);free(p->list_bind);free(p->list_active);free(p->list_free);free(p->list_sh_valid);free(p->list_sh_rect);free(p->list_sh_rank);free(p->list_sh_dims_n);free(p->list_sh_dims);free(p->list_sh_elem_kind);free(p->list_sh_elem_known);free(p->list_sh_source);
    p->lists=lists;p->list_bind=binds;p->list_active=active;p->list_free=free_ids;p->list_sh_valid=valid;p->list_sh_rect=rect;p->list_sh_rank=rank;p->list_sh_dims_n=dims_n;p->list_sh_dims=dims;p->list_sh_elem_kind=kind;p->list_sh_elem_known=known;p->list_sh_source=source;p->list_capacity=cap;
    if (oldb > 0) flat_mem_allocator_resize(p->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, oldb, newb);
    else flat_mem_allocator_alloc(p->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, newb);
    return 0;
fail:
    free(lists);free(binds);free(free_ids);free(active);free(valid);free(rect);free(rank);free(dims_n);free(dims);free(kind);free(known);free(source);
    flat_mem_allocator_fail(p->allocator_stats); return -1;
}

static int obj_reserve(FlatCollectionPool *p, int need) {
    int cap;
    int max_live;
    ObjBody **objects;
    int *binds, *free_ids;
    unsigned char *active;
    size_t oldb, newb;
    if (need <= p->obj_capacity) {
        return 0;
    }
    max_live = coll_lim_obj_live(p);
    if (need > max_live) {
        return -1;
    }
    cap = p->obj_capacity ? p->obj_capacity * 2 : need;
    while (cap < need) {
        cap *= 2;
    }
    if (cap > max_live) {
        cap = max_live;
    }
    if (cap < need) {
        return -1;
    }
    objects=calloc((size_t)cap,sizeof(*objects));binds=calloc((size_t)cap,sizeof(*binds));free_ids=malloc((size_t)cap*sizeof(*free_ids));active=calloc((size_t)cap,1);
    if(!objects||!binds||!free_ids||!active){free(objects);free(binds);free(free_ids);free(active);flat_mem_allocator_fail(p->allocator_stats);return -1;}
    if(p->obj_capacity){memcpy(objects,p->objects,(size_t)p->obj_capacity*sizeof(*objects));memcpy(binds,p->obj_bind,(size_t)p->obj_capacity*sizeof(*binds));memcpy(active,p->obj_active,(size_t)p->obj_capacity);}
    if(p->obj_free_n)memcpy(free_ids,p->obj_free,(size_t)p->obj_free_n*sizeof(int));
    oldb=(size_t)p->obj_capacity*(sizeof(ObjBody *)+sizeof(int)*2+sizeof(unsigned char));newb=(size_t)cap*(sizeof(ObjBody *)+sizeof(int)*2+sizeof(unsigned char));
    free(p->objects);free(p->obj_bind);free(p->obj_active);free(p->obj_free);
    p->objects=objects;p->obj_bind=binds;p->obj_active=active;p->obj_free=free_ids;p->obj_capacity=cap;
    if (oldb > 0) flat_mem_allocator_resize(p->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, oldb, newb);
    else flat_mem_allocator_alloc(p->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, newb);
    return 0;
}

static int list_slot_valid(const FlatCollectionPool *pool, uint32_t id) {
    return pool && id < (uint32_t)pool->list_capacity && pool->list_active[id];
}

static int obj_slot_valid(const FlatCollectionPool *pool, uint32_t id) {
    return pool && id < (uint32_t)pool->obj_capacity && pool->obj_active[id];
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
    if (pool->list_capacity > 0) flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_COLLECTION,
        (size_t)pool->list_capacity * (sizeof(ListBody *) + sizeof(int) * 2 + sizeof(unsigned char) * 8 + sizeof(uint16_t) * FLAT_LIST_TYPED_MAX_RANK));
    if (pool->obj_capacity > 0) flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_COLLECTION,
        (size_t)pool->obj_capacity * (sizeof(ObjBody *) + sizeof(int) * 2 + sizeof(unsigned char)));
    { int i; for (i = 0; i < pool->list_capacity; i++) if (pool->lists[i])
        flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ListBody));
      for (i = 0; i < pool->obj_capacity; i++) if (pool->objects[i])
        flat_mem_allocator_alloc(stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ObjBody)); }
}

static int coll_live_list_slots(const FlatCollectionPool *pool) {
    int i;
    int n = 0;
    if (!pool) {
        return 0;
    }
    for (i = 0; i < pool->list_capacity; i++) {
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
    for (i = 0; i < pool->obj_capacity; i++) {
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
    lb = pool->lists[id];
    if (!lb) return;
    list_body_release_elements(pool, str_pool, lb);
    if (lb->items) {
        free(lb->items);
        flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                (size_t)lb->cap * sizeof(FlatValue));
    }
    free(lb);
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ListBody));
    pool->lists[id] = NULL;
    pool->list_bind[id] = 0;
    pool->list_active[id] = 0;
    flat_coll_shape_slot_clear(pool, id);
    if (pool->list_free_n < pool->list_capacity) {
        pool->list_free[pool->list_free_n++] = (int)id;
    }
}

static void obj_slot_destroy(FlatCollectionPool *pool, FlatStringPool *str_pool, uint32_t id) {
    ObjBody *ob;

    if (!pool || !obj_slot_valid(pool, id)) {
        return;
    }
    ob = pool->objects[id];
    if (!ob) return;
    obj_body_release_entries(pool, str_pool, ob);
    if (ob->entries) {
        free(ob->entries);
        flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
                                (size_t)ob->cap * sizeof(ObjEntry));
    }
    free(ob);
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ObjBody));
    pool->objects[id] = NULL;
    pool->obj_bind[id] = 0;
    pool->obj_active[id] = 0;
    if (pool->obj_free_n < pool->obj_capacity) {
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
    for (i = 0; i < pool->list_capacity; i++) {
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
    for (i = 0; i < pool->obj_capacity; i++) {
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
    if (coll_live_list_slots(pool) >= coll_lim_list_live(pool)) {
        return -1;
    }
    if (pool->list_free_n == 0 && pool->list_capacity < coll_lim_list_live(pool) &&
        list_reserve(pool, pool->list_capacity + 1) != 0) {
        return -1;
    }
    if (pool->list_free_n > 0) {
        id = (uint32_t)pool->list_free[--pool->list_free_n];
    } else {
        for (id = 0; id < (uint32_t)pool->list_capacity; id++) {
            if (!pool->list_active[id]) {
                break;
            }
        }
        if (id >= (uint32_t)pool->list_capacity) {
            return -1;
        }
    }
    pool->lists[id] = (ListBody *)calloc(1, sizeof(ListBody));
    if (!pool->lists[id]) { flat_mem_allocator_fail(pool->allocator_stats); return -1; }
    flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ListBody));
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
    if (coll_live_list_slots(pool) >= coll_lim_list_live(pool)) {
        return -1;
    }
    if (pool->list_free_n == 0 && pool->list_capacity < coll_lim_list_live(pool) &&
        list_reserve(pool, pool->list_capacity + 1) != 0) {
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
    for (id = 0; id < (uint32_t)pool->list_capacity; id++) {
        if (!pool->list_active[id] && !list_id_in_set(id, avoid, avoid_n)) {
            goto activate;
        }
    }
    return -1;

activate:
    pool->lists[id] = (ListBody *)calloc(1, sizeof(ListBody));
    if (!pool->lists[id]) { flat_mem_allocator_fail(pool->allocator_stats); return -1; }
    flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ListBody));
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
    if (coll_live_obj_slots(pool) >= coll_lim_obj_live(pool)) {
        return -1;
    }
    if (pool->obj_free_n == 0 && pool->obj_capacity < coll_lim_obj_live(pool) &&
        obj_reserve(pool, pool->obj_capacity + 1) != 0) {
        return -1;
    }
    if (pool->obj_free_n > 0) {
        id = (uint32_t)pool->obj_free[--pool->obj_free_n];
    } else {
        for (id = 0; id < (uint32_t)pool->obj_capacity; id++) {
            if (!pool->obj_active[id]) {
                break;
            }
        }
        if (id >= (uint32_t)pool->obj_capacity) {
            return -1;
        }
    }
    pool->objects[id] = (ObjBody *)calloc(1, sizeof(ObjBody));
    if (!pool->objects[id]) { flat_mem_allocator_fail(pool->allocator_stats); return -1; }
    flat_mem_allocator_alloc(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof(ObjBody));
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
    FlatCollectionPool *pool = calloc(1, sizeof(FlatCollectionPool));

    if (pool) {
        pool->lim_list_elems = FLAT_LIST_MAX_ELEMS;
        pool->lim_list_live = FLAT_COLL_MAX_LISTS;
        pool->lim_obj_fields = FLAT_OBJ_MAX_KEYS;
        pool->lim_obj_live = FLAT_COLL_MAX_OBJECTS;
    }
    return pool;
}

void flat_coll_apply_runtime_limits(FlatCollectionPool *coll, const FlatRuntimeLimits *lim,
                                    uint8_t mask) {
    if (!coll) {
        return;
    }
    if (lim && (mask & FLAT_RLIMIT_LIST_MAX_ELEMENTS)) {
        coll->lim_list_elems = flat_runtime_limit_resolve(lim->list_max_elements);
    }
    if (lim && (mask & FLAT_RLIMIT_LIST_MAX_LIVE)) {
        coll->lim_list_live = flat_runtime_limit_resolve(lim->list_max_live);
    }
    if (lim && (mask & FLAT_RLIMIT_OBJ_MAX_FIELDS)) {
        coll->lim_obj_fields = flat_runtime_limit_resolve(lim->obj_max_fields);
    }
    if (lim && (mask & FLAT_RLIMIT_OBJ_MAX_LIVE)) {
        coll->lim_obj_live = flat_runtime_limit_resolve(lim->obj_max_live);
    }
}

int32_t flat_coll_limit_list_elems(const FlatCollectionPool *coll) {
    return coll_lim_list_elems(coll);
}

int32_t flat_coll_limit_list_live(const FlatCollectionPool *coll) {
    return coll_lim_list_live(coll);
}

int32_t flat_coll_limit_obj_fields(const FlatCollectionPool *coll) {
    return coll_lim_obj_fields(coll);
}

int32_t flat_coll_limit_obj_live(const FlatCollectionPool *coll) {
    return coll_lim_obj_live(coll);
}

void flat_coll_destroy(FlatCollectionPool *pool) {
    int i;
    if (!pool) {
        return;
    }
    for (i = 0; i < pool->list_capacity; i++) {
        if (pool->list_active[i]) {
            pool->list_bind[i] = 1;
            list_slot_destroy(pool, NULL, (uint32_t)i);
        }
    }
    for (i = 0; i < pool->obj_capacity; i++) {
        if (pool->obj_active[i]) {
            pool->obj_bind[i] = 1;
            obj_slot_destroy(pool, NULL, (uint32_t)i);
        }
    }
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
        (size_t)pool->list_capacity * (sizeof(ListBody *) + sizeof(int) * 2 + sizeof(unsigned char) * 8 + sizeof(uint16_t) * FLAT_LIST_TYPED_MAX_RANK));
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION,
        (size_t)pool->obj_capacity * (sizeof(ObjBody *) + sizeof(int) * 2 + sizeof(unsigned char)));
    free(pool->lists); free(pool->list_bind); free(pool->list_active); free(pool->list_free);
    free(pool->list_sh_valid); free(pool->list_sh_rect); free(pool->list_sh_rank); free(pool->list_sh_dims_n);
    free(pool->list_sh_dims); free(pool->list_sh_elem_kind); free(pool->list_sh_elem_known); free(pool->list_sh_source);
    free(pool->objects); free(pool->obj_bind); free(pool->obj_active); free(pool->obj_free);
    flat_mem_allocator_free(pool->allocator_stats, FLAT_MEM_ALLOC_COLLECTION, sizeof *pool);
    free(pool);
}

static int list_grow(FlatCollectionPool *pool, ListBody *lb, int need) {
    FlatValue *n;
    int ncap;
    int max_elems;

    if (need <= lb->cap) {
        return 0;
    }
    max_elems = coll_lim_list_elems(pool);
    if (need > max_elems) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    ncap = lb->cap ? lb->cap * 2 : need;
    while (ncap < need) {
        ncap *= 2;
    }
    if (ncap > max_elems) {
        ncap = max_elems;
    }
    if (ncap < need) {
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
    int max_fields;

    if (need <= ob->cap) {
        return 0;
    }
    max_fields = coll_lim_obj_fields(pool);
    if (need > max_fields) {
        flat_mem_allocator_fail(pool ? pool->allocator_stats : NULL);
        return -1;
    }
    ncap = ob->cap ? ob->cap * 2 : need;
    while (ncap < need) {
        ncap *= 2;
    }
    if (ncap > max_fields) {
        ncap = max_fields;
    }
    if (ncap < need) {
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
    *out_len = pool->lists[list_id]->len;
    return 0;
}

int flat_list_index_resolve(int raw_index, int len, int *out_index) {
    int ix;

    if (!out_index || len < 0) {
        return -1;
    }
    ix = raw_index;
    if (ix < 0) {
        ix = len + ix;
    }
    if (ix < 0 || ix >= len) {
        return -1;
    }
    *out_index = ix;
    return 0;
}

int flat_list_insert_index_resolve(int raw_index, int len, int *out_index) {
    int ix;

    if (!out_index || len < 0) {
        return -1;
    }
    ix = raw_index;
    if (ix < 0) {
        ix = len + ix;
    }
    if (ix < 0 || ix > len) {
        return -1;
    }
    *out_index = ix;
    return 0;
}

int flat_list_slice_bound_resolve(int raw_index, int len, int *out_index) {
    int ix;

    if (!out_index || len < 0) {
        return -1;
    }
    ix = raw_index;
    if (ix < 0) {
        ix = len + ix;
    }
    if (ix < 0) {
        ix = 0;
    }
    if (ix > len) {
        ix = len;
    }
    *out_index = ix;
    return 0;
}

int flat_list_get(const FlatCollectionPool *pool, uint32_t list_id, int index, FlatValue *out) {
    const ListBody *lb;
    if (!pool || !out || !list_slot_valid(pool, list_id)) {
        return -1;
    }
    lb = pool->lists[list_id];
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
    src = pool->lists[src_id];
    flat_value_set_list(&src_pin, src_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (extra) {
        cow_pin_ephemeral(extra, pool, str_pool);
    }
    if (src->len + (extra ? 1 : 0) > coll_lim_list_elems(pool)) {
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
    dst = pool->lists[*out_id];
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
    src = pool->lists[list_id];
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
    dst = pool->lists[*out_id];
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
    src = pool->lists[list_id];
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
    dst = pool->lists[*out_id];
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
    src = pool->lists[list_id];
    if (index < 0 || index >= src->len) {
        return -1;
    }
    flat_value_set_list(&src_pin, list_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_list_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = pool->lists[*out_id];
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
    src = pool->lists[list_id];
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
    dst = pool->lists[*out_id];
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
    src = pool->lists[list_id];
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
    dst = pool->lists[*out_id];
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
    lb = pool->lists[list_id];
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

    if (!pool || !out_id || count < 0 || count > coll_lim_list_elems(pool)) {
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
    lb = pool->lists[*out_id];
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

    if (!pool || !out_id || count < 0 || count > coll_lim_list_elems(pool)) {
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
    lb = pool->lists[*out_id];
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
    *out_len = pool->objects[obj_id]->len;
    return 0;
}

int flat_obj_entry_at(const FlatCollectionPool *pool, uint32_t obj_id, int index,
                      const char **out_key, FlatValue *out_val) {
    const ObjBody *ob;
    if (!pool || index < 0 || !obj_slot_valid(pool, obj_id)) {
        return -1;
    }
    ob = pool->objects[obj_id];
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
    ob = pool->objects[obj_id];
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
    src = pool->objects[obj_id];
    flat_value_set_object(&src_pin, obj_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    cow_pin_ephemeral(val, pool, str_pool);
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        cow_unpin_ephemeral(val, pool, str_pool);
        return -1;
    }
    dst = pool->objects[*out_id];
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
        if (dst->len >= coll_lim_obj_fields(pool)) {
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
    src = pool->objects[obj_id];
    flat_value_set_object(&src_pin, obj_id);
    cow_pin_ephemeral(&src_pin, pool, str_pool);
    if (flat_obj_empty(pool, str_pool, out_id) != 0) {
        cow_unpin_ephemeral(&src_pin, pool, str_pool);
        return -1;
    }
    dst = pool->objects[*out_id];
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
    src = pool->objects[obj_id];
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
    dst = pool->objects[*out_id];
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

    if (!pool || !keys || !vals || !out_id || count < 0 || count > coll_lim_obj_fields(pool)) {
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
    ob = pool->objects[*out_id];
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
        /* Bind the value stored in the destination object. Binding the
         * temporary source leaves nested collections in the destination
         * unbound, so a later allocation can reap/reuse their slots. */
        elem_bind(pool, str_pool, &ob->entries[i].val);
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
    if (!pool || id >= (uint32_t)pool->list_capacity) {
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

    if (!pool || !out || id >= (uint32_t)pool->list_capacity || !pool->list_sh_valid[id]) {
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

    if (!pool || !info || id >= (uint32_t)pool->list_capacity) {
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
