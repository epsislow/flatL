#define _POSIX_C_SOURCE 200809L
#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct { int listener; unsigned port; atomic_int accepted; atomic_int peer_closed; } SlowServer;
static void pause_ms(unsigned ms) { struct timespec ts = {(time_t)(ms/1000), (long)(ms%1000)*1000000L}; nanosleep(&ts, NULL); }
static void *server_main(void *opaque) {
    SlowServer *s = (SlowServer *)opaque;
    int fd = accept(s->listener, NULL, NULL);
    char buf[2048];
    if (fd < 0) return NULL;
    atomic_store(&s->accepted, 1);
    (void)recv(fd, buf, sizeof buf, 0);
    /* Hold the response open. The client must abort from its progress callback. */
    { struct pollfd p = {fd, POLLIN | POLLHUP, 0}; int rc = poll(&p, 1, 6000); if (rc > 0) { ssize_t n = recv(fd, buf, sizeof buf, 0); if (n == 0) atomic_store(&s->peer_closed, 1); } }
    close(fd);
    return NULL;
}
static int wait_shutdown(FlatRuntime *rt) {
    unsigned i;
    for (i=0;i<8000;i++) { if (flat_runtime_shutdown_status(rt)==FLAT_RUNTIME_SHUTDOWN_COMPLETE) return 0; pause_ms(1); }
    return -1;
}
int main(int argc, char **argv) {
    FlatBytecode bc; FlatRuntime *rt=NULL; FlatTaskId id=0; SlowServer server; pthread_t th; int thread_started=0, workers=0, rc=1; struct sockaddr_in addr; socklen_t alen=sizeof addr; int reuse=1; char url[128]; unsigned i;
    memset(&bc,0,sizeof bc); memset(&server,0,sizeof server); server.listener=-1;
    if(argc!=2 || flat_fb_load_file(argv[1],&bc)!=0) return 2;
    server.listener=socket(AF_INET,SOCK_STREAM,0); if(server.listener<0) goto done;
    setsockopt(server.listener,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof reuse); memset(&addr,0,sizeof addr); addr.sin_family=AF_INET; addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(bind(server.listener,(struct sockaddr*)&addr,sizeof addr)!=0 || listen(server.listener,1)!=0 || getsockname(server.listener,(struct sockaddr*)&addr,&alen)!=0) goto done;
    server.port=ntohs(addr.sin_port); atomic_init(&server.accepted,0); atomic_init(&server.peer_closed,0);
    snprintf(url,sizeof url,"http://127.0.0.1:%u/hold",server.port); setenv("FLAT_HTTP_TEST_URL",url,1); unsetenv("FLAT_HTTP_MOCK_FILE");
    if(pthread_create(&th,NULL,server_main,&server)!=0) goto done;
    thread_started=1;
    rt=flat_runtime_create(NULL); if(!rt || flat_runtime_task_create(rt,&bc,NULL,&id)!=0 || flat_runtime_task_start(rt,id)!=0 || flat_runtime_workers_start(rt,1,8)!=0) goto done; workers=1;
    for(i=0;i<3000 && !atomic_load(&server.accepted);i++) pause_ms(1);
    if(!atomic_load(&server.accepted)) goto done;
    if(flat_runtime_shutdown_request(rt,FLAT_RUNTIME_SHUTDOWN_CANCEL)!=0 || wait_shutdown(rt)!=0) { fprintf(stderr,"shutdown wait failed status=%d\n",flat_runtime_shutdown_status(rt)); goto done; }
    if(flat_runtime_task_state(rt,id)!=FLAT_TASK_CANCELLED) { fprintf(stderr,"task state=%d expected=%d\n",flat_runtime_task_state(rt,id),FLAT_TASK_CANCELLED); goto done; }
    if(flat_runtime_workers_join(rt)!=0) { fprintf(stderr,"worker join failed\n"); goto done; }
    workers=0;
    if(pthread_join(th,NULL)!=0) goto done;
    thread_started=0;
    if(!atomic_load(&server.peer_closed)) { fprintf(stderr,"peer did not close\n"); goto done; }
    if(flat_runtime_task_destroy(rt,id)!=0) goto done;
    id=0;
    if(flat_runtime_destroy(rt)!=0) goto done;
    rt=NULL; rc=0;
done:
    if(rt) { (void)flat_runtime_shutdown_request(rt,FLAT_RUNTIME_SHUTDOWN_CANCEL); if(workers) { (void)wait_shutdown(rt); (void)flat_runtime_workers_join(rt); } else for(i=0;i<8000 && flat_runtime_shutdown_status(rt)!=FLAT_RUNTIME_SHUTDOWN_COMPLETE;i++) (void)flat_runtime_schedule(rt,1,0,NULL); if(id) (void)flat_runtime_task_destroy(rt,id); (void)flat_runtime_destroy(rt); }
    if(thread_started) { shutdown(server.listener,SHUT_RDWR); pthread_join(th,NULL); }
    if(server.listener>=0) close(server.listener);
    flat_fb_free(&bc);
    if(rc==0) { puts("worker-http-cancel-ok"); return 0; }
    fprintf(stderr,"worker-http-cancel-failed accepted=%d peer_closed=%d\n",atomic_load(&server.accepted),atomic_load(&server.peer_closed)); return 1;
}
