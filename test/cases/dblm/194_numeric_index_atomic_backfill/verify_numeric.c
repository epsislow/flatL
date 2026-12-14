#include "lmdb.h"
#include "flat_dblm_numeric_key.h"
#include <stdio.h>
#include <string.h>

#define NUMERIC "__flat_dblm_numeric_keytags_v1"
#define SETTINGS "__flat_dblm_keytag_settings_v1"
#define PRIMARY_COUNT 3u

int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_cursor *cur = NULL;
    MDB_dbi numeric, settings, primary; MDB_stat st; MDB_val key, value, sk, sv;
    static const char *const expected_keys[] = {"c/score=10", "d/score=20", "e/score=30"};
    static const int64_t expected_values[] = {10, 20, 30};
    size_t i = 0; int rc, ok = 0; unsigned flags = 0; unsigned char expected_key[14], encoded[8];
    if (argc != 2) return 2;
    if ((rc = mdb_env_create(&env)) != 0 || (rc = mdb_env_set_maxdbs(env, 256)) != 0 ||
        (rc = mdb_env_open(env, argv[1], MDB_NOTLS, 0664)) != 0 ||
        (rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)) != 0 ||
        (rc = mdb_dbi_open(txn, NUMERIC, 0, &numeric)) != 0 ||
        (rc = mdb_dbi_open(txn, SETTINGS, 0, &settings)) != 0 ||
        (rc = mdb_dbi_open(txn, NULL, 0, &primary)) != 0) {
        fprintf(stderr, "open failed: %d\n", rc); goto done;
    }
    if (mdb_dbi_flags(txn, numeric, &flags) != 0 || !(flags & MDB_DUPSORT) ||
        mdb_stat(txn, numeric, &st) != 0 || st.ms_entries != PRIMARY_COUNT) {
        fprintf(stderr, "numeric DBI flags/count mismatch\n"); goto done;
    }
    sk.mv_data = (void *)"numericIndexState"; sk.mv_size = strlen("numericIndexState");
    if (mdb_get(txn, settings, &sk, &sv) != 0 || sv.mv_size != 1 || *(unsigned char *)sv.mv_data != 2) {
        fprintf(stderr, "numeric READY state missing\n"); goto done;
    }
    sk.mv_data = (void *)"numericIndexBackfill"; sk.mv_size = strlen("numericIndexBackfill");
    if (mdb_get(txn, settings, &sk, &sv) != 0 || sv.mv_size < 25 ||
        memcmp(sv.mv_data, "NIB1", 4) != 0 || ((unsigned char *)sv.mv_data)[4] != 2) {
        fprintf(stderr, "numeric backfill metadata not READY\n"); goto done;
    }
    memcpy(expected_key, "score", 5); expected_key[5] = 0;
    if (mdb_cursor_open(txn, numeric, &cur) != 0) goto done;
    rc = mdb_cursor_get(cur, &key, &value, MDB_FIRST);
    while (rc == 0) {
        MDB_val primary_value;
        if (i >= PRIMARY_COUNT || key.mv_size != sizeof expected_key ||
            value.mv_size != strlen(expected_keys[i]) ||
            memcmp(value.mv_data, expected_keys[i], value.mv_size) != 0 ||
            mdb_get(txn, primary, &value, &primary_value) != 0) {
            fprintf(stderr, "unexpected numeric posting at %zu\n", i); goto done;
        }
        flat_dblm_numeric_key_encode(expected_values[i], encoded);
        memcpy(expected_key + 6, encoded, 8);
        if (memcmp(key.mv_data, expected_key, sizeof expected_key) != 0) {
            fprintf(stderr, "numeric ordering/key encoding mismatch at %zu\n", i); goto done;
        }
        i++;
        rc = mdb_cursor_get(cur, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND || i != PRIMARY_COUNT) {
        fprintf(stderr, "numeric posting iteration mismatch rc=%d count=%zu\n", rc, i); goto done;
    }
    ok = 1; puts("dblm-numeric-index-atomic-backfill-verified");
done:
    if (cur) mdb_cursor_close(cur);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return ok ? 0 : 1;
}
