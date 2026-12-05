#include "flat_mq.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x,n) do { if (!(x)) { fprintf(stderr,"mq dlq stats core failed at %d\n",(n)); rc=(n); goto done; } } while (0)
static int move_to_dlq(FlatMq *source, FlatMq *dlq, FlatCollectionPool *coll, FlatStringPool *pool, uint64_t value, uint64_t *out_id) {
    FlatValue payload, received; uint64_t id=0, got=0; int rc;
    memset(&payload,0,sizeof payload); memset(&received,0,sizeof received);
    if(flat_value_set_number(&payload,(double)value)!=0) return -1;
    rc=flat_mq_send(source,1,&payload,coll,pool,NULL,&id); if(rc!=0)return -1;
    rc=flat_mq_receive(source,7,coll,pool,NULL,&got,&received); flat_value_release(coll,pool,&received);
    if(rc!=0||got!=id)return -1;
    rc=flat_mq_no_reply_with_dlq(source,dlq,id,7,FLAT_MQ_NO_REPLY_FAIL);
    if(rc==0&&out_id)*out_id=id; return rc;
}
int main(void) {
    FlatMq *source=NULL,*dlq=NULL,*recovery=NULL; FlatCollectionPool *coll=NULL; FlatStringPool *pool=NULL;
    FlatMqDlqStats stats; uint64_t first=0,second=0; int rc=0;
    memset(&stats,0,sizeof stats); coll=flat_coll_create(); pool=flat_pool_create();
    CHECK(coll&&pool,1); source=flat_mq_create(2101,4); dlq=flat_mq_create(2102,4); recovery=flat_mq_create(2103,4);
    CHECK(source&&dlq&&recovery,2);
    CHECK(move_to_dlq(source,dlq,coll,pool,11,&first)==0,3);
    CHECK(move_to_dlq(source,dlq,coll,pool,22,&second)==0,4);
    CHECK(flat_mq_dlq_stats(dlq,&stats)==0&&stats.received==2&&stats.pending==2&&stats.requeued==0&&stats.discarded==0,5);
    CHECK(flat_mq_requeue_ready_to(dlq,recovery,first)==0,6);
    CHECK(flat_mq_dlq_stats(dlq,&stats)==0&&stats.received==2&&stats.pending==1&&stats.requeued==1&&stats.discarded==0,7);
    CHECK(flat_mq_discard_ready(dlq,second)==0,8);
    CHECK(flat_mq_dlq_stats(dlq,&stats)==0&&stats.received==2&&stats.pending==0&&stats.requeued==1&&stats.discarded==1,9);
    CHECK(flat_mq_dlq_stats(source,&stats)==0&&stats.received==0&&stats.pending==0&&stats.requeued==0&&stats.discarded==0,10);
    puts("mq-dlq-stats-core-ok");
done: if(source)flat_mq_destroy(source); if(dlq)flat_mq_destroy(dlq); if(recovery)flat_mq_destroy(recovery); if(pool)flat_pool_destroy(pool); if(coll)flat_coll_destroy(coll); return rc;
}
