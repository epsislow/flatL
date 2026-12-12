/*
 * Stage 874: forced-termination phase matrix for LMDB.
 * Child mode pauses at a requested transaction phase; the shell runner kills
 * it with SIGKILL. Verify mode checks which records survived and confirms the
 * environment remains writable. This is process-crash testing, not power-loss.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "lmdb.h"

#define MAP_SIZE (8u * 1024u * 1024u)

static int fail_mdb(const char *op, int rc) {
    fprintf(stderr, "FAIL: %s: %s (%d)\n", op, mdb_strerror(rc), rc);
    return 1;
}
static int putv(MDB_txn *t, MDB_dbi d, const char *k, const char *v) {
    MDB_val key, val;
    key.mv_data=(void *)k; key.mv_size=strlen(k);
    val.mv_data=(void *)v; val.mv_size=strlen(v);
    return mdb_put(t,d,&key,&val,0);
}
static int expectv(MDB_txn *t, MDB_dbi d, const char *k, const char *v, int exists) {
    MDB_val key,val; int rc;
    key.mv_data=(void *)k; key.mv_size=strlen(k);
    rc=mdb_get(t,d,&key,&val);
    if (!exists) {
        if (rc != MDB_NOTFOUND) { fprintf(stderr,"FAIL: key %s should be absent (rc=%d)\n",k,rc); return 1; }
        return 0;
    }
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_get",rc);
    if (val.mv_size != strlen(v) || memcmp(val.mv_data,v,val.mv_size)) {
        fprintf(stderr,"FAIL: key %s value mismatch\n",k); return 1;
    }
    return 0;
}
static int openenv(const char *path,unsigned flags,MDB_env **e) {
    int rc=mdb_env_create(e); if(rc) return fail_mdb("mdb_env_create",rc);
    rc=mdb_env_set_mapsize(*e,MAP_SIZE); if(rc){mdb_env_close(*e);*e=NULL;return fail_mdb("mdb_env_set_mapsize",rc);}
    rc=mdb_env_open(*e,path,flags,0664); if(rc){mdb_env_close(*e);*e=NULL;return fail_mdb("mdb_env_open",rc);}
    return 0;
}
static int pause_at(const char *marker,const char *phase) {
    FILE *f=fopen(marker,"wb");
    if(!f){fprintf(stderr,"FAIL: marker %s errno=%d\n",marker,errno);return 1;}
    fprintf(f,"%s\n",phase); fclose(f);
    printf("PROBE: child paused at %s\n",phase); fflush(stdout);
    for(;;) sleep(1);
}
static int child(const char *path,const char *marker,const char *phase,unsigned flags) {
    MDB_env *env=NULL; MDB_txn *t=NULL; MDB_dbi dbi=0; int rc;
    if(openenv(path,flags,&env)) return 1;
    rc=mdb_txn_begin(env,NULL,0,&t); if(rc) return fail_mdb("txn_begin(init)",rc);
    rc=mdb_dbi_open(t,NULL,0,&dbi); if(rc){mdb_txn_abort(t);return fail_mdb("dbi_open",rc);}
    rc=putv(t,dbi,"stage874/seed","seed-committed"); if(rc){mdb_txn_abort(t);return fail_mdb("put(seed)",rc);}
    rc=mdb_txn_commit(t); t=NULL; if(rc) return fail_mdb("commit(seed)",rc);
    rc=mdb_env_sync(env,1); if(rc) return fail_mdb("sync(seed)",rc);

    rc=mdb_txn_begin(env,NULL,0,&t); if(rc) return fail_mdb("txn_begin(target)",rc);
    if(!strcmp(phase,"before_first_write")) return pause_at(marker,phase);
    rc=putv(t,dbi,"stage874/target/1","value-1"); if(rc) return fail_mdb("put(target1)",rc);
    rc=putv(t,dbi,"stage874/target/2","value-2"); if(rc) return fail_mdb("put(target2)",rc);
    rc=putv(t,dbi,"stage874/target/3","value-3"); if(rc) return fail_mdb("put(target3)",rc);
    if(!strcmp(phase,"after_multiple_puts")) return pause_at(marker,phase);
    rc=mdb_txn_commit(t); t=NULL; if(rc) return fail_mdb("commit(target)",rc);
    if(!strcmp(phase,"immediately_after_commit")) return pause_at(marker,phase);
    if(!strcmp(phase,"after_commit_before_sync")) {
        /* Deliberately allow a short interval, but do not call env_sync. */
        sleep(1);
        return pause_at(marker,phase);
    }
    fprintf(stderr,"FAIL: unknown phase %s\n",phase); return 2;
}
static int verify(const char *path,const char *phase,unsigned flags) {
    MDB_env *env=NULL; MDB_txn *t=NULL; MDB_dbi dbi=0; int rc, want;
    if(openenv(path,flags,&env)) return 1;
    rc=mdb_txn_begin(env,NULL,0,&t); if(rc){mdb_env_close(env);return fail_mdb("txn_begin(open-dbi)",rc);}
    rc=mdb_dbi_open(t,NULL,0,&dbi); if(rc){mdb_txn_abort(t);mdb_env_close(env);return fail_mdb("dbi_open(verify)",rc);}
    rc=mdb_txn_commit(t); t=NULL; if(rc){mdb_env_close(env);return fail_mdb("txn_commit(open-dbi)",rc);}
    rc=mdb_txn_begin(env,NULL,MDB_RDONLY,&t); if(rc){mdb_env_close(env);return fail_mdb("txn_begin(verify)",rc);}
    want=(!strcmp(phase,"immediately_after_commit") || !strcmp(phase,"after_commit_before_sync"));
    if(expectv(t,dbi,"stage874/seed","seed-committed",1) ||
       expectv(t,dbi,"stage874/target/1","value-1",want) ||
       expectv(t,dbi,"stage874/target/2","value-2",want) ||
       expectv(t,dbi,"stage874/target/3","value-3",want)) {
        mdb_txn_abort(t); mdb_env_close(env); return 1;
    }
    mdb_txn_abort(t); t=NULL;
    printf("PROBE: %s recovered expected %s transaction state\n",phase,want?"committed":"uncommitted");
    rc=mdb_txn_begin(env,NULL,0,&t); if(rc){mdb_env_close(env);return fail_mdb("txn_begin(reuse)",rc);}
    rc=putv(t,dbi,"stage874/recovery-check","environment-reusable");
    if(rc){mdb_txn_abort(t);mdb_env_close(env);return fail_mdb("put(recovery-check)",rc);}
    rc=mdb_txn_commit(t); t=NULL; if(rc){mdb_env_close(env);return fail_mdb("commit(recovery-check)",rc);}
    mdb_env_close(env); env=NULL;
    if(openenv(path,flags,&env)) return 1;
    rc=mdb_txn_begin(env,NULL,0,&t); if(rc){mdb_env_close(env);return fail_mdb("txn_begin(final-dbi)",rc);}
    rc=mdb_dbi_open(t,NULL,0,&dbi); if(rc){mdb_txn_abort(t);mdb_env_close(env);return fail_mdb("dbi_open(final)",rc);}
    rc=mdb_txn_commit(t); t=NULL; if(rc){mdb_env_close(env);return fail_mdb("txn_commit(final-dbi)",rc);}
    rc=mdb_txn_begin(env,NULL,MDB_RDONLY,&t); if(rc){mdb_env_close(env);return fail_mdb("txn_begin(final)",rc);}
    if(expectv(t,dbi,"stage874/recovery-check","environment-reusable",1)) {mdb_txn_abort(t);mdb_env_close(env);return 1;}
    mdb_txn_abort(t); mdb_env_close(env);
    printf("PROBE: environment accepted a new commit and survived reopen\n");
    return 0;
}
int main(int argc,char **argv) {
    unsigned flags;
    if(argc!=6){fprintf(stderr,"Usage: %s child|verify standard|writemap DB MARKER PHASE\n",argv[0]);return 2;}
    if(!strcmp(argv[2],"standard")) flags=0;
    else if(!strcmp(argv[2],"writemap")) flags=MDB_WRITEMAP;
    else {fprintf(stderr,"Unknown mode %s\n",argv[2]);return 2;}
    if(!strcmp(argv[1],"child")) return child(argv[3],argv[4],argv[5],flags);
    if(!strcmp(argv[1],"verify")) return verify(argv[3],argv[5],flags);
    fprintf(stderr,"Unknown action %s\n",argv[1]);return 2;
}
