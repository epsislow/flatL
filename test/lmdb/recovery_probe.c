/*
 * Stage 872: LMDB clean-close recovery and durability probe.
 * Runs repeated environment open/close cycles for standard and MDB_WRITEMAP
 * modes. It verifies committed data after reopen, aborted data remains absent,
 * and updates/deletes survive subsequent sync and reopen cycles.
 *
 * This is not a power-loss or forced-process-crash test.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lmdb.h"

#define MAP_SIZE (8u * 1024u * 1024u)
#define CYCLE1_RECORDS 12u
#define CYCLE2_RECORDS 9u

static const char *mode_name(unsigned flags)
{
    return (flags & MDB_WRITEMAP) ? "WRITEMAP" : "STANDARD";
}

static int fail_mdb(const char *operation, int rc)
{
    fprintf(stderr, "FAIL: %s: %s (%d)\n", operation, mdb_strerror(rc), rc);
    return 1;
}

static void make_key(unsigned cycle, unsigned index, char *out, size_t size)
{
    (void)snprintf(out, size, "stage872/%u/%u", cycle, index);
}

static void make_value(unsigned cycle, unsigned index, int revision,
                       char *out, size_t size)
{
    (void)snprintf(out, size, "durable-cycle=%u;record=%u;revision=%d",
                   cycle, index, revision);
}

static int put_record(MDB_txn *txn, MDB_dbi dbi, unsigned cycle,
                      unsigned index, int revision)
{
    char key_text[64], value_text[128];
    MDB_val key, value;
    make_key(cycle, index, key_text, sizeof(key_text));
    make_value(cycle, index, revision, value_text, sizeof(value_text));
    key.mv_data = key_text;
    key.mv_size = strlen(key_text);
    value.mv_data = value_text;
    value.mv_size = strlen(value_text);
    return mdb_put(txn, dbi, &key, &value, 0);
}

static int expect_record(MDB_txn *txn, MDB_dbi dbi, unsigned cycle,
                         unsigned index, int revision, int should_exist)
{
    char key_text[64], expected[128];
    MDB_val key, value;
    int rc;
    make_key(cycle, index, key_text, sizeof(key_text));
    key.mv_data = key_text;
    key.mv_size = strlen(key_text);
    rc = mdb_get(txn, dbi, &key, &value);
    if (!should_exist) {
        if (rc != MDB_NOTFOUND) {
            fprintf(stderr, "FAIL: expected stage872/%u/%u to be absent, rc=%d\n",
                    cycle, index, rc);
            return 1;
        }
        return 0;
    }
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_get(verify)", rc);
    make_value(cycle, index, revision, expected, sizeof(expected));
    if (value.mv_size != strlen(expected) ||
        memcmp(value.mv_data, expected, value.mv_size) != 0) {
        fprintf(stderr, "FAIL: value mismatch for stage872/%u/%u revision=%d\n",
                cycle, index, revision);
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

static int open_dbi(MDB_env *env, MDB_dbi *dbi)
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
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_txn_commit(open-dbi)", rc);
    return 0;
}

static int begin_read(MDB_env *env, MDB_txn **txn)
{
    int rc = mdb_txn_begin(env, NULL, MDB_RDONLY, txn);
    return rc == MDB_SUCCESS ? 0 : fail_mdb("mdb_txn_begin(read)", rc);
}

static int sync_and_close(MDB_env **env, const char *phase)
{
    int rc = mdb_env_sync(*env, 1);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_env_sync(force)", rc);
    mdb_env_close(*env);
    *env = NULL;
    printf("PROBE: %s synced and closed environment\n", phase);
    return 0;
}

static int remove_env_files(const char *path)
{
    char file[512];
    if (snprintf(file, sizeof(file), "%s/data.mdb", path) >= (int)sizeof(file))
        return 1;
    (void)unlink(file);
    if (snprintf(file, sizeof(file), "%s/lock.mdb", path) >= (int)sizeof(file))
        return 1;
    (void)unlink(file);
    (void)rmdir(path);
    return 0;
}

static int run_mode(unsigned flags)
{
    const char *mode = mode_name(flags);
    char path[128];
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0;
    unsigned i;
    int rc;
    int result = 1;

    (void)snprintf(path, sizeof(path), "/tmp/flatl-stage872-%s",
                   (flags & MDB_WRITEMAP) ? "writemap" : "standard");
    if (remove_env_files(path))
        return 1;
    if (mkdir(path, 0777) != 0 && errno != EEXIST) {
        fprintf(stderr, "FAIL: mkdir(%s): errno=%d\n", path, errno);
        return 1;
    }

    /* Cycle 1: create the DB and commit the first durable batch. */
    if (open_env(path, flags, &env) || open_dbi(env, &dbi))
        goto done;
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("txn_begin(cycle1)", rc); goto done; }
    for (i = 0; i < CYCLE1_RECORDS; ++i) {
        rc = put_record(txn, dbi, 1, i, 0);
        if (rc != MDB_SUCCESS) {
            mdb_txn_abort(txn); txn = NULL;
            result = fail_mdb("put(cycle1)", rc); goto done;
        }
    }
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("commit(cycle1)", rc); goto done; }
    if (sync_and_close(&env, "cycle 1")) goto done;

    /* Cycle 2: reopen and verify, then abort a write and commit another batch. */
    if (open_env(path, flags, &env) || open_dbi(env, &dbi)) goto done;
    if (begin_read(env, &txn)) goto done;
    for (i = 0; i < CYCLE1_RECORDS; ++i)
        if (expect_record(txn, dbi, 1, i, 0, 1)) goto done;
    mdb_txn_abort(txn); txn = NULL;
    printf("PROBE: %s cycle 1 data survived first reopen\n", mode);

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("txn_begin(abort)", rc); goto done; }
    rc = put_record(txn, dbi, 99, 0, 0);
    if (rc != MDB_SUCCESS) { result = fail_mdb("put(abort)", rc); goto done; }
    mdb_txn_abort(txn); txn = NULL;
    if (begin_read(env, &txn)) goto done;
    if (expect_record(txn, dbi, 99, 0, 0, 0)) goto done;
    mdb_txn_abort(txn); txn = NULL;

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("txn_begin(cycle2)", rc); goto done; }
    for (i = 0; i < CYCLE2_RECORDS; ++i) {
        rc = put_record(txn, dbi, 2, i, 0);
        if (rc != MDB_SUCCESS) {
            mdb_txn_abort(txn); txn = NULL;
            result = fail_mdb("put(cycle2)", rc); goto done;
        }
    }
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("commit(cycle2)", rc); goto done; }
    printf("PROBE: %s aborted transaction stayed invisible; committed %u records in cycle 2\n",
           mode, CYCLE2_RECORDS);
    if (sync_and_close(&env, "cycle 2")) goto done;

    /* Cycle 3: update one key, delete another, and force a further reopen. */
    if (open_env(path, flags, &env) || open_dbi(env, &dbi)) goto done;
    if (begin_read(env, &txn)) goto done;
    for (i = 0; i < CYCLE1_RECORDS; ++i)
        if (expect_record(txn, dbi, 1, i, 0, 1)) goto done;
    for (i = 0; i < CYCLE2_RECORDS; ++i)
        if (expect_record(txn, dbi, 2, i, 0, 1)) goto done;
    if (expect_record(txn, dbi, 99, 0, 0, 0)) goto done;
    mdb_txn_abort(txn); txn = NULL;

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("txn_begin(update-delete)", rc); goto done; }
    rc = put_record(txn, dbi, 1, 0, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("put(update)", rc); goto done; }
    {
        char key_text[64];
        MDB_val key;
        make_key(2, 0, key_text, sizeof(key_text));
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        rc = mdb_del(txn, dbi, &key, NULL);
        if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_del(cycle3)", rc); goto done; }
    }
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("commit(update-delete)", rc); goto done; }
    if (sync_and_close(&env, "cycle 3")) goto done;

    /* Cycle 4: final reopen validates committed, updated, deleted and aborted state. */
    if (open_env(path, flags, &env) || open_dbi(env, &dbi)) goto done;
    if (begin_read(env, &txn)) goto done;
    for (i = 0; i < CYCLE1_RECORDS; ++i)
        if (expect_record(txn, dbi, 1, i, i == 0 ? 1 : 0, 1)) goto done;
    for (i = 0; i < CYCLE2_RECORDS; ++i)
        if (expect_record(txn, dbi, 2, i, 0, i != 0)) goto done;
    if (expect_record(txn, dbi, 99, 0, 0, 0)) goto done;
    mdb_txn_abort(txn); txn = NULL;
    printf("PROBE: %s final reopen verified committed, updated, deleted and aborted state\n",
           mode);
    if (sync_and_close(&env, "final verification")) goto done;

    result = 0;

done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    (void)remove_env_files(path);
    if (!result)
        printf("PASS: LMDB %s clean-close recovery and durability across 4 open cycles\n", mode);
    return result;
}

int main(void)
{
    if (run_mode(0))
        return 1;
    if (run_mode(MDB_WRITEMAP))
        return 1;
    puts("PASS: Stage 872 LMDB recovery and durability probes");
    return 0;
}
