#include "flat_mq.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"mq-consumer-stats-core-fail:%d\\n",(n)); rc=(n); goto done; } } while (0)
int main(void) {
    FlatMq *q = NULL; FlatCollectionPool *coll = NULL; FlatStringPool *pool = NULL;
    FlatValue payload, out; FlatMqConsumerStats st; uint64_t id = 0, got = 0; int rc = 0;
    memset(&payload,0,sizeof payload); memset(&out,0,sizeof out); memset(&st,0,sizeof st);
    coll=flat_coll_create(); pool=flat_pool_create(); CHECK(coll && pool,1);
    q=flat_mq_create(2061,8); CHECK(q,2);
    CHECK(flat_value_set_str_inline(&payload,"x",1)==0,3);
    CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,4);
    CHECK(flat_mq_receive(q,10,coll,pool,NULL,&got,&out)==0 && got==id,5);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_ack(q,id,10)==0,6);
    CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,7);
    CHECK(flat_mq_receive(q,10,coll,pool,NULL,&got,&out)==0,8);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_nack(q,id,10,1)==0,9);
    CHECK(flat_mq_receive(q,10,coll,pool,NULL,&got,&out)==0,10);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_nack(q,id,10,0)==0,11);
    CHECK(flat_mq_consumer_stats(q,10,&st)==0 && st.delivered==3 && st.acked==1 && st.nacked==2,12);
    CHECK(flat_mq_set_retry_policy(q,2)==0,13);
    CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,14);
    CHECK(flat_mq_receive(q,20,coll,pool,NULL,&got,&out)==0,15);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_no_reply(q,id,20,FLAT_MQ_NO_REPLY_FAIL)==0,16);
    CHECK(flat_mq_receive(q,20,coll,pool,NULL,&got,&out)==0,17);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_no_reply(q,id,20,FLAT_MQ_NO_REPLY_PANIC)==0,18);
    CHECK(flat_mq_consumer_stats(q,20,&st)==0 && st.delivered==2 && st.failed==1 &&
          st.panicked==1 && st.retried==1 && st.no_reply==1,19);
    CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,20);
    CHECK(flat_mq_receive(q,30,coll,pool,NULL,&got,&out)==0,21);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_no_reply(q,id,30,FLAT_MQ_NO_REPLY_CANCEL)==0,22);
    CHECK(flat_mq_consumer_stats(q,30,&st)==0 && st.delivered==1 && st.cancelled==1 && st.no_reply==1,23);
    CHECK(flat_mq_send(q,1,&payload,coll,pool,NULL,&id)==0,24);
    CHECK(flat_mq_receive(q,40,coll,pool,NULL,&got,&out)==0,25);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_transfer_consumer(q,id,40,41)==0,26);
    CHECK(flat_mq_ack(q,id,41)==0,27);
    CHECK(flat_mq_consumer_stats(q,40,&st)==0 && st.delivered==0 && st.acked==0,28);
    CHECK(flat_mq_consumer_stats(q,41,&st)==0 && st.delivered==1 && st.acked==1,29);
    CHECK(flat_mq_consumer_stats(q,999,&st)==0 && st.delivered==0 && st.acked==0,30);
    puts("mq-consumer-stats-core-ok");
done:
    if(out.tag!=VAL_EMPTY) flat_value_release(coll,pool,&out);
    if(q) flat_mq_destroy(q); if(pool) flat_pool_destroy(pool); if(coll) flat_coll_destroy(coll);
    return rc;
}
