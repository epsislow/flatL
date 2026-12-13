#include "flat_dblm_key_segments.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);return 1;}}while(0)
static int bad(const char*s,const char*why){FlatDblmKeySegments x;char e[160];int rc=flat_dblm_key_segments_parse(s,strlen(s),&x,e,sizeof(e));if(rc==0){flat_dblm_key_segments_destroy(&x);fprintf(stderr,"unexpected success [%s]\n",s);return 0;}if(!strstr(e,why)){fprintf(stderr,"wrong error [%s]: %s\n",s,e);return 0;}return 1;}
int main(void){FlatDblmKeySegments x;char e[160];
 CHECK(flat_dblm_key_segments_parse("stock/isOrder/location=00101/platform:mobile",strlen("stock/isOrder/location=00101/platform:mobile"),&x,e,sizeof(e))==0);
 CHECK(x.count==4&&!x.opted_out);CHECK(x.tags[0].kind==FLAT_DBLM_TAG_BOOL&&!strcmp(x.tags[0].field,"stock"));CHECK(x.tags[2].integer_value==101);CHECK(x.tags[3].kind==FLAT_DBLM_TAG_STRING&&!strcmp(x.tags[3].string_value,"mobile"));flat_dblm_key_segments_destroy(&x);CHECK(flat_dblm_key_segments_parse("query:a=b",strlen("query:a=b"),&x,e,sizeof(e))==0);CHECK(!strcmp(x.tags[0].string_value,"a=b"));flat_dblm_key_segments_destroy(&x);
 CHECK(flat_dblm_key_segments_parse("flag/flag/count=0007/count=7/name:é",strlen("flag/flag/count=0007/count=7/name:é"),&x,e,sizeof(e))==0);CHECK(x.count==3);CHECK(x.tags[1].integer_value==7);flat_dblm_key_segments_destroy(&x);
 CHECK(flat_dblm_key_segments_parse("#anything/arbitrary/invalid==",strlen("#anything/arbitrary/invalid=="),&x,e,sizeof(e))==0);CHECK(x.opted_out&&x.count==0);flat_dblm_key_segments_destroy(&x);CHECK(bad("#legacy*key","wildcard_reserved"));
 CHECK(bad("","empty_key"));CHECK(bad("/stock","empty_segment"));CHECK(bad("stock/","empty_segment"));CHECK(bad("=1","invalid_field"));CHECK(bad("field:","empty_value"));CHECK(bad("field=","empty_value"));CHECK(bad("field=1.2","invalid_integer"));CHECK(bad("field=+1","invalid_integer"));CHECK(bad("field=9223372036854775808","invalid_integer"));CHECK(bad("field=-9223372036854775809","invalid_integer"));CHECK(flat_dblm_key_segments_parse("field=-9223372036854775808",strlen("field=-9223372036854775808"),&x,e,sizeof(e))==0);CHECK(x.tags[0].integer_value==INT64_MIN);flat_dblm_key_segments_destroy(&x);CHECK(bad("field:a:b","multiple_type_delimiters"));CHECK(bad("bad field","invalid_field"));CHECK(bad("field:value/éxtra","invalid_field"));CHECK(bad("field:value*","wildcard_reserved"));
 {const char invalid_utf8[]={'f','i','e','l','d',':',(char)0xC0,(char)0x80};CHECK(flat_dblm_key_segments_parse(invalid_utf8,sizeof(invalid_utf8),&x,e,sizeof(e))!=0);CHECK(strstr(e,"invalid_utf8"));}
 puts("dblm-key-segments-ok");return 0;}
