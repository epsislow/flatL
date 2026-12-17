#include "flat_dblm_binary_json.h"
#include "flat_number.h"
#include "flat_locale.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BJSON_HEADER 32u
#define NODE_HEADER 12u
#define OBJ_ENTRY 32u
#define ARR_ENTRY 16u
#define BJSON_MAX_DEPTH 128u

enum { BN_NULL=0, BN_BOOL=1, BN_NUMBER=2, BN_STRING=3, BN_OBJECT=4, BN_ARRAY=5 };

static uint64_t bjson_profile_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

typedef struct { uint8_t *p; size_t n, cap; } Buf;
static int reserve(Buf *b, size_t add) {
    size_t need, cap; uint8_t *p;
    if (add > SIZE_MAX-b->n) return -1;
    need=b->n+add;
    if (need<=b->cap) return 0;
    cap=b->cap?b->cap:128;
    while(cap<need){ if(cap>SIZE_MAX/2){cap=need;break;} cap*=2; }
    p=(uint8_t*)realloc(b->p,cap); if(!p)return -1; b->p=p;b->cap=cap;return 0;
}
static int append(Buf*b,const void*p,size_t n){if(reserve(b,n))return -1;if(n)memcpy(b->p+b->n,p,n);b->n+=n;return 0;}
static int zeros(Buf*b,size_t n){if(reserve(b,n))return -1;memset(b->p+b->n,0,n);b->n+=n;return 0;}
static void w16(uint8_t*p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void w32(uint8_t*p,uint32_t v){unsigned i;for(i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static void w64(uint8_t*p,uint64_t v){unsigned i;for(i=0;i<8;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint16_t r16(const uint8_t*p){return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
static uint32_t r32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint64_t r64(const uint8_t*p){uint64_t v=0;int i;for(i=7;i>=0;i--)v=(v<<8)|p[i];return v;}
static int node_encode(Buf*b,const FlatValue*v,const FlatStringPool*sp,const FlatCollectionPool*cp,unsigned depth,size_t*out_off){
    size_t start, plen_at; uint8_t type=0; int i,n;
    if(!v||depth>BJSON_MAX_DEPTH)return -1;
    start=b->n;*out_off=start;
    if(zeros(b,NODE_HEADER))return -1;
    plen_at=start+4;
    switch(v->tag){
    case VAL_NULL: type=BN_NULL; break;
    case VAL_BOOL: type=BN_BOOL; {uint8_t x=(uint8_t)!!v->u.boolean;if(append(b,&x,1))return -1;} break;
    case VAL_NUMBER: {
        uint8_t x[10]; uint64_t bits=0; type=BN_NUMBER;
        x[0]=v->u.number.num_class; x[1]=v->u.number.num_stor;
        switch(v->u.number.num_stor){
        case FLAT_NUM_STOR_F32: { uint32_t fbits=0; memcpy(&fbits,&v->u.number.payload.f32,4); w32(x+2,fbits); w32(x+6,0); break; }
        case FLAT_NUM_STOR_F64: memcpy(&bits,&v->u.number.payload.f64,8); w64(x+2,bits); break;
        default: memcpy(&bits,&v->u.number.payload.u64,8); w64(x+2,bits); break;
        }
        if(append(b,x,sizeof x))return -1;
    } break;
    case VAL_STR_INLINE: case VAL_STR_REF: {
        const void*s;size_t len;type=BN_STRING;
        if(v->tag==VAL_STR_INLINE){s=v->u.ins.bytes;len=v->u.ins.len;}else{s=flat_pool_read(sp,v->u.ref_id,&len);if(!s&&len)return -1;}
        if(append(b,s,len))return -1;
    } break;
    case VAL_OBJECT: {
        uint64_t count; size_t dir, key_at, child_at;
        uint16_t order[FLAT_OBJ_MAX_KEYS];
        type=BN_OBJECT;
        if(flat_obj_len(cp,v->u.coll_id,&n)||n<0||n>FLAT_OBJ_MAX_KEYS)return -1;
        count=(uint64_t)n;
        /* Store members in JSON's canonical bytewise key order. This moves
         * sorting from every get() to the single set()/encode operation. */
        for(i=0;i<n;i++) order[i]=(uint16_t)i;
        for(i=1;i<n;i++) {
            uint16_t item=order[i]; int j=i;
            const char *item_key; FlatValue ignored;
            size_t item_len;
            if(flat_obj_entry_at(cp,v->u.coll_id,item,&item_key,&ignored))return -1;
            item_len=strlen(item_key);
            while(j>0) {
                const char *prev_key; size_t prev_len; int cmp;
                if(flat_obj_entry_at(cp,v->u.coll_id,order[j-1],&prev_key,&ignored))return -1;
                prev_len=strlen(prev_key);
                { size_t common=prev_len<item_len?prev_len:item_len;
                  cmp=common?memcmp(prev_key,item_key,common):0;
                  if(!cmp) cmp=prev_len<item_len?-1:(prev_len>item_len?1:0); }
                if(cmp<=0) break;
                order[j]=order[j-1]; --j;
            }
            order[j]=item;
        }
        if(zeros(b,8+(size_t)n*OBJ_ENTRY))return -1;
        w64(b->p+start+NODE_HEADER,count); dir=start+NODE_HEADER+8;
        for(i=0;i<n;i++){
            const char*k;FlatValue child;size_t child_len;
            if(flat_obj_entry_at(cp,v->u.coll_id,order[i],&k,&child))return -1;
            key_at=b->n;if(append(b,k,strlen(k)))return -1;
            if(node_encode(b,&child,sp,cp,depth+1,&child_at))return -1;
            child_len=b->n-child_at;
            w64(b->p+dir+(size_t)i*OBJ_ENTRY,(uint64_t)key_at);w32(b->p+dir+(size_t)i*OBJ_ENTRY+8,(uint32_t)strlen(k));
            w64(b->p+dir+(size_t)i*OBJ_ENTRY+16,(uint64_t)child_at);w64(b->p+dir+(size_t)i*OBJ_ENTRY+24,(uint64_t)child_len);
        }
    } break;
    case VAL_LIST: {
        uint64_t count;size_t dir,child_at;type=BN_ARRAY;
        if(flat_list_len(cp,v->u.coll_id,&n)||n<0)return -1;
        count=(uint64_t)n;
        if(zeros(b,8+(size_t)n*ARR_ENTRY))return -1;
        w64(b->p+start+NODE_HEADER,count); dir=start+NODE_HEADER+8;
        for(i=0;i<n;i++){FlatValue child;size_t child_len;if(flat_list_get(cp,v->u.coll_id,i,&child))return -1;if(node_encode(b,&child,sp,cp,depth+1,&child_at))return -1;child_len=b->n-child_at;w64(b->p+dir+(size_t)i*ARR_ENTRY,(uint64_t)child_at);w64(b->p+dir+(size_t)i*ARR_ENTRY+8,(uint64_t)child_len);}
    } break;
    default:return -1;
    }
    b->p[start]=type;b->p[start+1]=0;w16(b->p+start+2,0);w64(b->p+plen_at,(uint64_t)(b->n-start-NODE_HEADER));return 0;
}
int flat_dblm_bjson_encode(const FlatValue*v,const FlatStringPool*sp,const FlatCollectionPool*cp,uint8_t**out,size_t*out_len){
    Buf b={0};size_t root;
    if(!v||!sp||!cp||!out||!out_len)return -1;
    if(zeros(&b,BJSON_HEADER)||node_encode(&b,v,sp,cp,0,&root)){free(b.p);return -1;}
    memcpy(b.p,"FLJ1",4);w16(b.p+4,1);w16(b.p+6,0);w64(b.p+8,(uint64_t)b.n);w64(b.p+16,(uint64_t)root);w64(b.p+24,0);
    *out=b.p;*out_len=b.n;return 0;
}
static int range_ok(size_t len,uint64_t off,uint64_t n){return off<=len&&n<=len-(size_t)off;}
static int node_decode(const uint8_t*b,size_t len,size_t off,size_t node_len,FlatStringPool*sp,FlatCollectionPool*cp,FlatValue*out,unsigned depth){
    uint8_t type;uint64_t plen;const uint8_t*p;size_t end;uint32_t id;int i;
    if(depth>BJSON_MAX_DEPTH||!range_ok(len,off,NODE_HEADER)||node_len<NODE_HEADER)return -1;
    p=b+off;type=p[0];plen=r64(p+4);if(p[1]||r16(p+2)||plen!=node_len-NODE_HEADER||!range_ok(len,off+NODE_HEADER,plen))return -1;end=off+node_len;
    switch(type){
    case BN_NULL:if(plen)return -1;return flat_value_set_null(out);
    case BN_BOOL:if(plen!=1||p[NODE_HEADER]>1)return -1;return flat_value_set_bool(out,p[NODE_HEADER]);
    case BN_NUMBER:{const uint8_t*q=p+NODE_HEADER;uint8_t nc,ns;uint64_t bits;if(plen!=10)return -1;nc=q[0];ns=q[1];if(nc>1||ns>FLAT_NUM_STOR_S64)return -1;memset(out,0,sizeof(*out));out->tag=VAL_NUMBER;out->u.number.num_class=nc;out->u.number.num_stor=ns;bits=r64(q+2);memcpy(&out->u.number.payload.u64,&bits,8);if(ns==FLAT_NUM_STOR_F32){uint32_t z=r32(q+2);memcpy(&out->u.number.payload.f32,&z,4);}return 0;}
    case BN_STRING:if(plen>SIZE_MAX)return -1;if(plen<=FLAT_INLINE_STR_MAX)return flat_value_set_str_inline(out,(const char*)p+NODE_HEADER,(size_t)plen);if(flat_pool_alloc_copy(sp,p+NODE_HEADER,(size_t)plen,&id))return -1;return flat_value_set_str_ref(out,id);
    case BN_OBJECT:{
        uint64_t count; size_t d; uint32_t obj; int rc=-1;
        char (*keys)[FLAT_OBJ_KEY_MAX+1]=NULL; FlatValue *values=NULL;
        size_t pinned=0;
        if(plen<8)return -1;
        count=r64(p+NODE_HEADER);
        if(count>FLAT_OBJ_MAX_KEYS||count>(plen-8)/OBJ_ENTRY||count>SIZE_MAX/sizeof(*values)||count>SIZE_MAX/sizeof(*keys))return -1;
        d=off+NODE_HEADER+8;
        /* flat_obj_build() requires non-NULL key/value arrays even when
         * count is zero. Construct empty objects directly instead. */
        if(count==0){
            if(flat_obj_empty(cp,sp,&obj))goto object_done;
            rc=flat_value_set_object(out,obj);
            goto object_done;
        }
        keys=(char (*)[FLAT_OBJ_KEY_MAX+1])calloc((size_t)count,sizeof(*keys));
        values=(FlatValue*)calloc((size_t)count,sizeof(*values));
        if(!keys||!values)goto object_done;
        for(i=0;i<(int)count;i++){
            const uint8_t*e=b+d+(size_t)i*OBJ_ENTRY;
            uint64_t ko=r64(e),co=r64(e+16),cl=r64(e+24); uint32_t kl=r32(e+8);
            if(r32(e+12)||!kl||kl>FLAT_OBJ_KEY_MAX||!range_ok(len,ko,kl)||!range_ok(len,co,cl)||
               ko<d+(size_t)count*OBJ_ENTRY||ko+kl>end||co<d+(size_t)count*OBJ_ENTRY||co+cl>end)goto object_done;
            memcpy(keys[i],b+(size_t)ko,kl); keys[i][kl]=0;
            if(memchr(keys[i],0,kl)||node_decode(b,len,(size_t)co,(size_t)cl,sp,cp,&values[i],depth+1))goto object_done;
            /* Keep each decoded child alive while later siblings allocate
             * collection slots. The builder cannot pin earlier children
             * retroactively after all recursive decodes have completed. */
            flat_value_retain(cp,sp,&values[i]);
            pinned++;
        }
        if(flat_obj_build(cp,sp,(const char (*)[FLAT_OBJ_KEY_MAX+1])keys,values,(int)count,&obj))goto object_done;
        rc=flat_value_set_object(out,obj);
object_done:
        while(pinned)flat_value_release(cp,sp,&values[--pinned]);
        free(keys); free(values); return rc;
    }
    case BN_ARRAY:{
        uint64_t count; size_t d; uint32_t list; FlatValue *items=NULL;
        size_t pinned=0;
        if(plen<8)return -1;
        count=r64(p+NODE_HEADER);
        if(count>FLAT_LIST_MAX_ELEMS||count>(plen-8)/ARR_ENTRY||count>SIZE_MAX/sizeof(*items))return -1;
        d=off+NODE_HEADER+8;
        if(count){items=(FlatValue*)calloc((size_t)count,sizeof(*items));if(!items)return -1;}
        for(i=0;i<(int)count;i++){
            const uint8_t*e=b+d+(size_t)i*ARR_ENTRY;uint64_t co=r64(e),cl=r64(e+8);
            if(!range_ok(len,co,cl)||co<d+(size_t)count*ARR_ENTRY||co+cl>end||
               node_decode(b,len,(size_t)co,(size_t)cl,sp,cp,&items[i],depth+1)){
                while(pinned)flat_value_release(cp,sp,&items[--pinned]);
                free(items);return -1;
            }
            /* As with objects, pin the child immediately: decoding the next
             * sibling may allocate and recycle an unbound collection slot. */
            flat_value_retain(cp,sp,&items[i]);
            pinned++;
        }
        if(flat_list_build(cp,sp,items,(int)count,&list)){
            while(pinned)flat_value_release(cp,sp,&items[--pinned]);
            free(items);return -1;
        }
        while(pinned)flat_value_release(cp,sp,&items[--pinned]);
        free(items);
        return flat_value_set_list(out,list);
    }
    default:return -1;
    }
}
int flat_dblm_bjson_decode(const void*bytes,size_t len,FlatStringPool*sp,FlatCollectionPool*cp,FlatValue*out){
    const uint8_t*b=(const uint8_t*)bytes;uint64_t total,root;size_t node_len;
    if(!b||!sp||!cp||!out||len<BJSON_HEADER||memcmp(b,"FLJ1",4)||r16(b+4)!=1||r16(b+6)||r64(b+24))return -1;
    total=r64(b+8);root=r64(b+16);if(total!=len||root<BJSON_HEADER||!range_ok(len,root,NODE_HEADER))return -1;node_len=(size_t)(len-(size_t)root);return node_decode(b,len,(size_t)root,node_len,sp,cp,out,0);
}


int flat_dblm_bjson_decode_view(const FlatJsonBinaryValue *view,
                                FlatStringPool *sp, FlatCollectionPool *cp,
                                FlatValue *out) {
    if (!view || !view->doc || !view->doc->opened || !view->doc->bytes ||
        !sp || !cp || !out || view->offset > SIZE_MAX ||
        view->length > SIZE_MAX ||
        !range_ok(view->doc->length, view->offset, view->length))
        return -1;
    return node_decode(view->doc->bytes, view->doc->length,
                       (size_t)view->offset, (size_t)view->length,
                       sp, cp, out, 0);
}

/* Direct FLJ1 -> JSON text serializer. It intentionally mirrors the buffered
 * flat_json_stringify() rules, including its current string escaping and
 * number formatting behavior. */
typedef struct {
    char *out;
    size_t capacity;
    size_t length;
} BJsonTextWriter;

static int text_append(BJsonTextWriter *w, const char *bytes, size_t length) {
    if (!w || (!bytes && length) || w->length > w->capacity ||
        length > w->capacity - w->length ||
        w->length + length >= w->capacity)
        return -1;
    if (length) memcpy(w->out + w->length, bytes, length);
    w->length += length;
    return 0;
}

static int text_char(BJsonTextWriter *w, char c) {
    return text_append(w, &c, 1);
}

static int text_string(BJsonTextWriter *w, const char *bytes, size_t length) {
    size_t i = 0, run = 0;
    if ((!bytes && length) || text_char(w, '"') != 0) return -1;
    /* Copy ordinary spans in one operation; only emit a tiny escape sequence
     * for characters that need escaping. Output bytes match the old loop. */
    while (i < length) {
        unsigned char c = (unsigned char)bytes[i];
        const char *escape = NULL;
        size_t escape_length = 0;
        if (c == '"' || c == '\\') { escape = c == '"' ? "\\\"" : "\\\\"; escape_length = 2; }
        else if (c == '\n') { escape = "\\n"; escape_length = 2; }
        else if (c == '\r') { escape = "\\r"; escape_length = 2; }
        else if (c == '\t') { escape = "\\t"; escape_length = 2; }
        if (escape) {
            if (i > run && text_append(w, bytes + run, i - run) != 0) return -1;
            if (text_append(w, escape, escape_length) != 0) return -1;
            ++i; run = i;
        } else ++i;
    }
    if (i > run && text_append(w, bytes + run, i - run) != 0) return -1;
    return text_char(w, '"');
}

static int bjson_key_compare(const char *a, size_t a_len,
                             const char *b, size_t b_len) {
    size_t common = a_len < b_len ? a_len : b_len;
    int cmp = common ? memcmp(a, b, common) : 0;
    if (cmp != 0) return cmp;
    return a_len < b_len ? -1 : (a_len > b_len ? 1 : 0);
}

/* Sort object member indices without allocating or using O(n^2) selection.
 * FLJ1 objects produced by the DBLM codec obey FLAT_OBJ_MAX_KEYS, so a small
 * index array keeps recursive stack use bounded while heapsort is O(n log n).
 */
static int bjson_object_index_compare(const FlatJsonBinaryValue *view,
                                      uint16_t a, uint16_t b, int *result,
                                      FlatDblmBJsonProfile *profile) {
    const char *ka, *kb;
    size_t la, lb;
    FlatJsonBinaryValue va, vb;
    if (flat_json_binary_object_at(view, a, &ka, &la, &va) != 0 ||
        flat_json_binary_object_at(view, b, &kb, &lb, &vb) != 0)
        return -1;
    if (profile) profile->object_comparisons++;
    *result = bjson_key_compare(ka, la, kb, lb);
    if (*result == 0) *result = a < b ? -1 : (a > b ? 1 : 0);
    return 0;
}

static int bjson_object_sift_down(const FlatJsonBinaryValue *view,
                                  uint16_t *indices, uint64_t root,
                                  uint64_t count, FlatDblmBJsonProfile *profile) {
    for (;;) {
        uint64_t child = root * 2 + 1;
        uint64_t swap = root;
        int cmp;
        if (child >= count) return 0;
        if (bjson_object_index_compare(view, indices[swap], indices[child], &cmp, profile) != 0)
            return -1;
        if (cmp < 0) swap = child;
        if (child + 1 < count) {
            if (bjson_object_index_compare(view, indices[swap],
                                           indices[child + 1], &cmp, profile) != 0)
                return -1;
            if (cmp < 0) swap = child + 1;
        }
        if (swap == root) return 0;
        {
            uint16_t tmp = indices[root];
            indices[root] = indices[swap];
            indices[swap] = tmp;
        }
        root = swap;
    }
}

static int bjson_object_is_sorted(const FlatJsonBinaryValue *view,
                                  uint64_t count, int *sorted) {
    uint64_t i;
    const char *previous = NULL;
    size_t previous_length = 0;
    *sorted = 1;
    for (i = 0; i < count; ++i) {
        const char *key; size_t key_length; FlatJsonBinaryValue child;
        if (flat_json_binary_object_at(view, (uint16_t)i, &key, &key_length, &child) != 0) return -1;
        if (i && bjson_key_compare(previous, previous_length, key, key_length) > 0) {
            *sorted = 0;
            return 0;
        }
        previous = key; previous_length = key_length;
    }
    return 0;
}

static int bjson_object_sort_indices(const FlatJsonBinaryValue *view,
                                     uint64_t count, uint16_t *indices,
                                     FlatDblmBJsonProfile *profile) {
    uint64_t start, end;
    if (count > FLAT_OBJ_MAX_KEYS) return -1;
    for (start = 0; start < count; ++start) indices[start] = (uint16_t)start;
    if (count < 2) return 0;
    start = count / 2;
    while (start > 0) {
        --start;
        if (bjson_object_sift_down(view, indices, start, count, profile) != 0) return -1;
    }
    end = count;
    while (end > 1) {
        uint16_t tmp = indices[0];
        indices[0] = indices[end - 1];
        indices[end - 1] = tmp;
        --end;
        if (bjson_object_sift_down(view, indices, 0, end, profile) != 0) return -1;
    }
    return 0;
}

static int bjson_text_value(const FlatJsonBinaryValue *view,
                            BJsonTextWriter *writer, unsigned depth,
                            FlatDblmBJsonProfile *profile) {
    FlatJsonBinaryType type;
    uint64_t phase_start;
    if (!view || !writer || depth > BJSON_MAX_DEPTH) return -1;
    phase_start = profile ? bjson_profile_now_ns() : 0;
    if (flat_json_binary_type(view, &type) != 0) return -1;
    if (profile) { profile->type_lookup_ns += bjson_profile_now_ns() - phase_start; profile->values++; }

    switch (type) {
    case FLAT_JSON_BINARY_NULL:
        return text_append(writer, "null", 4);
    case FLAT_JSON_BINARY_BOOL: {
        int value;
        if (flat_json_binary_bool(view, &value) != 0) return -1;
        return value ? text_append(writer, "true", 4)
                     : text_append(writer, "false", 5);
    }
    case FLAT_JSON_BINARY_NUMBER: {
        uint8_t number_class, number_storage;
        uint64_t payload_bits;
        FlatValue number;
        char tmp[128];
        int n;
        if (flat_json_binary_number_parts(view, &number_class,
                                          &number_storage, &payload_bits) != 0 ||
            number_class > FLAT_NUM_CLASS_WHOLE ||
            number_storage > FLAT_NUM_STOR_S64)
            return -1;
        memset(&number, 0, sizeof(number));
        number.tag = VAL_NUMBER;
        number.u.number.num_class = number_class;
        number.u.number.num_stor = number_storage;
        memcpy(&number.u.number.payload.u64, &payload_bits, sizeof(payload_bits));
        if (number_storage == FLAT_NUM_STOR_F32) {
            uint32_t f32_bits = (uint32_t)payload_bits;
            memcpy(&number.u.number.payload.f32, &f32_bits, sizeof(f32_bits));
        }
        phase_start = profile ? bjson_profile_now_ns() : 0;
        n = flat_snprintf(tmp, sizeof(tmp), "%.17g", flat_number_as_f64(&number));
        if (profile) { profile->number_format_ns += bjson_profile_now_ns() - phase_start; profile->numbers++; }
        if (n < 0 || (size_t)n >= sizeof(tmp)) return -1;
        return text_append(writer, tmp, (size_t)n);
    }
    case FLAT_JSON_BINARY_STRING: {
        const char *bytes;
        size_t length;
        if (flat_json_binary_string(view, &bytes, &length) != 0) return -1;
        phase_start = profile ? bjson_profile_now_ns() : 0;
        if (profile) { profile->strings++; profile->string_bytes += length; }
        { int rc = text_string(writer, bytes, length);
          if (profile) profile->string_escape_ns += bjson_profile_now_ns() - phase_start;
          return rc; }
    }
    case FLAT_JSON_BINARY_ARRAY: {
        FlatJsonBinaryArrayIter iter;
        FlatJsonBinaryValue child;
        int rc;
        int first = 1;
        if (profile) profile->arrays++;
        if (text_char(writer, '[') != 0 ||
            flat_json_binary_array_iter_init(view, &iter) != 0)
            return -1;
        for (;;) {
            phase_start = profile ? bjson_profile_now_ns() : 0;
            rc = flat_json_binary_array_iter_next(&iter, &child);
            if (profile) profile->array_iter_ns += bjson_profile_now_ns() - phase_start;
            if (rc <= 0) break;
            if (profile) profile->array_items++;
            if ((!first && text_char(writer, ',') != 0) ||
                bjson_text_value(&child, writer, depth + 1, profile) != 0)
                return -1;
            first = 0;
        }
        if (rc < 0) return -1;
        return text_char(writer, ']');
    }
    case FLAT_JSON_BINARY_OBJECT: {
        uint64_t count, i;
        uint16_t indices[FLAT_OBJ_MAX_KEYS];
        int already_sorted = 0;
        if (profile) profile->objects++;
        if (flat_json_binary_object_count(view, &count) != 0 || count > FLAT_OBJ_MAX_KEYS)
            return -1;
        phase_start = profile ? bjson_profile_now_ns() : 0;
        if (bjson_object_is_sorted(view, count, &already_sorted) != 0) return -1;
        if (already_sorted) {
            for (i = 0; i < count; ++i) indices[i] = (uint16_t)i;
        } else if (bjson_object_sort_indices(view, count, indices, profile) != 0) return -1;
        if (text_char(writer, '{') != 0) return -1;
        if (profile) { profile->object_sort_ns += bjson_profile_now_ns() - phase_start; profile->object_members += count; }
        for (i = 0; i < count; ++i) {
            const char *key;
            size_t key_length;
            FlatJsonBinaryValue child;
            phase_start = profile ? bjson_profile_now_ns() : 0;
            if (flat_json_binary_object_at(view, indices[i], &key,
                                           &key_length, &child) != 0)
                return -1;
            if (profile) profile->object_lookup_ns += bjson_profile_now_ns() - phase_start;
            if (i && text_char(writer, ',') != 0) return -1;
            phase_start = profile ? bjson_profile_now_ns() : 0;
            if (text_string(writer, key, key_length) != 0) return -1;
            if (profile) { profile->strings++; profile->string_bytes += key_length;
                           profile->string_escape_ns += bjson_profile_now_ns() - phase_start; }
            if (text_char(writer, ':') != 0 ||
                bjson_text_value(&child, writer, depth + 1, profile) != 0)
                return -1;
        }
        return text_char(writer, '}');
    }
    default:
        return -1;
    }
}

int flat_dblm_bjson_stringify_view_profiled(const FlatJsonBinaryValue *view,
                                           char *out, size_t out_capacity,
                                           size_t *out_length,
                                           FlatDblmBJsonProfile *profile) {
    BJsonTextWriter writer;
    if (out_length) *out_length = 0;
    if (profile) memset(profile, 0, sizeof(*profile));
    if (!view || !out || out_capacity == 0 || !out_length) return -1;
    writer.out = out;
    writer.capacity = out_capacity;
    writer.length = 0;
    out[0] = '\0';
    if (bjson_text_value(view, &writer, 0, profile) != 0 ||
        writer.length >= writer.capacity)
        return -1;
    out[writer.length] = '\0';
    *out_length = writer.length;
    return 0;
}

int flat_dblm_bjson_stringify_view(const FlatJsonBinaryValue *view,
                                  char *out, size_t out_capacity,
                                  size_t *out_length) {
    return flat_dblm_bjson_stringify_view_profiled(view, out, out_capacity,
                                                   out_length, NULL);
}
