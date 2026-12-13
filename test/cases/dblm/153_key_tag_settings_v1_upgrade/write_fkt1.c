#include "lmdb.h"
#include <stdio.h>
#include <string.h>
#define SETTINGS "__flat_dblm_keytag_settings_v1"
int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi dbi; MDB_val key, value;
    unsigned char config[8]; int rc, ok = 0;
    if (argc != 2) return 2;
    if ((rc=mdb_env_create(&env)) || (rc=mdb_env_set_maxdbs(env,256)) ||
        (rc=mdb_env_open(env,argv[1],MDB_NOTLS,0664)) ||
        (rc=mdb_txn_begin(env,NULL,0,&txn)) ||
        (rc=mdb_dbi_open(txn,SETTINGS,0,&dbi))) {
        fprintf(stderr,"open rc=%d\n",rc); goto done;
    }
    key.mv_data=(void *)"config"; key.mv_size=6;
    if ((rc=mdb_get(txn,dbi,&key,&value)) || value.mv_size != sizeof config ||
        memcmp(value.mv_data,"FKT2",4) != 0 || ((unsigned char*)value.mv_data)[6] != 1) {
        fprintf(stderr,"expected FKT2 mode1 record, rc=%d\n",rc); goto done;
    }
    memcpy(config,value.mv_data,sizeof config);
    memcpy(config,"FKT1",4); config[5]=1;
    value.mv_data=config; value.mv_size=sizeof config;
    if ((rc=mdb_put(txn,dbi,&key,&value,0)) || (rc=mdb_txn_commit(txn))) {
        txn=NULL; fprintf(stderr,"write FKT1 rc=%d\n",rc); goto done;
    }
    txn=NULL; ok=1;
done:
    if(txn) mdb_txn_abort(txn);
    if(env) mdb_env_close(env);
    return ok?0:1;
}
