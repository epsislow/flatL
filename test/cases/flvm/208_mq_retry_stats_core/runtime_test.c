#include "flat_mq.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"mq-retry-stats-core-fail:%d\n",(n)); rc=(n); goto done; } } while (0)
static int deliver(FlatMq *q, FlatCollectionPool *c, FlatStringPool *p, uint64_t id, uint64_t consumer) { FlatValue out; uint64_t got=0; int rc; memset(&out,0,sizeof out); rc=flat_mq_receive(q,consumer,c,p,NULL,&got,&out); if(out.tag!=VAL_EMPTY)flat_value_release(c,p,&out); return rc==0&&got==id?0:-1; }
int main(void) { FlatMq *q=NULL,*immediate=NULL,*disabled=NULL; FlatCollectionPool *coll=NULL; FlatStringPool *pool=NULL; FlatValue payload; FlatMqRetryStats st; uint64_t id=0; int rc=0; memset(&payload,0,sizeof payload); memset(&st,0,sizeof st); coll=flat_coll_create(); pool=flat_pool_create(); CHECK(coll&&pool,1); q=flat_mq_create(2081,4); CHECK(q,2); CHECK(flat_mq_set_retry_policy_ex(q,2,100,2,0)==0,3); CHECK(flat_value_set_number(&payload,7.0)==0,4); CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,5); CHECK(deliver(q,coll,pool,id,10)==0,6); CHECK(flat_mq_no_reply(q,id,10,FLAT_MQ_NO_REPLY_FAIL)==0,7); CHECK(flat_mq_retry_stats(q,&st)==0&&st.scheduled==1&&st.pending==1&&st.promoted==0&&st.exhausted==0&&st.failed==1&&st.panicked==0,8); CHECK(flat_mq_promote_due(q,UINT64_MAX)==1,9); CHECK(flat_mq_retry_stats(q,&st)==0&&st.pending==0&&st.promoted==1,10); CHECK(deliver(q,coll,pool,id,11)==0,11); CHECK(flat_mq_no_reply(q,id,11,FLAT_MQ_NO_REPLY_PANIC)==0,12); CHECK(flat_mq_retry_stats(q,&st)==0&&st.scheduled==1&&st.pending==0&&st.promoted==1&&st.exhausted==1&&st.failed==1&&st.panicked==1,13); immediate=flat_mq_create(2083,2); CHECK(immediate,14);
    CHECK(flat_mq_set_retry_policy(immediate,2)==0,15);
    CHECK(flat_mq_send(immediate,1,&payload,coll,pool,NULL,&id)==0,16);
    CHECK(deliver(immediate,coll,pool,id,15)==0,17);
    CHECK(flat_mq_no_reply(immediate,id,15,FLAT_MQ_NO_REPLY_FAIL)==0,18);
    CHECK(flat_mq_retry_stats(immediate,&st)==0&&st.scheduled==1&&st.pending==0&&st.promoted==0&&st.exhausted==0&&st.failed==1,19);
    CHECK(deliver(immediate,coll,pool,id,16)==0,20);
    CHECK(flat_mq_no_reply(immediate,id,16,FLAT_MQ_NO_REPLY_PANIC)==0,21);
    CHECK(flat_mq_retry_stats(immediate,&st)==0&&st.scheduled==1&&st.pending==0&&st.promoted==0&&st.exhausted==1&&st.failed==1&&st.panicked==1,22);
    disabled=flat_mq_create(2082,2); CHECK(disabled,23); CHECK(flat_mq_send(disabled,1,&payload,coll,pool,NULL,&id)==0,24); CHECK(deliver(disabled,coll,pool,id,20)==0,25); CHECK(flat_mq_no_reply(disabled,id,20,FLAT_MQ_NO_REPLY_FAIL)==0,26); CHECK(flat_mq_retry_stats(disabled,&st)==0&&st.scheduled==0&&st.pending==0&&st.promoted==0&&st.exhausted==0&&st.failed==1&&st.panicked==0,27); puts("mq-retry-stats-core-ok"); done: if(q)flat_mq_destroy(q); if(immediate)flat_mq_destroy(immediate); if(disabled)flat_mq_destroy(disabled); if(pool)flat_pool_destroy(pool); if(coll)flat_coll_destroy(coll); return rc; }
