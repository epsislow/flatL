#include "flat_dblm_binary_json.h"
#include "flat_value.h"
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

int main(void) {
    static const char *cases[]={
        "null","true","false","0","-9223372036854775807","18446744073709551615",
        "-0.0","1.25e+12","\"hello\\n\\u20ac\"","[]","{}",
        "[null,true,false,0,-1,1.5,\"x\",[],{}]",
        "{\"id\":12,\"address\":{\"city\":\"Bucharest\",\"geo\":{\"lat\":44.4}},\"orders\":[{\"items\":[{\"product\":\"A\",\"qty\":2},{\"product\":\"B\",\"qty\":1}]}]}",
        "{\"emptyObject\":{},\"emptyArray\":[],\"nested\":[{},[{}],{\"again\":{}}]}"
    };
    size_t i;for(i=0;i<sizeof(cases)/sizeof(cases[0]);i++)if(one(cases[i])){fprintf(stderr,"case %lu failed: %s\n",(unsigned long)i,cases[i]);return 1;}
    puts("dblm-binary-json-codec-ok");return 0;
}
