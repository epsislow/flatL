#include "flat_dblm_binary_json.h"
#include "flat_value.h"
#include "flat_runtime_limits.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int one(const char *json) {
    FlatStringPool *sp=flat_pool_create(), *sp2=flat_pool_create();
    FlatCollectionPool *cp=flat_coll_create(), *cp2=flat_coll_create();
    FlatValue v, decoded; uint8_t *bytes=NULL; size_t len=0; char a[65536],b[65536];
    const char *stage="pool creation"; int rc=-1;
    if(!sp||!sp2||!cp||!cp2)goto done;
    stage="JSON parse";
    if(flat_json_parse(json,&v,sp,cp))goto done;
    stage="binary encode";
    if(flat_dblm_bjson_encode(&v,sp,cp,&bytes,&len))goto done;
    if(len<32||memcmp(bytes,"FLJ1",4)){stage="header validation";goto done;}
    stage="binary decode";
    if(flat_dblm_bjson_decode(bytes,len,sp2,cp2,&decoded))goto done;
    stage="source stringify";
    if(flat_json_stringify(&v,sp,cp,a,sizeof a))goto done;
    stage="decoded stringify";
    if(flat_json_stringify(&decoded,sp2,cp2,b,sizeof b))goto done;
    if(strcmp(a,b)) {
        fprintf(stderr,"roundtrip mismatch\n in: %s\n got: %s\n",a,b);
        stage="roundtrip comparison"; goto done;
    }
    /* Corruption must be rejected (bad magic and truncated record). */
    stage="bad-magic rejection";
    { uint8_t save=bytes[0];bytes[0]^=1;if(flat_dblm_bjson_decode(bytes,len,sp2,cp2,&decoded)==0)goto done;bytes[0]=save; }
    stage="truncation rejection";
    if(flat_dblm_bjson_decode(bytes,len-1,sp2,cp2,&decoded)==0)goto done;
    rc=0;
done:
    if(rc) fprintf(stderr,"codec diagnostic: stage=%s input=%s encoded_len=%lu\n",stage,json,(unsigned long)len);
    free(bytes);if(cp)flat_coll_destroy(cp);if(cp2)flat_coll_destroy(cp2);if(sp)flat_pool_destroy(sp);if(sp2)flat_pool_destroy(sp2);return rc;
}

static int many_object_fields(void) {
    enum { FIELD_COUNT = 129 };
    FlatStringPool *sp = flat_pool_create(), *sp2 = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create(), *cp2 = flat_coll_create();
    FlatRuntimeLimits limits;
    FlatValue value, decoded;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    uint8_t *bytes = NULL;
    size_t bytes_len = 0, used = 0, i;
    uint64_t count = 0;
    char *json = (char*)malloc(8192);
    char output[8192];
    int rc = -1;
    if (!sp || !sp2 || !cp || !cp2 || !json) goto done;
    flat_runtime_limits_clear(&limits);
    limits.obj_max_fields = FLAT_RUNTIME_LIMIT_UNLIMITED;
    flat_coll_apply_runtime_limits(cp, &limits, FLAT_RLIMIT_OBJ_MAX_FIELDS);
    flat_coll_apply_runtime_limits(cp2, &limits, FLAT_RLIMIT_OBJ_MAX_FIELDS);
    used += (size_t)snprintf(json + used, 8192 - used, "{");
    for (i = 0; i < FIELD_COUNT; ++i)
        used += (size_t)snprintf(json + used, 8192 - used,
            "%s\"k%03lu\":%lu", i ? "," : "", (unsigned long)i,
            (unsigned long)i);
    used += (size_t)snprintf(json + used, 8192 - used, "}");
    if (flat_json_parse(json, &value, sp, cp) != 0 ||
        flat_dblm_bjson_encode(&value, sp, cp, &bytes, &bytes_len) != 0 ||
        flat_dblm_bjson_decode(bytes, bytes_len, sp2, cp2, &decoded) != 0 ||
        flat_json_stringify(&decoded, sp2, cp2, output, sizeof(output)) != 0 ||
        strcmp(json, output) != 0)
        goto done;
    if (flat_json_binary_open(&doc, bytes, bytes_len) != 0 ||
        flat_json_binary_root(&doc, &root) != 0 ||
        flat_json_binary_object_count(&root, &count) != 0 || count != FIELD_COUNT)
        goto done;
    flat_json_binary_close(&doc);
    rc = 0;
done:
    if (rc) fprintf(stderr, "codec diagnostic: 129-field object roundtrip failed\n");
    free(json); free(bytes);
    if (cp) flat_coll_destroy(cp);
    if (cp2) flat_coll_destroy(cp2);
    if (sp) flat_pool_destroy(sp);
    if (sp2) flat_pool_destroy(sp2);
    return rc;
}

