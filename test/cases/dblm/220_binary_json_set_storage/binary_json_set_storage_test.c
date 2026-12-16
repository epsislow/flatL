#include "flat_dblm_runtime.h"
#include "flat_dblm_binary_json.h"
#include "flat_value.h"
#include "lmdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int open_format(FlatDblmRuntime *rt, const char *path, uint32_t *id,
                       char *err, size_t errsz, int *lmdb) {
    flat_dblm_runtime_init(rt);
    return flat_dblm_open_ex_cache_format(rt, path, 0, 1000, 1024 * 1024,
        0, 0, 0, 0, 1, 1, id, err, errsz, lmdb);
}

static int close_format(FlatDblmRuntime *rt, uint32_t id) {
    char err[128] = {0}; int lmdb = 0;
    if (flat_dblm_close(rt, id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "close failed: %s (%d)\n", err, lmdb);
        return -1;
    }
    flat_dblm_runtime_destroy(rt);
    return 0;
}

int main(void) {
    const char *tmpdir = getenv("TMPDIR");
    const char *json1 = "{\"name\":\"first\",\"items\":[1,{\"x\":true}]}";
    const char *json2 = "{\"name\":\"second\",\"items\":[null,2.5,{\"x\":false}]}";
    char root[512], path[768], err[256] = {0}; int n, lmdb = 0, found = 0;
    FlatDblmRuntime rt; uint32_t id = 0;
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi dbi; MDB_val key, value;
    FlatStringPool *sp = NULL, *expected_sp = NULL; FlatCollectionPool *cp = NULL, *expected_cp = NULL; FlatValue decoded, expected;
    char rendered[4096], expected_rendered[4096]; int rc = 1;
    if (!tmpdir || !tmpdir[0]) tmpdir = "/tmp";
    n = snprintf(root, sizeof root, "%s/flat-dblm-bjson-set-XXXXXX", tmpdir);
    if (n < 0 || (size_t)n >= sizeof root || !mkdtemp(root)) { perror("mkdtemp"); return 1; }
    n = snprintf(path, sizeof path, "%s/env", root);
    if (n < 0 || (size_t)n >= sizeof path) return 1;
    if (open_format(&rt, path, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "open failed: %s (%d)\n", err, lmdb); goto done;
    }
    if (flat_dblm_set(&rt, id, 0, "record", 6, json1, strlen(json1), err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "first set failed: %s (%d)\n", err, lmdb); goto close_runtime;
    }
    if (flat_dblm_set(&rt, id, 0, "record", 6, json2, strlen(json2), err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "overwrite failed: %s (%d)\n", err, lmdb); goto close_runtime;
    }
    if (flat_dblm_set(&rt, id, 0, "invalid", 7, "{bad", 4, err, sizeof err, &lmdb) == 0) {
        fprintf(stderr, "invalid JSON unexpectedly accepted\n"); goto close_runtime;
    }
    if (strcmp(err, "dblm.set.invalid_json") != 0) {
        fprintf(stderr, "unexpected invalid JSON error: %s\n", err); goto close_runtime;
    }
    if (close_format(&rt, id) != 0) { id = 0; goto done; }
    id = 0;

    if (mdb_env_create(&env) != 0 || mdb_env_set_maxdbs(env, 256) != 0 ||
        mdb_env_open(env, path, MDB_NOTLS, 0664) != 0 ||
        mdb_txn_begin(env, NULL, MDB_RDONLY, &txn) != 0 ||
        mdb_dbi_open(txn, NULL, 0, &dbi) != 0) {
        fprintf(stderr, "raw LMDB open failed\n"); goto done;
    }
    key.mv_data = (void *)"record"; key.mv_size = 6;
    if (mdb_get(txn, dbi, &key, &value) != 0) { fprintf(stderr, "record missing\n"); goto done; }
    if (value.mv_size < 32 || memcmp(value.mv_data, "FLJ1", 4) != 0) {
        fprintf(stderr, "stored record is not FLJ1 (size=%lu)\n", (unsigned long)value.mv_size); goto done;
    }
    key.mv_data = (void *)"invalid"; key.mv_size = 7;
    found = (mdb_get(txn, dbi, &key, &value) == 0);
    if (found) { fprintf(stderr, "invalid record was persisted\n"); goto done; }
    key.mv_data = (void *)"record"; key.mv_size = 6;
    if (mdb_get(txn, dbi, &key, &value) != 0) goto done;
    sp = flat_pool_create(); cp = flat_coll_create();
    expected_sp = flat_pool_create(); expected_cp = flat_coll_create();
    if (!sp || !cp || !expected_sp || !expected_cp ||
        flat_dblm_bjson_decode(value.mv_data, value.mv_size, sp, cp, &decoded) != 0 ||
        flat_json_parse(json2, &expected, expected_sp, expected_cp) != 0 ||
        flat_json_stringify(&decoded, sp, cp, rendered, sizeof rendered) != 0 ||
        flat_json_stringify(&expected, expected_sp, expected_cp, expected_rendered, sizeof expected_rendered) != 0) {
        fprintf(stderr, "stored FLJ1 decode/expected parse failed\n"); goto done;
    }
    if (strcmp(rendered, expected_rendered) != 0) {
        fprintf(stderr, "stored value mismatch: %s (expected %s)\n", rendered, expected_rendered); goto done;
    }
    puts("dblm-bjson-set-storage-ok"); rc = 0;
done:
    if (expected_cp) flat_coll_destroy(expected_cp);
    if (expected_sp) flat_pool_destroy(expected_sp);
    if (cp) flat_coll_destroy(cp);
    if (sp) flat_pool_destroy(sp);
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    if (id) (void)close_format(&rt, id);
    return rc;
close_runtime:
    (void)close_format(&rt, id); id = 0;
    goto done;
}
