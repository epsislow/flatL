#include "flat_dblm_runtime.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>

#define TASK_ID 210u
static int putb(int fd, char c) { ssize_t n; do { n=write(fd,&c,1); } while(n<0&&errno==EINTR); return n==1?0:-1; }
static int getb(int fd, char *c) { ssize_t n; do { n=read(fd,c,1); } while(n<0&&errno==EINTR); return n==1?0:-1; }
static int open_db(FlatDblmRuntime *rt,const char *path,uint32_t *id,char *err,size_t n,int *lmdb) {
 flat_dblm_runtime_init(rt); return flat_dblm_open_ex(rt,path,0,1000,1024*1024,0,0,1,0,id,err,n,lmdb);
}
static int child_b(const char *path,int ready,int release) {
 FlatDblmRuntime rt; uint32_t id=0,tx=0; char err[256]={0},c=0; int lmdb=0,rc=1;
 if(open_db(&rt,path,&id,err,sizeof(err),&lmdb)!=0) goto done;
 if(flat_dblm_begin(&rt,id,0,TASK_ID,&tx,err,sizeof(err),&lmdb)!=0) goto done;
 if(putb(ready,'W')!=0 || getb(release,&c)!=0 || c!='C') goto done;
 /* Commit releases LMDB's single-writer mutex so process A's reset can proceed. */
 if(flat_dblm_commit(&rt,tx,TASK_ID,err,sizeof(err),&lmdb)!=0) { tx=0; goto done; }
 tx=0; rc=0;
done:
 if(tx) (void)flat_dblm_abort(&rt,tx,TASK_ID,err,sizeof(err),&lmdb);
 if(id) (void)flat_dblm_close(&rt,id,err,sizeof(err),&lmdb);
 flat_dblm_runtime_destroy(&rt);
 if(rc) fprintf(stderr,"B failed: %s lmdb=%d\n",err,lmdb);
 return rc;
}
typedef struct ResetArgs { FlatDblmRuntime *rt; uint32_t id; char *err; size_t errsz; int *lmdb; int rc; int started_fd; } ResetArgs;
static void *reset_thread(void *opaque) {
 ResetArgs *a=(ResetArgs *)opaque;
 (void)putb(a->started_fd,'S');
 a->rc=flat_dblm_reset(a->rt,a->id,a->err,a->errsz,a->lmdb);
 return NULL;
}
int main(void) {
 char path[]="/tmp/flatl-dblm-reset-writer-XXXXXX",err[256]={0},c=0;
 int ready[2],release[2],started[2],lmdb=0,status=0,ws=0; pid_t pid; FlatDblmRuntime rt; uint32_t id=0; uint64_t count=0; pthread_t thread; ResetArgs args;
 if(!mkdtemp(path)) { perror("mkdtemp"); return 1; }
 if(pipe(ready)||pipe(release)||pipe(started)) { perror("pipe"); return 1; }
 /* Open A's environment before B starts its writer transaction. */
 if(open_db(&rt,path,&id,err,sizeof(err),&lmdb)!=0) { fprintf(stderr,"A initial open failed: %s\n",err); return 1; }
 pid=fork(); if(pid<0) { perror("fork"); return 1; }
 if(pid==0) { close(ready[0]); close(release[1]); close(started[0]); close(started[1]); _exit(child_b(path,ready[1],release[0])?1:0); }
 close(ready[1]); close(release[0]);
 if(getb(ready[0],&c)!=0||c!='W') { fprintf(stderr,"B did not acquire write transaction\n"); status=1; }
 if(!status) {
   /* Start A's reset while B still owns LMDB's writer lock. Release B only
      after the reset thread has entered the call. */
   memset(&args,0,sizeof(args)); args.rt=&rt; args.id=id; args.err=err;
   args.errsz=sizeof(err); args.lmdb=&lmdb; args.started_fd=started[1];
   if(pthread_create(&thread,NULL,reset_thread,&args)!=0) status=1;
   if(!status && (getb(started[0],&c)!=0 || c!='S')) status=1;
   { struct timespec delay={0,150*1000*1000}; nanosleep(&delay,NULL); }
   if(putb(release[1],'C')!=0) status=1;
   if(!status) pthread_join(thread,NULL);
   if(!status && args.rc!=0) { fprintf(stderr,"A reset failed: %s lmdb=%d\n",err,lmdb); status=1; }
   if(flat_dblm_count(&rt,id,TASK_ID,&count,err,sizeof(err),&lmdb)!=0 || count!=0) {
     fprintf(stderr,"post-reset count=%llu err=%s lmdb=%d\n",(unsigned long long)count,err,lmdb); status=1;
   }
   if(flat_dblm_close(&rt,id,err,sizeof(err),&lmdb)!=0) status=1;
   flat_dblm_runtime_destroy(&rt);
 }
 close(ready[0]); close(release[1]); close(started[0]); close(started[1]);
 if(waitpid(pid,&ws,0)<0||!WIFEXITED(ws)||WEXITSTATUS(ws)!=0) status=1;
 { char f[512]; snprintf(f,sizeof(f),"%s/data.mdb",path); unlink(f); snprintf(f,sizeof(f),"%s/lock.mdb",path); unlink(f); rmdir(path); }
 if(!status) puts("PASS: cross-process reset serializes behind active writer and leaves empty database");
 return status;
}
