/*
 * Stage991: test-only model of the proposed DBLM catalog-generation cache.
 * This deliberately does NOT include or modify DBLM runtime code. It uses
 * vendored LMDB snapshots and a small immutable, refcounted process-local
 * cache model to validate the proposed consistency contract.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "lmdb.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return -1; } } while (0)
#define META_EPOCH "catalog_epoch"
#define META_GEN "catalog_generation"

typedef struct CacheVersion {
    uint64_t epoch, generation;
    unsigned refs;
    int retired;
    size_t count;
    char **defs;
    struct CacheVersion *next;
} CacheVersion;
typedef struct Cache { pthread_mutex_t mu; CacheVersion *versions; } Cache;
typedef struct Db { MDB_env *env; MDB_dbi meta, defs; char path[256]; } Db;
typedef struct Tx { MDB_txn *txn; CacheVersion *version; uint64_t epoch, generation; } Tx;

static Cache g_cache;
static pthread_barrier_t *g_load_barrier;
static int cache_init(void) { memset(&g_cache,0,sizeof(g_cache)); return pthread_mutex_init(&g_cache.mu,NULL); }
static void version_free(CacheVersion *v) { size_t i; if(!v)return; for(i=0;i<v->count;i++)free(v->defs[i]); free(v->defs); free(v); }
static void cache_clear(void) { CacheVersion *v,*n; pthread_mutex_lock(&g_cache.mu); v=g_cache.versions; g_cache.versions=NULL; pthread_mutex_unlock(&g_cache.mu); while(v){n=v->next;version_free(v);v=n;} }
static int put_u64(MDB_txn*t,MDB_dbi d,const char*k,uint64_t n) { MDB_val a={strlen(k),(void*)k},b={sizeof(n),&n}; return mdb_put(t,d,&a,&b,0); }
static int get_u64(MDB_txn*t,MDB_dbi d,const char*k,uint64_t*out) { MDB_val a={strlen(k),(void*)k},b; int rc=mdb_get(t,d,&a,&b); if(rc==MDB_NOTFOUND){*out=0;return 0;} if(rc)return rc; if(b.mv_size!=sizeof(*out))return MDB_CORRUPTED; memcpy(out,b.mv_data,sizeof(*out)); return 0; }
static int db_open(Db*d,const char*path) { int rc; memset(d,0,sizeof(*d)); snprintf(d->path,sizeof(d->path),"%s",path); if((rc=mdb_env_create(&d->env)))return rc; if((rc=mdb_env_set_maxdbs(d->env,8)))return rc; if((rc=mdb_env_set_maxreaders(d->env,256)))return rc; if((rc=mdb_env_set_mapsize(d->env,16*1024*1024)))return rc; if((rc=mdb_env_open(d->env,path,MDB_NOTLS,0600)))return rc; MDB_txn*t=NULL; if((rc=mdb_txn_begin(d->env,NULL,0,&t)))return rc; if((rc=mdb_dbi_open(t,"meta",MDB_CREATE,&d->meta)))goto bad; if((rc=mdb_dbi_open(t,"definitions",MDB_CREATE,&d->defs)))goto bad; { uint64_t e=0,g=0; if((rc=get_u64(t,d->meta,META_EPOCH,&e))||(rc=get_u64(t,d->meta,META_GEN,&g)))goto bad; if(!e&&(rc=put_u64(t,d->meta,META_EPOCH,1)))goto bad; if(!g&&(rc=put_u64(t,d->meta,META_GEN,1)))goto bad; } return mdb_txn_commit(t); bad: mdb_txn_abort(t); return rc; }
static void db_close(Db*d) { if(d->env){mdb_dbi_close(d->env,d->meta);mdb_dbi_close(d->env,d->defs);mdb_env_close(d->env);} memset(d,0,sizeof(*d)); }
static int begin_tx(Db*d,Tx*t) { MDB_val a={strlen(META_EPOCH),(void*)META_EPOCH},b; int rc; memset(t,0,sizeof(*t)); if((rc=mdb_txn_begin(d->env,NULL,MDB_RDONLY,&t->txn)))return rc; if((rc=mdb_get(t->txn,d->meta,&a,&b)))return rc; if(b.mv_size!=8)return MDB_CORRUPTED; memcpy(&t->epoch,b.mv_data,8); if((rc=get_u64(t->txn,d->meta,META_GEN,&t->generation)))return rc; return 0; }
static int cache_acquire(Db*d,Tx*t) { CacheVersion*v,*fresh=NULL; MDB_cursor*c=NULL; MDB_val k,val; int rc; size_t n=0,cap=0; pthread_mutex_lock(&g_cache.mu); for(v=g_cache.versions;v;v=v->next)if(v->epoch==t->epoch&&v->generation==t->generation){v->refs++;t->version=v;pthread_mutex_unlock(&g_cache.mu);return 0;} pthread_mutex_unlock(&g_cache.mu);
    fresh=calloc(1,sizeof(*fresh)); if(!fresh)return ENOMEM; fresh->epoch=t->epoch;fresh->generation=t->generation;
    if((rc=mdb_cursor_open(t->txn,d->defs,&c))){version_free(fresh);return rc;} rc=mdb_cursor_get(c,&k,&val,MDB_FIRST); while(!rc){ if(k.mv_size>4&&!memcmp(k.mv_data,"idx:",4)){ char*s=malloc(k.mv_size-4+val.mv_size+2); if(!s){rc=ENOMEM;break;} memcpy(s,k.mv_data, k.mv_size); s[k.mv_size]= '='; memcpy(s+k.mv_size+1,val.mv_data,val.mv_size); s[k.mv_size+1+val.mv_size]=0; if(n==cap){size_t nc=cap?cap*2:4;char**p=realloc(fresh->defs,nc*sizeof(*p));if(!p){free(s);rc=ENOMEM;break;}fresh->defs=p;cap=nc;}fresh->defs[n++]=s; } rc=mdb_cursor_get(c,&k,&val,MDB_NEXT); }
    mdb_cursor_close(c); if(rc!=MDB_NOTFOUND){version_free(fresh);return rc;} fresh->count=n; if(g_load_barrier)pthread_barrier_wait(g_load_barrier);
    pthread_mutex_lock(&g_cache.mu); for(v=g_cache.versions;v;v=v->next)if(v->epoch==t->epoch&&v->generation==t->generation)break; if(v){v->refs++;t->version=v;pthread_mutex_unlock(&g_cache.mu);version_free(fresh);return 0;} { CacheVersion **q=&g_cache.versions,*dead=NULL; while(*q){CacheVersion *cur=*q; if(cur->epoch==t->epoch&&cur->generation!=t->generation){cur->retired=1;if(cur->refs==0){*q=cur->next;cur->next=dead;dead=cur;continue;}} q=&cur->next;} while(dead){CacheVersion *next=dead->next;version_free(dead);dead=next;} } fresh->refs=1;fresh->next=g_cache.versions;g_cache.versions=fresh;t->version=fresh;pthread_mutex_unlock(&g_cache.mu);return 0; }
static void cache_release(Tx*t) { CacheVersion*v=t->version,*p=NULL,**q; if(!v)return; pthread_mutex_lock(&g_cache.mu); if(v->refs)v->refs--; if(!v->refs&&v->retired){for(q=&g_cache.versions;*q&&*q!=v;q=&(*q)->next){} if(*q==v)*q=v->next;p=v;} pthread_mutex_unlock(&g_cache.mu); version_free(p);t->version=NULL; }
static int tx_end(Tx*t,int commit) { int rc=0; cache_release(t); if(t->txn){if(commit)rc=mdb_txn_commit(t->txn);else mdb_txn_abort(t->txn);} memset(t,0,sizeof(*t));return rc; }
static int schema_change(Db*d,const char*name,const char*value,int abort_it) { MDB_txn*t; MDB_val k,v;uint64_t g;int rc=mdb_txn_begin(d->env,NULL,0,&t);if(rc)return rc; if(name){k.mv_size=strlen(name)+4;k.mv_data=malloc(k.mv_size);memcpy(k.mv_data,"idx:",4);memcpy((char*)k.mv_data+4,name,strlen(name)); if(value){v.mv_size=strlen(value);v.mv_data=(void*)value;rc=mdb_put(t,d->defs,&k,&v,0);}else rc=mdb_del(t,d->defs,&k,NULL);free(k.mv_data);if(rc&&rc!=MDB_NOTFOUND){mdb_txn_abort(t);return rc;}} if((rc=get_u64(t,d->meta,META_GEN,&g))){mdb_txn_abort(t);return rc;} if((rc=put_u64(t,d->meta,META_GEN,g+1))){mdb_txn_abort(t);return rc;} if(abort_it){mdb_txn_abort(t);return 0;}return mdb_txn_commit(t); }
static int read_cache(Db*d,Tx*t,size_t*count) { int rc=begin_tx(d,t);if(rc)return rc;rc=cache_acquire(d,t);if(!rc)*count=t->version->count;return rc; }
static int tempdb(Db*d,char path[256]) { strcpy(path,"/tmp/flatl-catalog-cache-XXXXXX");if(!mkdtemp(path))return errno;return db_open(d,path); }
static void rmdb(Db*d,char*path) { db_close(d);char f[300];snprintf(f,sizeof(f),"%s/data.mdb",path);unlink(f);snprintf(f,sizeof(f),"%s/lock.mdb",path);unlink(f);rmdir(path);cache_clear(); }

static int c1(void){Db d;char p[256];Tx a,b;size_t n;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","email",0));CHECK(!read_cache(&d,&a,&n)&&n==1);CHECK(!schema_change(&d,"b","country",0));CHECK(!read_cache(&d,&b,&n)&&n==2);CHECK(a.generation+1==b.generation);CHECK(a.version!=b.version&&a.version->count==1&&b.version->count==2);tx_end(&a,0);tx_end(&b,0);rmdb(&d,p);return 0;}
static int c2(void){Db d;char p[256],ch;int ready[2],go[2];pid_t pid;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","email",0));CHECK(pipe(ready)==0&&pipe(go)==0);pid=fork();CHECK(pid>=0);if(!pid){Db x;Tx t;size_t n;close(ready[0]);close(go[1]);if(db_open(&x,p)||read_cache(&x,&t,&n)||n!=1)_exit(2);tx_end(&t,0);if(write(ready[1],"R",1)!=1||read(go[0],&ch,1)!=1||ch!='G')_exit(3);if(read_cache(&x,&t,&n)||n!=2)_exit(4);tx_end(&t,0);db_close(&x);_exit(0);}close(ready[1]);close(go[0]);CHECK(read(ready[0],&ch,1)==1&&ch=='R');CHECK(!schema_change(&d,"b","country",0));CHECK(write(go[1],"G",1)==1);int st;waitpid(pid,&st,0);CHECK(WIFEXITED(st)&&WEXITSTATUS(st)==0);close(ready[0]);close(go[1]);rmdb(&d,p);return 0;}
static int c3(void){Db d;char p[256];Tx old,newt;size_t n;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"same","old",0));CHECK(!read_cache(&d,&old,&n)&&n==1);CHECK(!schema_change(&d,"same",NULL,0));CHECK(!schema_change(&d,"same","new",0));CHECK(!read_cache(&d,&newt,&n)&&n==1);CHECK(old.version->generation+2==newt.version->generation);CHECK(old.version->defs[0]&&strstr(old.version->defs[0],"old"));CHECK(strstr(newt.version->defs[0],"new"));tx_end(&old,0);tx_end(&newt,0);rmdb(&d,p);return 0;}
static int c4(void){Db d;char p[256];Tx ts[128];size_t n;int i;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","v",0));for(i=0;i<128;i++){CHECK(!read_cache(&d,&ts[i],&n));CHECK(n==1);}CacheVersion*v=ts[0].version;CHECK(v->refs==128);CHECK(!schema_change(&d,"b","w",0));Tx newer;CHECK(!read_cache(&d,&newer,&n)&&n==2);CHECK(v->refs==128);uint64_t oldgen=v->generation;for(i=0;i<128;i++)tx_end(&ts[i],0);pthread_mutex_lock(&g_cache.mu);int old_present=0;for(CacheVersion*q=g_cache.versions;q;q=q->next)if(q->generation==oldgen)old_present=1;pthread_mutex_unlock(&g_cache.mu);CHECK(!old_present);tx_end(&newer,0);rmdb(&d,p);return 0;}
static int c5(void){Db d;char p[256];uint64_t g;const char*names[]={"define","build","drop","rebuild"};int i;CHECK(!tempdb(&d,p));for(i=0;i<4;i++){Tx t;CHECK(!begin_tx(&d,&t));g=t.generation;tx_end(&t,0);if(i==2)CHECK(!schema_change(&d,"idx",NULL,0));else CHECK(!schema_change(&d,"idx",names[i],0));CHECK(!begin_tx(&d,&t));CHECK(t.generation==g+1);tx_end(&t,0);}rmdb(&d,p);return 0;}
static int c6(void){Db d;char p[256];Tx before,after;size_t n;CHECK(!tempdb(&d,p));CHECK(!read_cache(&d,&before,&n));uint64_t g=before.generation;tx_end(&before,0);CHECK(!schema_change(&d,"aborted","x",1));CHECK(!read_cache(&d,&after,&n));CHECK(after.generation==g&&n==0);tx_end(&after,0);rmdb(&d,p);return 0;}
static int c7(void){Db d;char p[256];Tx old,now;size_t n;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","v",0));CHECK(!read_cache(&d,&old,&n));MDB_txn*t;uint64_t e;CHECK(!mdb_txn_begin(d.env,NULL,0,&t));CHECK(!get_u64(t,d.meta,META_EPOCH,&e));CHECK(!put_u64(t,d.meta,META_EPOCH,e+1));CHECK(!put_u64(t,d.meta,META_GEN,1));CHECK(!mdb_drop(t,d.defs,0));CHECK(!mdb_txn_commit(t));CHECK(!read_cache(&d,&now,&n));CHECK(old.epoch!=now.epoch&&now.generation==1&&old.version!=now.version&&n==0);tx_end(&old,0);tx_end(&now,0);rmdb(&d,p);return 0;}
typedef struct ThreadArg{Db*d;int rc;}ThreadArg;static void*thread_load(void*x){ThreadArg*a=x;Tx t;size_t n;a->rc=read_cache(a->d,&t,&n);if(!a->rc){if(n!=1)a->rc=1;tx_end(&t,0);}return NULL;}
static int c8(void){Db d;char p[256];pthread_t th[16];ThreadArg a[16];pthread_barrier_t barrier;int i;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","v",0));CHECK(!pthread_barrier_init(&barrier,NULL,16));g_load_barrier=&barrier;for(i=0;i<16;i++){a[i].d=&d;a[i].rc=0;CHECK(!pthread_create(&th[i],NULL,thread_load,&a[i]));}for(i=0;i<16;i++){pthread_join(th[i],NULL);CHECK(a[i].rc==0);}g_load_barrier=NULL;pthread_barrier_destroy(&barrier);pthread_mutex_lock(&g_cache.mu);CacheVersion*v=g_cache.versions;int ok=(v&&v->refs==0&&v->next==NULL);pthread_mutex_unlock(&g_cache.mu);CHECK(ok);rmdb(&d,p);return 0;}
static int c9(void){Db d;char p[256];Tx explicit_tx,auto_tx;size_t n;char**private_defs=NULL;CHECK(!tempdb(&d,p));CHECK(!schema_change(&d,"a","v1",0));CHECK(!read_cache(&d,&explicit_tx,&n)&&n==1);private_defs=calloc(n,sizeof(char*));CHECK(private_defs);private_defs[0]=strdup(explicit_tx.version->defs[0]);CHECK(private_defs[0]);CHECK(!schema_change(&d,"a","v2",0));CHECK(!read_cache(&d,&auto_tx,&n)&&n==1);CHECK(strstr(private_defs[0],"v1")&&strstr(auto_tx.version->defs[0],"v2"));tx_end(&explicit_tx,0);tx_end(&auto_tx,0);free(private_defs[0]);free(private_defs);rmdb(&d,p);return 0;}
int main(void){int(*tests[])(void)={c1,c2,c3,c4,c5,c6,c7,c8,c9};const char*names[]={"C1 same-process snapshots","C2 cross-process invalidation","C3 old snapshot across drop/recreate","C4 128 active transactions/refcounts","C5 catalog operation generations","C6 aborted catalog mutation","C7 reset epoch separation","C8 concurrent cache loads","C9 explicit/autocommit cache isolation"};int i,fail=0;if(cache_init()){perror("mutex");return 1;}for(i=0;i<9;i++){cache_clear();if(tests[i]()){fprintf(stderr,"%s: FAIL\n",names[i]);fail++;}else printf("PASS %s\n",names[i]);}cache_clear();pthread_mutex_destroy(&g_cache.mu);printf("Stage991 catalog cache model: %d/9 passed\n",9-fail);return fail?1:0;}
