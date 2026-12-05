#include "flat_mq.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"mq-dlq-management-core-fail:%d\n",(n)); rc=(n); goto done; } } while (0)
int main(void) {
    FlatMq *source=NULL,*dlq=NULL,*destination=NULL,*full=NULL,*collision=NULL;
    FlatCollectionPool *coll=NULL; FlatStringPool *pool=NULL;
    FlatValue payload,out; FlatMqNoReplyInfo info; FlatMqState a,b;
    uint64_t id=0,got=0; int rc=0;
    memset(&payload,0,sizeof payload); memset(&out,0,sizeof out); memset(&info,0,sizeof info);
    coll=flat_coll_create(); pool=flat_pool_create(); CHECK(coll&&pool,1);
    source=flat_mq_create(2011,4); dlq=flat_mq_create(2012,4);
    destination=flat_mq_create(2013,4); full=flat_mq_create(2014,1); collision=flat_mq_create(2015,4);
    CHECK(source&&dlq&&destination&&full&&collision,2);
    CHECK(flat_value_set_str_inline(&payload,"recover-me",10)==0,3);
    CHECK(flat_mq_send(source,1,&payload,coll,pool,NULL,&id)==0,4);
    CHECK(flat_mq_receive(source,77,coll,pool,NULL,&got,&out)==0&&got==id,5);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_no_reply(source,id,77,FLAT_MQ_NO_REPLY_PANIC)==0,6);
    CHECK(flat_mq_dead_letter_no_reply(source,dlq,id)==0,7);
    CHECK(flat_mq_count(dlq)==1&&flat_mq_copy_ready_info_at(dlq,0,&info)==0,8);
    CHECK(info.message_id==id&&info.attempts==1&&info.consumer_task_id==77&&info.reason==FLAT_MQ_NO_REPLY_PANIC,9);
    CHECK(flat_mq_copy_by_id(dlq,id,coll,pool,NULL,&out)==0&&out.tag==VAL_STR_INLINE&&
          out.u.ins.len==10&&memcmp(out.u.ins.bytes,"recover-me",10)==0,10);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    /* A full destination is backpressure: the DLQ copy remains untouched. */
    CHECK(flat_mq_send(full,1,&payload,coll,pool,NULL,&got)==0,11);
    CHECK(flat_mq_requeue_ready_to(dlq,full,id)==1,12);
    CHECK(flat_mq_count(dlq)==1&&flat_mq_count(full)==1,13);
    /* Queue-local IDs can collide: reject rather than creating duplicate IDs. */
    CHECK(flat_mq_send(collision,1,&payload,coll,pool,NULL,&got)==0&&got==id,14);
    CHECK(flat_mq_requeue_ready_to(dlq,collision,id)!=0&&flat_mq_count(dlq)==1,15);
    CHECK(flat_mq_requeue_ready_to(dlq,destination,id)==0,16);
    CHECK(flat_mq_count(dlq)==0&&flat_mq_count(destination)==1,15);
    CHECK(flat_mq_copy_ready_info_at(destination,0,&info)==0&&info.message_id==id&&
          info.attempts==1&&info.consumer_task_id==77&&info.reason==FLAT_MQ_NO_REPLY_PANIC,16);
    CHECK(flat_mq_receive(destination,88,coll,pool,NULL,&got,&out)==0&&got==id,17);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_ack(destination,id,88)==0,18);
    /* DLQ discard is READY-only and releases exactly one capacity slot. */
    CHECK(flat_mq_send(source,1,&payload,coll,pool,NULL,&id)==0,19);
    CHECK(flat_mq_receive(source,99,coll,pool,NULL,&got,&out)==0&&got==id,20);
    flat_value_release(coll,pool,&out); out.tag=VAL_EMPTY;
    CHECK(flat_mq_no_reply(source,id,99,FLAT_MQ_NO_REPLY_FAIL)==0,21);
    CHECK(flat_mq_dead_letter_no_reply(source,dlq,id)==0,22);
    CHECK(flat_mq_discard_ready(dlq,id)==0&&flat_mq_count(dlq)==0,23);
    CHECK(flat_mq_discard_ready(dlq,id)!=0,24);
    CHECK(flat_mq_state(dlq,&a)==0&&a.total==0&&a.available==4,25);
    CHECK(flat_mq_state(source,&b)==0&&b.total==0,26);
    puts("mq-dlq-management-core-ok");
done:
    if(out.tag!=VAL_EMPTY) flat_value_release(coll,pool,&out);
    if(collision) flat_mq_destroy(collision); if(full) flat_mq_destroy(full); if(destination) flat_mq_destroy(destination);
    if(dlq) flat_mq_destroy(dlq); if(source) flat_mq_destroy(source);
    if(pool) flat_pool_destroy(pool); if(coll) flat_coll_destroy(coll);
    return rc;
}
