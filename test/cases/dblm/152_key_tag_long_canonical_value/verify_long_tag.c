#include "lmdb.h"
#include <stdio.h>
#include <string.h>
#define POSTINGS "__flat_dblm_keytags_v1"
#define HASH "__flat_dblm_keytag_hash_v1"
#define RECORDS "__flat_dblm_keytag_records_v1"
int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi p, h, r;
    MDB_stat ps = {0}, hs = {0}, rs = {0}; MDB_cursor *cur = NULL; MDB_val k, v;
    int rc, ok = 0;
    if (argc != 2) return 2;
    if ((rc=mdb_env_create(&env)) || (rc=mdb_env_set_maxdbs(env,256)) ||
        (rc=mdb_env_open(env,argv[1],MDB_NOTLS,0664)) ||
        (rc=mdb_txn_begin(env,NULL,MDB_RDONLY,&txn)) ||
        (rc=mdb_dbi_open(txn,POSTINGS,0,&p)) ||
        (rc=mdb_dbi_open(txn,HASH,0,&h)) ||
        (rc=mdb_dbi_open(txn,RECORDS,0,&r))) {
        fprintf(stderr,"open rc=%d\n",rc); goto done;
    }
    if (mdb_stat(txn,p,&ps) || mdb_stat(txn,h,&hs) || mdb_stat(txn,r,&rs) ||
        ps.ms_entries != 1 || hs.ms_entries != 1 || rs.ms_entries != 1) {
        fprintf(stderr,"stats p=%zu h=%zu r=%zu\n",ps.ms_entries,hs.ms_entries,rs.ms_entries); goto done;
    }
    if (mdb_cursor_open(txn,r,&cur) || mdb_cursor_get(cur,&k,&v,MDB_FIRST) ||
        k.mv_size != 8 || v.mv_size != 512 || ((unsigned char*)v.mv_data)[0] != 2 ||
        ((unsigned char*)v.mv_data)[256] != 0 || ((unsigned char*)v.mv_data)[511] != 'b') {
        fprintf(stderr,"canonical record size/content invalid\n"); goto done;
    }
    ok=1; puts("dblm-key-tag-long-canonical-verified");
done:
    if (cur) mdb_cursor_close(cur);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return ok?0:1;
}
