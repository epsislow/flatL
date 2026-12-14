#include "lmdb.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    MDB_env *env=NULL; MDB_txn *txn=NULL; MDB_dbi dbi; MDB_val key,value;
    if(argc!=2 || mdb_env_create(&env) || mdb_env_set_maxdbs(env,256) || mdb_env_open(env,argv[1],MDB_RDONLY,0664) || mdb_txn_begin(env,NULL,MDB_RDONLY,&txn)) return 1;
    if(mdb_dbi_open(txn,"__flat_dblm_keytag_settings_v1",0,&dbi)) return 2;
    key.mv_data=(void *)"config"; key.mv_size=6;
    if(mdb_get(txn,dbi,&key,&value) || value.mv_size!=8 || memcmp(value.mv_data,"FKT3",4) || ((unsigned char*)value.mv_data)[5]!=3 || ((unsigned char*)value.mv_data)[6]!=1 || ((unsigned char*)value.mv_data)[7]!=0) return 3;
    mdb_txn_abort(txn); mdb_env_close(env); puts("fkt2-upgraded-to-fkt3-ok"); return 0;
}
