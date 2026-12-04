#include "flat_channel.h"
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include "flat_value.h"
#include "flat_number.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define WAIT_LIMIT 20000
#define WORKERS 4
static void pause_ms(void) { struct timespec ts = {0, 1000000L}; (void)nanosleep(&ts, NULL); }
static int number_var(FlatRuntime *rt, const char *name, double *out) {
    FlatCollectionPool *coll = flat_coll_create(); FlatStringPool *pool = flat_pool_create(); FlatValue value; int rc = -1;
    memset(&value, 0, sizeof value);
    if (coll && pool && flat_runtime_channel_var(rt, 1, 0, name, coll, pool, NULL, &value) == 0 && value.tag == VAL_NUMBER) { *out = flat_number_as_f64(&value); rc = 0; }
    if (coll && pool) flat_value_release(coll, pool, &value);
    flat_coll_destroy(coll);
    flat_pool_destroy(pool);
    return rc;
}
static int run(const FlatBytecode *bc, int workers) {
    FlatRuntime *rt = flat_runtime_create(NULL); FlatTaskId root = 0; uint64_t turns = 0; size_t i;
    int started = 0, joined = 0, rc = -1; double ab = -1, cd = -1, total = -1;
    if (!rt || flat_runtime_task_create(rt, bc, NULL, &root) != 0 || root != 1 || flat_runtime_task_start(rt, root) != 0) goto done;
    if (workers) {
        if (flat_runtime_workers_start(rt, WORKERS, 1) != 0) goto done;
        started = 1;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i) {
            FlatTaskState st = flat_runtime_task_state(rt, 1);
            if (st == FLAT_TASK_FAILED || st == FLAT_TASK_CANCELLED) { FlatVmResult v; memset(&v,0,sizeof v); (void)flat_runtime_task_result(rt,1,&v); fprintf(stderr,"barrier-rwlock-chain root failed: %s\n",v.diagnostic); goto done; }
            pause_ms();
        }
        if (flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED || flat_runtime_shutdown_request(rt, FLAT_RUNTIME_SHUTDOWN_DRAIN) != 0) goto done;
        for (i = 0; i < WAIT_LIMIT && flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE; ++i) pause_ms();
        if (flat_runtime_shutdown_status(rt) != FLAT_RUNTIME_SHUTDOWN_COMPLETE || flat_runtime_workers_join(rt) != 0) goto done;
        joined = 1;
    } else {
        for (i = 0; i < WAIT_LIMIT && flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED; ++i) {
            if (flat_runtime_schedule(rt, 1, 0, &turns) != 0) goto done;
            if (flat_runtime_task_state(rt, 1) == FLAT_TASK_FAILED) { FlatVmResult v; memset(&v,0,sizeof v); (void)flat_runtime_task_result(rt,1,&v); fprintf(stderr,"barrier-rwlock-chain cooperative root failed: %s\n",v.diagnostic); goto done; }
        }
        if (flat_runtime_task_state(rt, 1) != FLAT_TASK_COMPLETED) goto done;
    }
    for (i = 2; i <= 5; ++i) if (flat_runtime_task_state(rt, (FlatTaskId)i) != FLAT_TASK_COMPLETED) { fprintf(stderr,"barrier-rwlock-chain child %zu incomplete\n",i); goto done; }
    if (number_var(rt,"generation_ab",&ab) != 0 || number_var(rt,"generation_cd",&cd) != 0 || number_var(rt,"total",&total) != 0 || ab != 1 || cd != 1 || total != 4) {
        fprintf(stderr,"barrier-rwlock-chain mismatch workers=%d ab=%.0f cd=%.0f total=%.0f\n",workers,ab,cd,total); goto done;
    }
    rc = 0;
done:
    if (rt) {
        if (started && !joined) { (void)flat_runtime_shutdown_request(rt,FLAT_RUNTIME_SHUTDOWN_CANCEL); for(i=0;i<WAIT_LIMIT&&flat_runtime_shutdown_status(rt)!=FLAT_RUNTIME_SHUTDOWN_COMPLETE;++i)pause_ms(); if(flat_runtime_lifecycle(rt)==FLAT_RUNTIME_STOPPED)(void)flat_runtime_workers_join(rt); }
        for(i=1;i<=5;++i)(void)flat_runtime_task_destroy(rt,(FlatTaskId)i);
        (void)flat_runtime_channel_destroy(rt,1);
        if(flat_runtime_destroy(rt)!=0){fprintf(stderr,"barrier-rwlock-chain runtime cleanup failed\n");rc=-1;}
    }
    return rc;
}
int main(int argc,char **argv){FlatBytecode bc;unsigned round;int rc=0;memset(&bc,0,sizeof bc);if(argc!=2||flat_fb_load_file(argv[1],&bc)!=0)return 2;for(round=0;round<10;++round){if(run(&bc,0)!=0||run(&bc,1)!=0){rc=1;break;}}flat_fb_free(&bc);if(rc)return 1;puts("barrier-rwlock-wait-chain-ok total=4 generations=1+1 repetitions=10 cooperative=pass workers=pass");return 0;}
