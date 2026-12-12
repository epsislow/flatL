/*
 * Stage 873: LMDB forced-process-termination recovery probe.
 *
 * The shell runner starts a child process that commits and syncs a baseline,
 * then leaves a second write transaction uncommitted. The runner forcibly
 * terminates that process. A fresh process reopens the same on-disk database,
 * verifies the committed baseline and absence of the uncommitted key, commits
 * another record, closes/reopens, and verifies the environment remains usable.
 *
 * This tests process termination, not power loss or storage-device failure.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "lmdb.h"

#define MAP_SIZE (8u * 1024u * 1024u)

static int fail_mdb(const char *op, int rc)
{
    fprintf(stderr, "FAIL: %s: %s (%d)\n", op, mdb_strerror(rc), rc);
    return 1;
}

static int put_text(MDB_txn *txn, MDB_dbi dbi, const char *key_text,
                    const char *value_text)
{
    MDB_val key, value;
    key.mv_data = (void *)key_text;
    key.mv_size = strlen(key_text);
    value.mv_data = (void *)value_text;
    value.mv_size = strlen(value_text);
    return mdb_put(txn, dbi, &key, &value, 0);
}

static int check_text(MDB_txn *txn, MDB_dbi dbi, const char *key_text,
                      const char *expected, int should_exist)
{
    MDB_val key, value;
    int rc;
    key.mv_data = (void *)key_text;
    key.mv_size = strlen(key_text);
    rc = mdb_get(txn, dbi, &key, &value);
    if (!should_exist) {
        if (rc != MDB_NOTFOUND) {
            fprintf(stderr, "FAIL: uncommitted key '%s' should be absent (rc=%d)\n",
                    key_text, rc);
            return 1;
        }
        return 0;
    }
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_get(verify)", rc);
    if (value.mv_size != strlen(expected) ||
        memcmp(value.mv_data, expected, value.mv_size) != 0) {
        fprintf(stderr, "FAIL: value mismatch for key '%s'\n", key_text);
        return 1;
    }
    return 0;
}

static int open_env(const char *path, unsigned flags, MDB_env **out)
{
    int rc = mdb_env_create(out);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_env_create", rc);
    rc = mdb_env_set_mapsize(*out, MAP_SIZE);
    if (rc != MDB_SUCCESS) {
        mdb_env_close(*out);
        *out = NULL;
        return fail_mdb("mdb_env_set_mapsize", rc);
    }
    rc = mdb_env_open(*out, path, flags, 0664);
    if (rc != MDB_SUCCESS) {
        mdb_env_close(*out);
        *out = NULL;
        return fail_mdb("mdb_env_open", rc);
    }
    return 0;
}

static int open_main_dbi(MDB_env *env, MDB_dbi *dbi)
{
    MDB_txn *txn = NULL;
    int rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_txn_begin(open-dbi)", rc);
    rc = mdb_dbi_open(txn, NULL, 0, dbi);
    if (rc != MDB_SUCCESS) {
        mdb_txn_abort(txn);
        return fail_mdb("mdb_dbi_open", rc);
    }
    rc = mdb_txn_commit(txn);
    return rc == MDB_SUCCESS ? 0 : fail_mdb("mdb_txn_commit(open-dbi)", rc);
}

static int child_mode(const char *path, const char *ready, unsigned flags)
{
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0;
    FILE *marker;
    int rc;

    if (open_env(path, flags, &env))
        return 1;
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_txn_begin(baseline)", rc);
    rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc != MDB_SUCCESS) { mdb_txn_abort(txn); return fail_mdb("mdb_dbi_open(baseline)", rc); }
    rc = put_text(txn, dbi, "stage873/committed-before-crash", "durable-baseline");
    if (rc != MDB_SUCCESS) { mdb_txn_abort(txn); return fail_mdb("mdb_put(baseline)", rc); }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_txn_commit(baseline)", rc);
    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_env_sync(baseline)", rc);

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_txn_begin(uncommitted)", rc);
    rc = put_text(txn, dbi, "stage873/uncommitted-at-crash", "must-not-survive");
    if (rc != MDB_SUCCESS) { mdb_txn_abort(txn); return fail_mdb("mdb_put(uncommitted)", rc); }

    marker = fopen(ready, "wb");
    if (!marker) {
        fprintf(stderr, "FAIL: cannot create ready marker %s: errno=%d\n", ready, errno);
        return 1;
    }
    fputs("ready\n", marker);
    fclose(marker);
    printf("PROBE: baseline committed and synced; uncommitted transaction active\n");
    fflush(stdout);

    /* The runner must kill this process. Do not abort or close the transaction. */
    for (;;) (void)sleep(1);
}

static int verify_mode(const char *path, unsigned flags)
{
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0;
    int rc;
    int result = 1;

    if (open_env(path, flags, &env))
        return 1;
    if (open_main_dbi(env, &dbi)) goto done;
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(post-crash-read)", rc); goto done; }
    if (check_text(txn, dbi, "stage873/committed-before-crash", "durable-baseline", 1) ||
        check_text(txn, dbi, "stage873/uncommitted-at-crash", NULL, 0)) {
        mdb_txn_abort(txn);
        txn = NULL;
        goto done;
    }
    mdb_txn_abort(txn);
    txn = NULL;
    printf("PROBE: committed baseline survived forced termination; uncommitted write absent\n");

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(post-crash-write)", rc); goto done; }
    rc = put_text(txn, dbi, "stage873/committed-after-recovery", "environment-reusable");
    if (rc != MDB_SUCCESS) { mdb_txn_abort(txn); txn = NULL; result = fail_mdb("mdb_put(post-crash)", rc); goto done; }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(post-crash)", rc); goto done; }
    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_sync(post-crash)", rc); goto done; }
    mdb_env_close(env);
    env = NULL;

    if (open_env(path, flags, &env)) goto done;
    if (open_main_dbi(env, &dbi)) goto done;
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(final-read)", rc); goto done; }
    if (check_text(txn, dbi, "stage873/committed-before-crash", "durable-baseline", 1) ||
        check_text(txn, dbi, "stage873/uncommitted-at-crash", NULL, 0) ||
        check_text(txn, dbi, "stage873/committed-after-recovery", "environment-reusable", 1)) {
        mdb_txn_abort(txn);
        txn = NULL;
        goto done;
    }
    mdb_txn_abort(txn);
    txn = NULL;
    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_sync(final)", rc); goto done; }
    printf("PROBE: post-recovery write survived a second reopen\n");
    result = 0;

done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return result;
}

int main(int argc, char **argv)
{
    unsigned flags;
    if (argc != 5) {
        fprintf(stderr, "Usage: %s child|verify standard|writemap DB_PATH READY_MARKER\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[2], "standard") == 0)
        flags = 0;
    else if (strcmp(argv[2], "writemap") == 0)
        flags = MDB_WRITEMAP;
    else {
        fprintf(stderr, "Unknown mode: %s\n", argv[2]);
        return 2;
    }
    if (strcmp(argv[1], "child") == 0)
        return child_mode(argv[3], argv[4], flags);
    if (strcmp(argv[1], "verify") == 0)
        return verify_mode(argv[3], flags);
    fprintf(stderr, "Unknown action: %s\n", argv[1]);
    return 2;
}
