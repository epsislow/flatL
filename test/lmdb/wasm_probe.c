/*
 * DBLM Stage855: minimal LMDB API probe.
 *
 * This deliberately exercises the real LMDB implementation. It is not a
 * mock and does not prove browser persistence; it verifies the filesystem
 * and mapping operations needed by an LMDB environment in the selected
 * runtime.
 */
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "lmdb.h"

#define PROBE_DIR "lmdb-stage855-probe"
#define PROBE_KEY "stage855:key"
#define PROBE_VALUE "lmdb-stage855-value"

static int fail_mdb(const char *operation, int rc) {
    fprintf(stderr, "FAIL: %s: %s (%d)\n", operation, mdb_strerror(rc), rc);
    return 1;
}

static int ensure_directory(void) {
    if (mkdir(PROBE_DIR, 0777) == 0 || errno == EEXIST) return 0;
    fprintf(stderr, "FAIL: mkdir(%s): errno=%d\n", PROBE_DIR, errno);
    return 1;
}

int main(void) {
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    int rc;
    int result = 1;

    if (ensure_directory() != 0) return 1;

    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_env_create", rc);

    rc = mdb_env_set_mapsize(env, 16u * 1024u * 1024u);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize", rc); goto done; }

    rc = mdb_env_open(env, PROBE_DIR, 0, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open", rc); goto done; }

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(write)", rc); goto done; }

    key.mv_data = (void *)PROBE_KEY;
    key.mv_size = sizeof(PROBE_KEY) - 1;
    value.mv_data = (void *)PROBE_VALUE;
    value.mv_size = sizeof(PROBE_VALUE) - 1;
    rc = mdb_put(txn, NULL, &key, &value, 0);
    if (rc != MDB_SUCCESS) {
        mdb_txn_abort(txn); txn = NULL;
        result = fail_mdb("mdb_put", rc); goto done;
    }

    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit", rc); goto done; }

    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(read)", rc); goto done; }

    key.mv_data = (void *)PROBE_KEY;
    key.mv_size = sizeof(PROBE_KEY) - 1;
    rc = mdb_get(txn, NULL, &key, &value);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_get", rc); goto done; }
    if (value.mv_size != sizeof(PROBE_VALUE) - 1 ||
        memcmp(value.mv_data, PROBE_VALUE, sizeof(PROBE_VALUE) - 1) != 0) {
        fprintf(stderr, "FAIL: mdb_get returned unexpected value\n");
        goto done;
    }

    rc = mdb_cursor_open(txn, NULL, &cursor);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_cursor_open", rc); goto done; }
    rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_cursor_get(MDB_FIRST)", rc); goto done; }
    if (key.mv_size != sizeof(PROBE_KEY) - 1 ||
        memcmp(key.mv_data, PROBE_KEY, sizeof(PROBE_KEY) - 1) != 0) {
        fprintf(stderr, "FAIL: cursor returned unexpected key\n");
        goto done;
    }

    mdb_cursor_close(cursor);
    cursor = NULL;
    mdb_txn_abort(txn);
    txn = NULL;

    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_sync", rc); goto done; }

    mdb_env_close(env);
    env = NULL;

    /* Reopen the same environment and verify the committed record survives. */
    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_create(reopen)", rc); goto done; }
    rc = mdb_env_set_mapsize(env, 16u * 1024u * 1024u);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize(reopen)", rc); goto done; }
    rc = mdb_env_open(env, PROBE_DIR, 0, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open(reopen)", rc); goto done; }
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(reopen)", rc); goto done; }
    key.mv_data = (void *)PROBE_KEY;
    key.mv_size = sizeof(PROBE_KEY) - 1;
    rc = mdb_get(txn, NULL, &key, &value);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_get(reopen)", rc); goto done; }
    if (value.mv_size != sizeof(PROBE_VALUE) - 1 ||
        memcmp(value.mv_data, PROBE_VALUE, sizeof(PROBE_VALUE) - 1) != 0) {
        fprintf(stderr, "FAIL: reopened environment returned unexpected value\n");
        goto done;
    }

    puts("PASS: LMDB environment, write/commit, read, cursor, sync, close/reopen");
    result = 0;

done:
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return result;
}
