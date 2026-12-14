#include "lmdb.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi numeric, settings;
    MDB_stat st; MDB_val key, value; int rc, ok = 0;
    if (argc != 2) return 2;
    if ((rc = mdb_env_create(&env)) != 0 || (rc = mdb_env_set_maxdbs(env, 256)) != 0 ||
        (rc = mdb_env_open(env, argv[1], MDB_NOTLS, 0664)) != 0 ||
        (rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)) != 0 ||
        (rc = mdb_dbi_open(txn, "__flat_dblm_numeric_keytags_v1", 0, &numeric)) != 0 ||
        (rc = mdb_dbi_open(txn, "__flat_dblm_keytag_settings_v1", 0, &settings)) != 0) {
        fprintf(stderr, "open failed: %d\n", rc); goto done;
    }
    if (mdb_stat(txn, numeric, &st) != 0 || st.ms_entries != 1) {
        fprintf(stderr, "numeric DBI not reset/rebuilt exactly once\n"); goto done;
    }
    key.mv_data = (void *)"numericIndexState"; key.mv_size = strlen("numericIndexState");
    if (mdb_get(txn, settings, &key, &value) != 0 || value.mv_size != 1 || *(unsigned char *)value.mv_data != 2) {
        fprintf(stderr, "numeric state is not READY\n"); goto done;
    }
    key.mv_data = (void *)"numericIndexBackfill"; key.mv_size = strlen("numericIndexBackfill");
    if (mdb_get(txn, settings, &key, &value) != 0 || value.mv_size < 25 ||
        memcmp(value.mv_data, "NIB1", 4) != 0 || ((unsigned char *)value.mv_data)[4] != 2) {
        fprintf(stderr, "backfill metadata is not READY\n"); goto done;
    }
    ok = 1; puts("dblm-numeric-index-clear-reset-verified");
done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return ok ? 0 : 1;
}
