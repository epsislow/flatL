#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_runtime_socket.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#define CLIENTS 3
typedef struct ConnectJob { FlatRuntime *runtime; char url[256]; atomic_int started; atomic_int done; int rc; uint64_t socket_id; char error[256]; } ConnectJob;
static void pause_ms(long ms) { struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&ts, NULL); }
static void *connect_main(void *p) { ConnectJob *j=(ConnectJob*)p; atomic_store_explicit(&j->started,1,memory_order_release); j->rc=flat_runtime_ws_connect(j->runtime,j->url,5000,4096,&j->socket_id,j->error,sizeof j->error); atomic_store_explicit(&j->done,1,memory_order_release); return NULL; }
int main(void) {
    FlatRuntime *runtime=NULL; ConnectJob jobs[CLIENTS]; pthread_t threads[CLIENTS]; int started=0,rc=1,i; const char *port=getenv("FLAT_TEST_WSS_PORT"),*marker=getenv("FLAT_TEST_WSS_MARKER"); long waited;
    memset(jobs,0,sizeof jobs); memset(threads,0,sizeof threads);
    if(!port||!*port||!marker||!*marker){fprintf(stderr,"port/marker required\n");return 2;}
    runtime=flat_runtime_create(NULL);if(!runtime)return 2;
    for(i=0;i<CLIENTS;i++){jobs[i].runtime=runtime;snprintf(jobs[i].url,sizeof jobs[i].url,"wss://localhost:%s/connect-cancel/%d",port,i+1);atomic_init(&jobs[i].started,0);atomic_init(&jobs[i].done,0);if(pthread_create(&threads[i],NULL,connect_main,&jobs[i])!=0)goto done;started++;}
    for(i=0;i<CLIENTS;i++)while(!atomic_load_explicit(&jobs[i].started,memory_order_acquire))pause_ms(1);
    for(waited=0;waited<5000&&access(marker,F_OK)!=0;waited++)pause_ms(1);
    if(access(marker,F_OK)!=0){fprintf(stderr,"server did not reach delayed Upgrade response for all clients\n");goto done;}
    for(i=0;i<CLIENTS;i++)if(atomic_load_explicit(&jobs[i].done,memory_order_acquire)){fprintf(stderr,"connect %d completed before CANCEL overlap\n",i+1);goto done;}
    pause_ms(50); /* Let the remaining callers queue behind the active connect. */
    if(flat_runtime_shutdown_request(runtime,FLAT_RUNTIME_SHUTDOWN_CANCEL)!=0){fprintf(stderr,"CANCEL failed\n");goto done;}
    for(i=0;i<started;i++) pthread_join(threads[i],NULL);
    started=0;
    if(flat_runtime_socket_count(runtime)!=0){fprintf(stderr,"socket registry leaked %zu entries\n",flat_runtime_socket_count(runtime));goto done;}
    if(flat_runtime_destroy(runtime)!=0){runtime=NULL;fprintf(stderr,"runtime destroy failed\n");goto done;}runtime=NULL;
    printf("WSS_CONNECT_CANCEL_OK clients=%d connect_failures=%d socket_count=0\n",CLIENTS,(jobs[0].rc!=0)+(jobs[1].rc!=0)+(jobs[2].rc!=0));rc=0;
done:
    for(i=0;i<started;i++)pthread_join(threads[i],NULL);
    if(runtime)(void)flat_runtime_destroy(runtime);
    return rc;
}
