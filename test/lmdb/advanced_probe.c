/*
 * Stage 871: extended LMDB runtime regression probe.
 * Exercises standard and MDB_WRITEMAP environments with transaction batches,
 * automatic map growth, abort/expected errors, reader snapshots, cursor scans,
 * updates/deletes, sync, and close/reopen persistence.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lmdb.h"

#define RECORDS 384
#define BATCH 24
#define VALUE_SIZE 1024
#define INITIAL_MAPSIZE (256u * 1024u)
#define MAX_MAPSIZE (32u * 1024u * 1024u)

static const char *mode_name(unsigned flags)
{
    return (flags & MDB_WRITEMAP) ? "WRITEMAP" : "STANDARD";
}

static int fail_mdb(const char *operation, int rc)
{
    fprintf(stderr, "FAIL: %s: %s (%d)\n", operation, mdb_strerror(rc), rc);
    return 1;
}

static void make_key(unsigned index, char key[24])
{
    (void)snprintf(key, 24, "stage871:%04u", index);
}

static void make_value(unsigned index, int updated, char value[VALUE_SIZE])
{
    unsigned i;
    int n = snprintf(value, VALUE_SIZE, "stage871:%s:%04u:",
                     updated ? "updated" : "original", index);
    for (i = (unsigned)n; i < VALUE_SIZE - 1; ++i)
        value[i] = (char)('a' + ((index + i) % 26));
    value[VALUE_SIZE - 1] = '\0';
}

static int put_index(MDB_txn *txn, MDB_dbi dbi, unsigned index, int updated)
{
    char key_text[24];
    char value_text[VALUE_SIZE];
    MDB_val key, value;
    make_key(index, key_text);
    make_value(index, updated, value_text);
    key.mv_data = key_text;
    key.mv_size = strlen(key_text);
    value.mv_data = value_text;
    value.mv_size = strlen(value_text);
    return mdb_put(txn, dbi, &key, &value, 0);
}

static int grow_map(MDB_env *env, mdb_size_t *map_size, const char *mode)
{
    mdb_size_t next = *map_size * 2;
    int rc;
    if (next > MAX_MAPSIZE) {
        fprintf(stderr, "FAIL: %s map growth exceeded %u bytes\n", mode,
                (unsigned)MAX_MAPSIZE);
        return 1;
    }
    rc = mdb_env_set_mapsize(env, next);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_env_set_mapsize(grow)", rc);
    *map_size = next;
    printf("PROBE: %s map grew to %u bytes\n", mode, (unsigned)next);
    return 0;
}

static int write_batch(MDB_env *env, MDB_dbi dbi, unsigned first,
                       unsigned count, mdb_size_t *map_size,
                       unsigned *growths, const char *mode)
{
    unsigned attempt;
    for (attempt = 0; attempt < 12; ++attempt) {
        MDB_txn *txn = NULL;
        unsigned i;
        int rc = mdb_txn_begin(env, NULL, 0, &txn);
        if (rc != MDB_SUCCESS)
            return fail_mdb("mdb_txn_begin(batch)", rc);
        for (i = first; i < first + count; ++i) {
            rc = put_index(txn, dbi, i, 0);
            if (rc != MDB_SUCCESS)
                break;
        }
        if (rc == MDB_MAP_FULL) {
            mdb_txn_abort(txn);
            if (grow_map(env, map_size, mode))
                return 1;
            ++*growths;
            continue;
        }
        if (rc != MDB_SUCCESS) {
            mdb_txn_abort(txn);
            return fail_mdb("mdb_put(batch)", rc);
        }
        rc = mdb_txn_commit(txn);
        txn = NULL;
        if (rc == MDB_MAP_FULL) {
            if (grow_map(env, map_size, mode))
                return 1;
            ++*growths;
            continue;
        }
        if (rc != MDB_SUCCESS)
            return fail_mdb("mdb_txn_commit(batch)", rc);
        return 0;
    }
    fprintf(stderr, "FAIL: %s batch retry limit exceeded\n", mode);
    return 1;
}

static int verify_all(MDB_txn *txn, MDB_dbi dbi, const char *phase,
                      unsigned expected_count)
{
    MDB_stat stat;
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    unsigned cursor_count = 0;
    unsigned i;
    int rc;

    rc = mdb_stat(txn, dbi, &stat);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_stat", rc);
    if (stat.ms_entries != expected_count) {
        fprintf(stderr, "FAIL: %s expected %u entries, got %zu\n",
                phase, expected_count, stat.ms_entries);
        return 1;
    }

    for (i = 0; i < RECORDS; ++i) {
        char key_text[24];
        char expected[VALUE_SIZE];
        int deleted = (i != 0 && i % 5 == 0);
        int updated = (i % 4 == 0);
        make_key(i, key_text);
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        rc = mdb_get(txn, dbi, &key, &value);
        if (deleted) {
            if (rc != MDB_NOTFOUND) {
                fprintf(stderr, "FAIL: %s expected deleted key %u to be absent\n", phase, i);
                return 1;
            }
            continue;
        }
        if (rc != MDB_SUCCESS)
            return fail_mdb("mdb_get(verify)", rc);
        make_value(i, updated, expected);
        if (value.mv_size != strlen(expected) ||
            memcmp(value.mv_data, expected, value.mv_size) != 0) {
            fprintf(stderr, "FAIL: %s value mismatch for key %u\n", phase, i);
            return 1;
        }
    }

    rc = mdb_cursor_open(txn, dbi, &cursor);
    if (rc != MDB_SUCCESS)
        return fail_mdb("mdb_cursor_open", rc);
    rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == MDB_SUCCESS) {
        ++cursor_count;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    mdb_cursor_close(cursor);
    if (rc != MDB_NOTFOUND)
        return fail_mdb("mdb_cursor_get", rc);
    if (cursor_count != expected_count) {
        fprintf(stderr, "FAIL: %s cursor expected %u rows, got %u\n",
                phase, expected_count, cursor_count);
        return 1;
    }
    printf("PROBE: %s verified %u records, cursor=%u\n",
           phase, expected_count, cursor_count);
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
    MDB_txn *reader = NULL;
    MDB_dbi dbi = 0;
    MDB_envinfo info;
    mdb_size_t map_size = INITIAL_MAPSIZE;
    unsigned growths = 0;
    unsigned first;
    unsigned i;
    int rc;
    int result = 1;
    unsigned deleted = 0;
    const unsigned expected_after_delete = RECORDS - ((RECORDS - 1) / 5);

    (void)snprintf(path, sizeof(path), "/tmp/flatl-stage871-%s",
                   (flags & MDB_WRITEMAP) ? "writemap" : "standard");
    if (remove_env_files(path))
        return 1;
    if (mkdir(path, 0777) != 0 && errno != EEXIST) {
        fprintf(stderr, "FAIL: mkdir(%s): errno=%d\n", path, errno);
        return 1;
    }

    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) return fail_mdb("mdb_env_create", rc);
    rc = mdb_env_set_mapsize(env, map_size);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize(initial)", rc); goto done; }
    rc = mdb_env_open(env, path, flags, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open", rc); goto done; }
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(create)", rc); goto done; }
    rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_dbi_open(create)", rc); goto done; }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(create)", rc); goto done; }

    for (first = 0; first < RECORDS; first += BATCH) {
        unsigned count = RECORDS - first;
        if (count > BATCH) count = BATCH;
        if (write_batch(env, dbi, first, count, &map_size, &growths, mode))
            goto done;
    }
    printf("PROBE: %s committed %u records in %u batches\n",
           mode, RECORDS, (RECORDS + BATCH - 1) / BATCH);

    /* An aborted write must not become visible. */
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(abort)", rc); goto done; }
    rc = put_index(txn, dbi, RECORDS + 1, 0);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(abort)", rc); goto done; }
    mdb_txn_abort(txn);
    txn = NULL;
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(check-abort)", rc); goto done; }
    {
        char missing_text[24];
        MDB_val missing;
        make_key(RECORDS + 1, missing_text);
        missing.mv_data = missing_text;
        missing.mv_size = strlen(missing_text);
        rc = mdb_get(txn, dbi, &missing, &(MDB_val){0});
        if (rc != MDB_NOTFOUND) {
            fprintf(stderr, "FAIL: %s aborted key should be absent, rc=%d\n", mode, rc);
            goto done;
        }
    }
    mdb_txn_abort(txn);
    txn = NULL;
    puts("PROBE: aborted transaction remained invisible");

    /* Reserve headroom for copy-on-write updates and deletes.  The initial
     * phase deliberately forces growth; this avoids resizing while a reader
     * snapshot is active in the next phase. */
    while (map_size < 8u * 1024u * 1024u) {
        if (grow_map(env, &map_size, mode))
            goto done;
        ++growths;
    }

    /* Check MDB_NOOVERWRITE and preserve a reader's pre-commit snapshot. */
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &reader);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(snapshot)", rc); goto done; }
    {
        char key_text[24], old_value[VALUE_SIZE];
        MDB_val key, value;
        make_key(0, key_text);
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        rc = mdb_get(reader, dbi, &key, &value);
        if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_get(snapshot-before)", rc); goto done; }
        make_value(0, 0, old_value);
        if (value.mv_size != strlen(old_value) || memcmp(value.mv_data, old_value, value.mv_size)) {
            fprintf(stderr, "FAIL: %s initial snapshot value mismatch\n", mode);
            goto done;
        }
    }
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(update)", rc); goto done; }
    {
        char key_text[24];
        MDB_val key, value;
        char duplicate_value[] = "must-not-overwrite";
        make_key(0, key_text);
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        value.mv_data = duplicate_value;
        value.mv_size = sizeof(duplicate_value) - 1;
        rc = mdb_put(txn, dbi, &key, &value, MDB_NOOVERWRITE);
        if (rc != MDB_KEYEXIST) {
            fprintf(stderr, "FAIL: %s expected MDB_KEYEXIST, got %d\n", mode, rc);
            goto done;
        }
    }
    rc = put_index(txn, dbi, 0, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(update-0)", rc); goto done; }
    for (i = 4; i < RECORDS; i += 4) {
        rc = put_index(txn, dbi, i, 1);
        if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_put(update)", rc); goto done; }
    }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(update)", rc); goto done; }
    {
        char key_text[24], old_value[VALUE_SIZE];
        MDB_val key, value;
        make_key(0, key_text);
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        rc = mdb_get(reader, dbi, &key, &value);
        make_value(0, 0, old_value);
        if (rc != MDB_SUCCESS || value.mv_size != strlen(old_value) ||
            memcmp(value.mv_data, old_value, value.mv_size)) {
            fprintf(stderr, "FAIL: %s reader snapshot changed after writer commit\n", mode);
            goto done;
        }
    }
    mdb_txn_abort(reader);
    reader = NULL;
    puts("PROBE: reader snapshot stable across writer commit; MDB_NOOVERWRITE checked");

    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(delete)", rc); goto done; }
    for (i = 5; i < RECORDS; i += 5) {
        char key_text[24];
        MDB_val key;
        make_key(i, key_text);
        key.mv_data = key_text;
        key.mv_size = strlen(key_text);
        rc = mdb_del(txn, dbi, &key, NULL);
        if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_del", rc); goto done; }
        ++deleted;
    }
    {
        char deleted_key_text[24];
        MDB_val deleted_key;
        make_key(5, deleted_key_text);
        deleted_key.mv_data = deleted_key_text;
        deleted_key.mv_size = strlen(deleted_key_text);
        rc = mdb_del(txn, dbi, &deleted_key, NULL);
        if (rc != MDB_NOTFOUND) {
            fprintf(stderr, "FAIL: %s expected MDB_NOTFOUND deleting an absent key, got %d\n", mode, rc);
            goto done;
        }
    }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_commit(delete)", rc); goto done; }
    if (deleted != RECORDS / 5) {
        fprintf(stderr, "FAIL: unexpected deleted count %u\n", deleted);
        goto done;
    }

    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(verify)", rc); goto done; }
    if (verify_all(txn, dbi, "pre-close verification", expected_after_delete))
        goto done;
    mdb_txn_abort(txn);
    txn = NULL;

    rc = mdb_env_info(env, &info);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_info", rc); goto done; }
    if (growths == 0 || info.me_mapsize <= INITIAL_MAPSIZE) {
        fprintf(stderr, "FAIL: %s expected map growth (growths=%u mapsize=%u)\n",
                mode, growths, (unsigned)info.me_mapsize);
        goto done;
    }
    printf("PROBE: %s map growth verified (%u resize(s), mapsize=%u)\n",
           mode, growths, (unsigned)info.me_mapsize);

    rc = mdb_env_sync(env, 1);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_sync", rc); goto done; }
    mdb_env_close(env);
    env = NULL;

    rc = mdb_env_create(&env);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_create(reopen)", rc); goto done; }
    rc = mdb_env_set_mapsize(env, map_size);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_set_mapsize(reopen)", rc); goto done; }
    rc = mdb_env_open(env, path, flags, 0664);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_env_open(reopen)", rc); goto done; }
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_txn_begin(reopen)", rc); goto done; }
    rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc != MDB_SUCCESS) { result = fail_mdb("mdb_dbi_open(reopen)", rc); goto done; }
    if (verify_all(txn, dbi, "after close/reopen", expected_after_delete))
        goto done;
    mdb_txn_abort(txn);
    txn = NULL;

    printf("PASS: LMDB %s stress, map growth, rollback, snapshot, errors, cursor, sync, persistence\n",
           mode);
    result = 0;

done:
    if (reader) mdb_txn_abort(reader);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    if (result == 0)
        (void)remove_env_files(path);
    return result;
}

int main(void)
{
    if (run_mode(0) != 0)
        return 1;
    if (run_mode(MDB_WRITEMAP) != 0)
        return 1;
    puts("PASS: Stage 871 advanced LMDB probes (standard + WRITEMAP)");
    return 0;
}
