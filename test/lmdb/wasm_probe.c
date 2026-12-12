/*
 * Stage 868: repeat consecutive-transaction coverage with MDB_WRITEMAP.
 * This verifies write-mapped commits, reads, cursor traversal, sync, and
 * close/reopen persistence in the selected runtime.
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "lmdb.h"

#define PROBE_DIR "lmdb-stage868-writemap-probe"
#define RECORD_COUNT 5

static const char *keys[RECORD_COUNT] = {
    "stage868:key:0", "stage868:key:1", "stage868:key:2",
    "stage868:key:3", "stage868:key:4"
};

static const char *initial_values[RECORD_COUNT] = {
    "stage868:v1:value-0", "stage868:v1:value-1",
    "stage868:v1:value-2", "stage868:v1:value-3",
    "stage868:v2:value-4"
};

static const char *final_values[RECORD_COUNT] = {
    "stage868:v2:updated-0", "stage868:v1:value-1",
    "stage868:v2:updated-2", "stage868:v1:value-3",
    "stage868:v2:value-4"
};

static int fail_mdb(const char *operation, int rc) {
    fprintf(stderr, "FAIL: %s: %s (%d)\n", operation, mdb_strerror(rc), rc);
    return 1;
}

static int ensure_directory(void) {
    if (mkdir(PROBE_DIR, 0777) == 0 || errno == EEXIST) return 0;
    fprintf(stderr, "FAIL: mkdir(%s): errno=%d\n", PROBE_DIR, errno);
    return 1;
}

static int put_record(MDB_txn *txn, MDB_dbi dbi,
                      const char *key_text, const char *value_text) {
    MDB_val key, value;
    int rc;

    key.mv_data = (void *)key_text;
    key.mv_size = strlen(key_text);
    value.mv_data = (void *)value_text;
    value.mv_size = strlen(value_text);
    rc = mdb_put(txn, dbi, &key, &value, 0);
    return rc;
}

static int verify_records(MDB_txn *txn, MDB_dbi dbi,
                          const char *const expected[RECORD_COUNT],
                          const char *phase) {
    MDB_val key, value;
    MDB_cursor *cursor = NULL;
    MDB_stat stat;
    int rc;
    int i;
    int count = 0;

    rc = mdb_stat(txn, dbi, &stat);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_stat(verify)", rc);
    if (stat.ms_entries != RECORD_COUNT) {
        fprintf(stderr, "FAIL: %s: expected %d entries, got %zu\n",
                phase, RECORD_COUNT, stat.ms_entries);
        return 1;
    }

    for (i = 0; i < RECORD_COUNT; ++i) {
        key.mv_data = (void *)keys[i];
        key.mv_size = strlen(keys[i]);
        rc = mdb_get(txn, dbi, &key, &value);
        if (rc != MDB_SUCCESS) return fail_mdb("mdb_get(verify)", rc);
        if (value.mv_size != strlen(expected[i]) ||
            memcmp(value.mv_data, expected[i], value.mv_size) != 0) {
            fprintf(stderr, "FAIL: %s: unexpected value for %s\n",
                    phase, keys[i]);
            return 1;
        }
    }

    rc = mdb_cursor_open(txn, dbi, &cursor);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_cursor_open(verify)", rc);

    rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == MDB_SUCCESS) {
        ++count;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    mdb_cursor_close(cursor);

    if (rc != MDB_NOTFOUND) return fail_mdb("mdb_cursor_get(verify)", rc);
    if (count != RECORD_COUNT) {
        fprintf(stderr, "FAIL: %s: cursor expected %d records, got %d\n",
                phase, RECORD_COUNT, count);
        return 1;
    }

    printf("PROBE: %s verified %d records, cursor=%d\n",
           phase, RECORD_COUNT, count);
    return 0;
}

int main(void) {
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0;
    int rc;
    int result = 1;
    int i;

    if (ensure_directory() != 0) return 1;

    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_env_create", rc);
    rc = mdb_env_set_mapsize(env, 16u * 1024u * 1024u);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize", rc); goto done; }
    rc = mdb_env_open(env, PROBE_DIR, MDB_WRITEMAP, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open", rc); goto done; }

    /* Transaction 1: create four records in a single commit. */
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(write-1)", rc); goto done; }
    rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_dbi_open(write-1)", rc); goto done; }

    for (i = 0; i < 4; ++i) {
        rc = put_record(txn, dbi, keys[i], initial_values[i]);
        if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(write-1)", rc); goto done; }
    }

    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(write-1)", rc); goto done; }
    puts("PROBE: WRITEMAP transaction 1 committed (4 inserts)");

    /* Transaction 2: update two existing records and insert a fifth. */
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(write-2)", rc); goto done; }
    rc = put_record(txn, dbi, keys[0], final_values[0]);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(update-0)", rc); goto done; }
    rc = put_record(txn, dbi, keys[2], final_values[2]);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(update-2)", rc); goto done; }
    rc = put_record(txn, dbi, keys[4], final_values[4]);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(insert-4)", rc); goto done; }

    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(write-2)", rc); goto done; }
    puts("PROBE: WRITEMAP transaction 2 committed (2 updates, 1 insert)");

    /* Read immediately after the second commit. */
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(read)", rc); goto done; }
    result = verify_records(txn, dbi, final_values, "post-commit read");
    mdb_txn_abort(txn);
    txn = NULL;
    if (result) goto done;

    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_sync", rc); goto done; }

    mdb_env_close(env);
    env = NULL;

    /* Reopen and verify that the second committed state is durable. */
    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_create(reopen)", rc); goto done; }
    rc = mdb_env_set_mapsize(env, 16u * 1024u * 1024u);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize(reopen)", rc); goto done; }
    rc = mdb_env_open(env, PROBE_DIR, MDB_WRITEMAP, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open(reopen)", rc); goto done; }

    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(reopen)", rc); goto done; }
    rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_dbi_open(reopen)", rc); goto done; }

    result = verify_records(txn, dbi, final_values, "after close/reopen");
    if (result == 0)
        puts("PASS: LMDB WRITEMAP consecutive commits, updates, readback, cursor, sync, close/reopen");

done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return result;
}
