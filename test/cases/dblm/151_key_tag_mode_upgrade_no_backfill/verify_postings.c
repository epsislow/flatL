#include "lmdb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POSTINGS "__flat_dblm_keytags_v1"
#define HASH "__flat_dblm_keytag_hash_v1"
#define RECORDS "__flat_dblm_keytag_records_v1"
#define SETTINGS "__flat_dblm_keytag_settings_v1"

static int stat_count(MDB_txn *txn, MDB_dbi dbi, size_t expected, const char *name) {
    MDB_stat st;
    int rc = mdb_stat(txn, dbi, &st);
    if (rc != 0 || st.ms_entries != expected) {
        fprintf(stderr, "%s entries: got %zu expected %zu rc=%d\n", name,
                rc == 0 ? st.ms_entries : 0, expected, rc);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_cursor *cur = NULL;
    MDB_dbi postings, hash, records, settings, primary; unsigned flags = 0;
    MDB_val key, value, cfg_key, cfg_value; size_t rows = 0, hash_rows = 0;
    int rc, ok = 0; unsigned expected_mode;
    size_t expected_postings, expected_hash, expected_records;
    if (argc != 6) return 2;
    expected_postings = (size_t)strtoul(argv[2], NULL, 10);
    expected_hash = (size_t)strtoul(argv[3], NULL, 10);
    expected_records = (size_t)strtoul(argv[4], NULL, 10);
    expected_mode = (unsigned)strtoul(argv[5], NULL, 10);
    if ((rc = mdb_env_create(&env)) != 0 || (rc = mdb_env_set_maxdbs(env, 256)) != 0 ||
        (rc = mdb_env_open(env, argv[1], MDB_NOTLS, 0664)) != 0 ||
        (rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn)) != 0 ||
        (rc = mdb_dbi_open(txn, POSTINGS, 0, &postings)) != 0 ||
        (rc = mdb_dbi_open(txn, HASH, 0, &hash)) != 0 ||
        (rc = mdb_dbi_open(txn, RECORDS, 0, &records)) != 0 ||
        (rc = mdb_dbi_open(txn, SETTINGS, 0, &settings)) != 0 ||
        (rc = mdb_dbi_open(txn, NULL, 0, &primary)) != 0) {
        fprintf(stderr, "LMDB open failed: %d\n", rc); goto done;
    }
    if (mdb_dbi_flags(txn, postings, &flags) != 0 || !(flags & MDB_DUPSORT) ||
        mdb_dbi_flags(txn, hash, &flags) != 0 || !(flags & MDB_DUPSORT)) {
        fprintf(stderr, "Key Tags DBI flags are invalid\n"); goto done;
    }
    if (stat_count(txn, postings, expected_postings, "postings") != 0 ||
        stat_count(txn, hash, expected_hash, "hash") != 0 ||
        stat_count(txn, records, expected_records, "records") != 0) goto done;
    cfg_key.mv_data = (void *)"config"; cfg_key.mv_size = 6;
    rc = mdb_get(txn, settings, &cfg_key, &cfg_value);
    if (rc != 0 || cfg_value.mv_size != 8 || memcmp(cfg_value.mv_data, "FKT2", 4) != 0 ||
        ((const unsigned char *)cfg_value.mv_data)[5] != 2 ||
        ((const unsigned char *)cfg_value.mv_data)[6] != expected_mode) {
        fprintf(stderr, "keyTagMode settings mismatch rc=%d\n", rc); goto done;
    }
    cfg_key.mv_data = (void *)"nextTagId"; cfg_key.mv_size = 9;
    rc = mdb_get(txn, settings, &cfg_key, &cfg_value);
    if ((expected_records && (rc != 0 || cfg_value.mv_size != 8)) ||
        (!expected_records && rc != MDB_NOTFOUND)) {
        fprintf(stderr, "nextTagId persistence mismatch rc=%d\n", rc); goto done;
    }
    rc = mdb_cursor_open(txn, hash, &cur);
    if (rc != 0) goto done;
    rc = mdb_cursor_get(cur, &key, &value, MDB_FIRST);
    while (rc == 0) {
        MDB_val record_key, record_value;
        if (key.mv_size != 16 || value.mv_size != 8) {
            fprintf(stderr, "invalid hash dictionary row\n"); goto done;
        }
        record_key = value;
        if (mdb_get(txn, records, &record_key, &record_value) != 0 || !record_value.mv_size) {
            fprintf(stderr, "hash entry references missing tag record\n"); goto done;
        }
        hash_rows++;
        rc = mdb_cursor_get(cur, &key, &value, MDB_NEXT);
    }
    mdb_cursor_close(cur); cur = NULL;
    if (rc != MDB_NOTFOUND || hash_rows != expected_hash) {
        fprintf(stderr, "hash iteration mismatch rows=%zu rc=%d\n", hash_rows, rc); goto done;
    }
    rc = mdb_cursor_open(txn, postings, &cur);
    if (rc != 0) goto done;
    rc = mdb_cursor_get(cur, &key, &value, MDB_FIRST);
    while (rc == 0) {
        MDB_val record_value;
        MDB_val primary_value;
        if (key.mv_size != 8 || mdb_get(txn, records, &key, &record_value) != 0 ||
            !record_value.mv_size || mdb_get(txn, primary, &value, &primary_value) != 0) {
            fprintf(stderr, "posting references missing tag record or primary key\n"); goto done;
        }
        if (expected_postings &&
            (value.mv_size != strlen("product/id=101/platform:mobile/active/active") ||
             memcmp(value.mv_data, "product/id=101/platform:mobile/active/active", value.mv_size) != 0)) {
            fprintf(stderr, "unexpected posting primary key\n"); goto done;
        }
        rows++;
        rc = mdb_cursor_get(cur, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND || rows != expected_postings) {
        fprintf(stderr, "posting iteration mismatch rows=%zu rc=%d\n", rows, rc); goto done;
    }
    ok = 1;
    puts("dblm-key-tag-posting-verified");
done:
    if (cur) mdb_cursor_close(cur);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return ok ? 0 : 1;
}
