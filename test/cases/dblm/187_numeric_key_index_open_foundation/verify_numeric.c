#include "lmdb.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi settings, numeric; MDB_val k, v; MDB_stat numeric_stat; unsigned flags = 0;
    unsigned char expected[8] = {'F','K','T','3',0,3,1,1};
    if (argc != 2 || mdb_env_create(&env) || mdb_env_set_maxdbs(env, 256) || mdb_env_open(env, argv[1], MDB_RDONLY, 0664) || mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)) return 1;
    if (mdb_dbi_open(txn, "__flat_dblm_keytag_settings_v1", 0, &settings)) return 2;
    k.mv_data = (void *)"config"; k.mv_size = 6;
    if (mdb_get(txn, settings, &k, &v) || v.mv_size != sizeof expected || memcmp(v.mv_data, expected, sizeof expected)) return 3;
    k.mv_data = (void *)"numericIndexState"; k.mv_size = strlen("numericIndexState");
    if (mdb_get(txn, settings, &k, &v) || v.mv_size != 1 || *(unsigned char *)v.mv_data != 1) return 4;
    int nr = mdb_dbi_open(txn, "__flat_dblm_numeric_keytags_v1", 0, &numeric); int fr = nr ? -999 : mdb_dbi_flags(txn, numeric, &flags); if (nr || fr || !(flags & MDB_DUPSORT)) { fprintf(stderr, "numeric dbi nr=%d fr=%d flags=%u\n", nr, fr, flags); return 5; }
    if (mdb_stat(txn, numeric, &numeric_stat) || numeric_stat.ms_entries != 0) return 6;
    mdb_txn_abort(txn); mdb_env_close(env); puts("numeric-index-settings-ok"); return 0;
}