static int many_array_items(void) {
    enum { ITEM_COUNT = 1100 };
    FlatStringPool *sp = flat_pool_create(), *sp2 = flat_pool_create();
    FlatCollectionPool *cp = flat_coll_create(), *cp2 = flat_coll_create();
    FlatRuntimeLimits limits;
    FlatValue value, decoded;
    FlatJsonBinaryDoc doc;
    FlatJsonBinaryValue root;
    uint8_t *bytes = NULL;
    size_t bytes_len = 0, used = 0, i;
    uint64_t count = 0;
    size_t capacity = (size_t)ITEM_COUNT * 12u + 3u;
    char *json = (char*)malloc(capacity);
    char *output = (char*)malloc(capacity);
    int rc = -1;
    if (!sp || !sp2 || !cp || !cp2 || !json || !output) goto done;
    flat_runtime_limits_clear(&limits);
    limits.list_max_elements = FLAT_RUNTIME_LIMIT_UNLIMITED;
    flat_coll_apply_runtime_limits(cp, &limits, FLAT_RLIMIT_LIST_MAX_ELEMENTS);
    flat_coll_apply_runtime_limits(cp2, &limits, FLAT_RLIMIT_LIST_MAX_ELEMENTS);
    used += (size_t)snprintf(json + used, capacity - used, "[");
    for (i = 0; i < ITEM_COUNT; ++i)
        used += (size_t)snprintf(json + used, capacity - used,
            "%s%lu", i ? "," : "", (unsigned long)i);
    used += (size_t)snprintf(json + used, capacity - used, "]");
    if (flat_json_parse(json, &value, sp, cp) != 0 ||
        flat_dblm_bjson_encode(&value, sp, cp, &bytes, &bytes_len) != 0 ||
        flat_json_binary_open(&doc, bytes, bytes_len) != 0 ||
        flat_json_binary_root(&doc, &root) != 0 ||
        flat_json_binary_array_count(&root, &count) != 0 || count != ITEM_COUNT ||
        flat_dblm_bjson_decode(bytes, bytes_len, sp2, cp2, &decoded) != 0 ||
        flat_json_stringify(&decoded, sp2, cp2, output, capacity) != 0 ||
        strcmp(json, output) != 0)
        goto done;
    flat_json_binary_close(&doc);
    rc = 0;
done:
    if (rc) fprintf(stderr, "codec diagnostic: 1100-item array roundtrip failed\n");
    free(json); free(output); free(bytes);
    if (cp) flat_coll_destroy(cp);
    if (cp2) flat_coll_destroy(cp2);
    if (sp) flat_pool_destroy(sp);
    if (sp2) flat_pool_destroy(sp2);
    return rc;
}

int main(void) {
    static const char *cases[]={
        "null","true","false","0","-9223372036854775807","18446744073709551615",
        "-0.0","1.25e+12","\"hello\\n\\u20ac\"","[]","{}",
        "[null,true,false,0,-1,1.5,\"x\",[],{}]",
        "{\"id\":12,\"address\":{\"city\":\"Bucharest\",\"geo\":{\"lat\":44.4}},\"orders\":[{\"items\":[{\"product\":\"A\",\"qty\":2},{\"product\":\"B\",\"qty\":1}]}]}",
        "{\"emptyObject\":{},\"emptyArray\":[],\"nested\":[{},[{}],{\"again\":{}}]}"
    };
    size_t i;for(i=0;i<sizeof(cases)/sizeof(cases[0]);i++)if(one(cases[i])){fprintf(stderr,"case %lu failed: %s\n",(unsigned long)i,cases[i]);return 1;}
    if (many_object_fields()) return 1;
    if (many_array_items()) return 1;
    puts("dblm-binary-json-codec-ok");return 0;
}
