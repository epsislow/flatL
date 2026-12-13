#include "flat_dblm_key_match.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);return 1;}}while(0)
static int match(const char *key,const char *expr,int expected){FlatDblmKeySegments s;FlatDblmKeyQuery q;char err[160];int got=-1;if(flat_dblm_key_segments_parse(key,strlen(key),&s,err,sizeof(err))){fprintf(stderr,"key parse [%s]: %s\n",key,err);return 0;}if(flat_dblm_key_query_parse(expr,&q,err,sizeof(err))){fprintf(stderr,"query parse [%s]: %s\n",expr,err);flat_dblm_key_segments_destroy(&s);return 0;}if(flat_dblm_key_query_match(&q,&s,&got,err,sizeof(err))){fprintf(stderr,"eval [%s] against [%s]: %s\n",expr,key,err);flat_dblm_key_query_destroy(&q);flat_dblm_key_segments_destroy(&s);return 0;}flat_dblm_key_query_destroy(&q);flat_dblm_key_segments_destroy(&s);if(got!=expected){fprintf(stderr,"[%s] against [%s]: got %d expected %d\n",expr,key,got,expected);return 0;}return 1;}
int main(void){
 CHECK(match("stock/isOrder/location=23/platform:mobile","stock exists",1));
 CHECK(match("stock/isOrder/location=23/platform:mobile","stock = true",1));
 CHECK(match("stock/isOrder/location=23/platform:mobile","stock != false",1));
 CHECK(match("stock/isOrder/location=23/platform:mobile","stock != true",0));
 CHECK(match("location=23","stock = false",1));
 CHECK(match("stock/isOrder/location=23/platform:mobile","stock = false",0));
 CHECK(match("location=23","location >= 23",1));
 CHECK(match("location=22/location=23/location=24","location between 23 and 24",1));
 CHECK(match("location=22/location=23/location=24","location > 23",1));
 CHECK(match("location=22/location=23/location=24","location < 23",1));
 CHECK(match("location=22/location=23/location=24","location <= 22",1));
 CHECK(match("location=22/location=23/location=24","location = 24",1));
 CHECK(match("location=22/location=23/location=24","location != 23",0));
 CHECK(match("location=22/location=24","location != 23",1));
 CHECK(match("location:mobile/location:desktop","location = \"mobile\"",1));
 CHECK(match("location:mobile/location:desktop","location != \"mobile\"",0));
 CHECK(match("location:desktop","location != \"mobile\"",1));
 CHECK(match("location:mobile","location = 1",0));
 CHECK(match("location=1","location = \"1\"",0));
 CHECK(match("stock/location=23/platform:mobile","stock exists AND location >= 20 AND platform = \"mobile\"",1));
 CHECK(match("stock/location=23/platform:mobile","stock exists AND (location < 20 OR platform = \"mobile\")",1));
 CHECK(match("stock/location=23/platform:mobile","NOT (location < 20 OR platform = \"desktop\")",1));
 CHECK(match("stock/location=23/platform:mobile","NOT stock exists",0));
 CHECK(match("location=23","NOT (location < 20 OR location > 30)",1));
 CHECK(match("#ordinary/key","stock exists",0));
 CHECK(match("#ordinary/key","stock = false",1));
 CHECK(match("flag/flag/count=0007/count=7","flag exists AND count = 7",1));
 {
  FlatDblmKeyQuery q; FlatDblmKeySegments s; char err[160]; int got;
  CHECK(flat_dblm_key_query_parse("stock exists",&q,err,sizeof(err))==0);
  CHECK(flat_dblm_key_segments_parse("stock",5,&s,err,sizeof(err))==0);
  q.root=(int)q.count+2;
  CHECK(flat_dblm_key_query_match(&q,&s,&got,err,sizeof(err))==-1);
  CHECK(strstr(err,"invalid_node_index")!=NULL);
  q.root=0; q.nodes[q.root].kind=FLAT_DBLM_KQ_NOT; q.nodes[q.root].left=q.root;
  CHECK(flat_dblm_key_query_match(&q,&s,&got,err,sizeof(err))==-1);
  CHECK(strstr(err,"expression_too_deep")!=NULL);
  flat_dblm_key_query_destroy(&q); flat_dblm_key_segments_destroy(&s);
 }
 puts("dblm-key-matcher-ok");return 0;
}
