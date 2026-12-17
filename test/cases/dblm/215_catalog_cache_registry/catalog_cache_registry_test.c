#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "flat_dblm_catalog_cache.h"
#include "lmdb.h"
#include <pthread.h>
#include <stdint.h>
#include <stdatomic.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x); return -1; } } while (0)
typedef struct Db { MDB_env *env; MDB_dbi meta, defs; char path[256]; } Db;
typedef struct LoadCtx { MDB_txn *txn; MDB_dbi dbi; pthread_barrier_t *barrier; int fail; } LoadCtx;
typedef struct ThreadArg { Db *db; MDB_txn *txn; pthread_barrier_t *barrier; FlatDblmCatalogCacheVersion *version; int rc; } ThreadArg;
static int put_def(MDB_txn*t,MDB_dbi dbi,const char*name,const char*path){MDB_val k={(size_t)strlen(name),(void*)name},v={(size_t)strlen(path),(void*)path};return mdb_put(t,dbi,&k,&v,0);}
static int load_defs(void*opaque,FlatDblmIndexDef**out,size_t*count){LoadCtx*c=opaque;MDB_cursor*cur=NULL;MDB_val k,v;FlatDblmIndexDef*a=NULL;size_t n=0,cap=0;int rc;if(c->fail)return 777;if((rc=mdb_cursor_open(c->txn,c->dbi,&cur)))return rc;rc=mdb_cursor_get(cur,&k,&v,MDB_FIRST);while(!rc){if(k.mv_size>FLAT_DBLM_INDEX_NAME_MAX||v.mv_size>FLAT_DBLM_INDEX_PATH_MAX){rc=MDB_BAD_VALSIZE;break;}if(n==cap){size_t nc=cap?cap*2:4;FlatDblmIndexDef*p=realloc(a,nc*sizeof(*p));if(!p){rc=ENOMEM;break;}a=p;cap=nc;}memset(&a[n],0,sizeof(a[n]));memcpy(a[n].name,k.mv_data,k.mv_size);memcpy(a[n].path,v.mv_data,v.mv_size);a[n].ready=1;n++;rc=mdb_cursor_get(cur,&k,&v,MDB_NEXT);}mdb_cursor_close(cur);if(rc!=MDB_NOTFOUND){free(a);return rc;}if(c->barrier)pthread_barrier_wait(c->barrier);*out=a;*count=n;return 0;}
static int db_open(Db*d){MDB_txn*t;int rc;strcpy(d->path,"/tmp/flatl-cache-registry-XXXXXX");if(!mkdtemp(d->path))return 1;if((rc=mdb_env_create(&d->env)))return rc;if((rc=mdb_env_set_maxdbs(d->env,8)))return rc;if((rc=mdb_env_set_maxreaders(d->env,128)))return rc;if((rc=mdb_env_open(d->env,d->path,MDB_NOTLS,0664)))return rc;if((rc=mdb_txn_begin(d->env,NULL,0,&t)))return rc;if((rc=mdb_dbi_open(t,"meta",MDB_CREATE,&d->meta))||(rc=mdb_dbi_open(t,"defs",MDB_CREATE,&d->defs))){mdb_txn_abort(t);return rc;}return mdb_txn_commit(t);}
static int schema(Db*d,const char*name,const char*path){MDB_txn*t;int rc=mdb_txn_begin(d->env,NULL,0,&t);if(rc)return rc;rc=path?put_def(t,d->defs,name,path):mdb_del(t,d->defs,&(MDB_val){strlen(name),(void*)name},NULL);if(rc&&rc!=MDB_NOTFOUND){mdb_txn_abort(t);return rc;}return mdb_txn_commit(t);}
static int begin(Db*d,MDB_txn**t){return mdb_txn_begin(d->env,NULL,MDB_RDONLY,t);}
static void db_close(Db*d){mdb_dbi_close(d->env,d->defs);mdb_dbi_close(d->env,d->meta);mdb_env_close(d->env);char f[300];snprintf(f,sizeof f,"%s/data.mdb",d->path);unlink(f);snprintf(f,sizeof f,"%s/lock.mdb",d->path);unlink(f);rmdir(d->path);}
static int acquire(Db*d,MDB_txn*t,uint64_t epoch,uint64_t gen,FlatDblmCatalogCacheVersion**v,pthread_barrier_t*b){LoadCtx c={t,d->defs,b,0};return flat_dblm_catalog_cache_acquire(d->path,epoch,gen,load_defs,&c,v);}
static int c1(void){Db d={0};MDB_txn*t;FlatDblmCatalogCacheVersion*a,*b;size_t n;CHECK(!db_open(&d));CHECK(!schema(&d,"email","email"));CHECK(!begin(&d,&t));CHECK(!acquire(&d,t,1,1,&a,NULL));CHECK(!acquire(&d,t,1,1,&b,NULL));CHECK(a==b);CHECK(flat_dblm_catalog_cache_defs(a,&n)&&n==1);flat_dblm_catalog_cache_release(a);flat_dblm_catalog_cache_release(b);mdb_txn_abort(t);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c2(void){Db a={0},b={0};MDB_txn*ta,*tb;FlatDblmCatalogCacheVersion*va,*vb;CHECK(!db_open(&a)&&!db_open(&b));CHECK(!schema(&a,"a","x")&&!schema(&b,"b","y"));CHECK(!begin(&a,&ta)&&!begin(&b,&tb));CHECK(!acquire(&a,ta,1,1,&va,NULL)&&!acquire(&b,tb,1,1,&vb,NULL));CHECK(va!=vb&&flat_dblm_catalog_cache_count(NULL)==2);flat_dblm_catalog_cache_release(va);flat_dblm_catalog_cache_release(vb);mdb_txn_abort(ta);mdb_txn_abort(tb);CHECK(!flat_dblm_catalog_cache_clear(a.path)&&!flat_dblm_catalog_cache_clear(b.path));db_close(&a);db_close(&b);return 0;}
static int c3(void){Db d={0};MDB_txn*old,*now;FlatDblmCatalogCacheVersion*vo,*vn;size_t n;CHECK(!db_open(&d)&&!schema(&d,"x","old"));CHECK(!begin(&d,&old)&&!acquire(&d,old,1,1,&vo,NULL));CHECK(!schema(&d,"x","new"));CHECK(!begin(&d,&now)&&!acquire(&d,now,1,2,&vn,NULL));CHECK(vo!=vn&&flat_dblm_catalog_cache_count(d.path)==2);CHECK(!strcmp(flat_dblm_catalog_cache_defs(vo,&n)[0].path,"old"));CHECK(!strcmp(flat_dblm_catalog_cache_defs(vn,&n)[0].path,"new"));flat_dblm_catalog_cache_release(vn);CHECK(flat_dblm_catalog_cache_count(d.path)==2);flat_dblm_catalog_cache_release(vo);CHECK(flat_dblm_catalog_cache_count(d.path)==1);mdb_txn_abort(old);mdb_txn_abort(now);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c4(void){Db d={0};MDB_txn*old,*now;FlatDblmCatalogCacheVersion*vo,*vn;CHECK(!db_open(&d)&&!schema(&d,"x","old"));CHECK(!begin(&d,&old)&&!begin(&d,&now));CHECK(!schema(&d,"x","new"));CHECK(!acquire(&d,now,1,2,&vn,NULL));CHECK(!acquire(&d,old,1,1,&vo,NULL));CHECK(flat_dblm_catalog_cache_count(d.path)==2);flat_dblm_catalog_cache_release(vo);CHECK(flat_dblm_catalog_cache_count(d.path)==1);flat_dblm_catalog_cache_release(vn);mdb_txn_abort(old);mdb_txn_abort(now);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c5(void){Db d={0};MDB_txn*t;FlatDblmCatalogCacheVersion*v;CHECK(!db_open(&d)&&!schema(&d,"x","v"));CHECK(!begin(&d,&t)&&!acquire(&d,t,1,1,&v,NULL));CHECK(flat_dblm_catalog_cache_clear(d.path)==EBUSY);flat_dblm_catalog_cache_release(v);mdb_txn_abort(t);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c6(void){Db d={0};MDB_txn*t;FlatDblmCatalogCacheVersion*v;LoadCtx c;CHECK(!db_open(&d)&&!begin(&d,&t));c.txn=t;c.dbi=d.defs;c.barrier=NULL;c.fail=1;CHECK(flat_dblm_catalog_cache_acquire(d.path,1,1,load_defs,&c,&v)==777);CHECK(v==NULL&&flat_dblm_catalog_cache_count(d.path)==0);mdb_txn_abort(t);db_close(&d);return 0;}
static void*thread_acquire(void*p){ThreadArg*a=p;LoadCtx c={a->txn,a->db->defs,a->barrier,0};a->rc=flat_dblm_catalog_cache_acquire(a->db->path,1,1,load_defs,&c,&a->version);if(!a->rc)flat_dblm_catalog_cache_release(a->version);return NULL;}
static int c7(void){Db d={0};pthread_t th[12];ThreadArg a[12];pthread_barrier_t barrier;int i;CHECK(!db_open(&d)&&!schema(&d,"x","v"));CHECK(!pthread_barrier_init(&barrier,NULL,12));for(i=0;i<12;i++){a[i].db=&d;a[i].barrier=&barrier;a[i].version=NULL;a[i].rc=0;CHECK(!begin(&d,&a[i].txn));CHECK(!pthread_create(&th[i],NULL,thread_acquire,&a[i]));}for(i=0;i<12;i++){pthread_join(th[i],NULL);CHECK(a[i].rc==0);mdb_txn_abort(a[i].txn);}pthread_barrier_destroy(&barrier);CHECK(flat_dblm_catalog_cache_count(d.path)==1);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c8(void){Db d={0};MDB_txn*t;FlatDblmCatalogCacheVersion*v;size_t n;CHECK(!db_open(&d)&&!schema(&d,"x","v"));CHECK(!begin(&d,&t)&&!acquire(&d,t,7,0,&v,NULL));CHECK(flat_dblm_catalog_cache_defs(v,&n)&&n==1);flat_dblm_catalog_cache_release(v);mdb_txn_abort(t);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}
static int c9(void){Db d={0};MDB_txn*old,*fresh;FlatDblmCatalogCacheVersion*vo,*vn;size_t n;CHECK(!db_open(&d)&&!schema(&d,"x","before-reset"));CHECK(!begin(&d,&old)&&!acquire(&d,old,4,9,&vo,NULL));CHECK(!mdb_txn_begin(d.env,NULL,0,&fresh));CHECK(!mdb_drop(fresh,d.defs,0));CHECK(!put_def(fresh,d.defs,"after","reset"));CHECK(!mdb_txn_commit(fresh));CHECK(!begin(&d,&fresh));CHECK(!acquire(&d,fresh,5,0,&vn,NULL));CHECK(vo!=vn&&flat_dblm_catalog_cache_defs(vo,&n)&&!strcmp(flat_dblm_catalog_cache_defs(vo,&n)[0].path,"before-reset"));CHECK(flat_dblm_catalog_cache_defs(vn,&n)&&n==1&&!strcmp(flat_dblm_catalog_cache_defs(vn,&n)[0].path,"reset"));flat_dblm_catalog_cache_release(vo);flat_dblm_catalog_cache_release(vn);mdb_txn_abort(old);mdb_txn_abort(fresh);CHECK(!flat_dblm_catalog_cache_clear(d.path));db_close(&d);return 0;}

typedef struct DiagArg {
    const char *path; int loops; int rc;
    pthread_barrier_t *barrier; atomic_int *done;
} DiagArg;
static void *thread_diag_hits(void *opaque) {
    DiagArg *arg=(DiagArg*)opaque; int i;
    pthread_barrier_wait(arg->barrier);
    for(i=0;i<arg->loops;i++) {
        FlatDblmCatalogCacheVersion *v=NULL;
        int rc=flat_dblm_catalog_cache_try_acquire(arg->path,9,9,&v);
        if(rc || !v) { arg->rc=rc?rc:EINVAL; break; }
        flat_dblm_catalog_cache_release(v);
    }
    atomic_fetch_add_explicit(arg->done,1,memory_order_release);
    return NULL;
}
static int c10(void) {
    enum { THREADS=16, LOOPS=20000 };
    Db d={0}; MDB_txn*t=NULL; FlatDblmCatalogCacheVersion*v=NULL;
    pthread_t th[THREADS]; DiagArg args[THREADS]; pthread_barrier_t barrier;
    atomic_int done; uint64_t hit_ns=0,miss_ns=0,hits=0,misses=0,total_hits=0,total_misses=0;
    uint64_t total_hit_ns=0,total_miss_ns=0; int i;
    CHECK(setenv("FLAT_DBLM_PERF_DIAG","1",1)==0);
    CHECK(!db_open(&d)&&!schema(&d,"x","v")&&!begin(&d,&t));
    CHECK(!acquire(&d,t,9,9,&v,NULL));
    flat_dblm_catalog_cache_release(v); v=NULL;
    flat_dblm_catalog_cache_diag_take(&hit_ns,&miss_ns,&hits,&misses);
    CHECK(!pthread_barrier_init(&barrier,NULL,THREADS+1));
    atomic_init(&done,0); memset(args,0,sizeof args);
    for(i=0;i<THREADS;i++) {
        args[i].path=d.path; args[i].loops=LOOPS;
        args[i].barrier=&barrier; args[i].done=&done;
        CHECK(!pthread_create(&th[i],NULL,thread_diag_hits,&args[i]));
    }
    pthread_barrier_wait(&barrier);
    do {
        flat_dblm_catalog_cache_diag_take(&hit_ns,&miss_ns,&hits,&misses);
        total_hits+=hits; total_misses+=misses;
        total_hit_ns+=hit_ns; total_miss_ns+=miss_ns;
    } while(atomic_load_explicit(&done,memory_order_acquire)<THREADS);
    for(i=0;i<THREADS;i++) { CHECK(!pthread_join(th[i],NULL)); CHECK(args[i].rc==0); }
    flat_dblm_catalog_cache_diag_take(&hit_ns,&miss_ns,&hits,&misses);
    total_hits+=hits; total_misses+=misses;
    total_hit_ns+=hit_ns; total_miss_ns+=miss_ns;
    pthread_barrier_destroy(&barrier);
    CHECK(total_hits==(uint64_t)THREADS*(uint64_t)LOOPS);
    CHECK(total_misses==0);
    (void)total_hit_ns; (void)total_miss_ns;
    mdb_txn_abort(t); CHECK(!flat_dblm_catalog_cache_clear(d.path)); db_close(&d);
    unsetenv("FLAT_DBLM_PERF_DIAG");
    return 0;
}

int main(void){int(*tests[])(void)={c1,c2,c3,c4,c5,c6,c7,c8,c9,c10};const char*names[]={"same-version hit and lease","database identity isolation","new generation retires old after final lease","late old snapshot preserves newer cache","clear refuses active leases","loader failure publishes nothing","concurrent duplicate loads publish one version","epoch/generation key accepts reset epoch","reset epoch preserves old pinned definitions","concurrent diagnostic counters are exact"};int i,fail=0;for(i=0;i<10;i++){if(tests[i]()){fprintf(stderr,"FAIL %s\n",names[i]);fail++;}else printf("PASS %s\n",names[i]);}printf("Stage1043 catalog cache registry: %d/10 passed\n",10-fail);return fail?1:0;}
