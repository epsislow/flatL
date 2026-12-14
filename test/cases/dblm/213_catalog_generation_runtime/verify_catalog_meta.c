#include "lmdb.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t read_le64(const unsigned char *p) {
    uint64_t v = 0; int i;
    for (i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}

static int verify_one(const char *path, uint64_t expected_epoch, uint64_t expected_generation) {
    MDB_env *env = NULL; MDB_txn *txn = NULL; MDB_dbi meta; MDB_val key, value;
    uint64_t epoch, generation; int rc = 1;
    if (mdb_env_create(&env) != 0 || mdb_env_set_maxdbs(env, 256) != 0 ||
        mdb_env_open(env, path, MDB_RDONLY, 0664) != 0 ||
        mdb_txn_begin(env, NULL, MDB_RDONLY, &txn) != 0 ||
        mdb_dbi_open(txn, "__flat_dblm_meta_v1", 0, &meta) != 0) goto done;
    key.mv_data = (void *)"catalog_epoch"; key.mv_size = strlen("catalog_epoch");
    if (mdb_get(txn, meta, &key, &value) != 0 || value.mv_size != 8) goto done;
    epoch = read_le64((const unsigned char *)value.mv_data);
    key.mv_data = (void *)"catalog_generation"; key.mv_size = strlen("catalog_generation");
    if (mdb_get(txn, meta, &key, &value) != 0 || value.mv_size != 8) goto done;
    generation = read_le64((const unsigned char *)value.mv_data);
    if (epoch != expected_epoch || generation != expected_generation) {
        fprintf(stderr, "%s: expected epoch=%llu generation=%llu, got epoch=%llu generation=%llu\n",
                path, (unsigned long long)expected_epoch, (unsigned long long)expected_generation,
                (unsigned long long)epoch, (unsigned long long)generation);
        goto done;
    }
    rc = 0;
done:
    if (txn) mdb_txn_abort(txn);
    if (env) mdb_env_close(env);
    return rc;
}

int main(int argc, char **argv) {
    int i;
    if (argc < 4 || (argc - 1) % 3 != 0) return 2;
    for (i = 1; i < argc; i += 3) {
        uint64_t epoch = (uint64_t)strtoull(argv[i + 1], NULL, 10);
        uint64_t generation = (uint64_t)strtoull(argv[i + 2], NULL, 10);
        if (verify_one(argv[i], epoch, generation) != 0) return 1;
    }
    puts("catalog-meta-epoch-generation-ok");
    return 0;
}
