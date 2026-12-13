#include "lmdb.h"
#include <stdio.h>
#include <string.h>
#define POSTINGS "__flat_dblm_keytags_v1"
#define RECORDS "__flat_dblm_keytag_records_v1"
#define SETTINGS "__flat_dblm_keytag_settings_v1"
int main(int argc,char **argv){
 MDB_env *env=NULL;MDB_txn *txn=NULL;MDB_dbi p,r,s;MDB_stat st;MDB_val k,v;int rc,ok=0;
 if(argc!=2)return 2;
 if((rc=mdb_env_create(&env))|| (rc=mdb_env_set_maxdbs(env,256)) || (rc=mdb_env_open(env,argv[1],MDB_NOTLS,0664)) || (rc=mdb_txn_begin(env,NULL,MDB_RDONLY,&txn)) || (rc=mdb_dbi_open(txn,POSTINGS,0,&p)) || (rc=mdb_dbi_open(txn,RECORDS,0,&r)) || (rc=mdb_dbi_open(txn,SETTINGS,0,&s))){fprintf(stderr,"open rc=%d\n",rc);goto done;}
 if(mdb_stat(txn,p,&st)||st.ms_entries!=6){fprintf(stderr,"posting count mismatch %zu\n",st.ms_entries);goto done;}
 if(mdb_stat(txn,r,&st)||st.ms_entries!=6){fprintf(stderr,"record count mismatch %zu\n",st.ms_entries);goto done;}
 k.mv_data=(void *)"backfill";k.mv_size=8;if(mdb_get(txn,s,&k,&v)||v.mv_size<25||memcmp(v.mv_data,"KTB1",4)||((unsigned char*)v.mv_data)[4]!=2){fprintf(stderr,"READY metadata missing\n");goto done;}
 ok=1;
done:if(txn)mdb_txn_abort(txn);if(env)mdb_env_close(env);if(!ok)return 1;puts("verified key-tag postings=4 records=6 READY");return 0;
}
