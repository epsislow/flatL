#include "flat_dblm_runtime.h"

#include "lmdb.h"

#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <stdlib.h>
#define dblm_mkdir(path) _mkdir(path)
#else
#include <unistd.h>
#define dblm_mkdir(path) mkdir((path), 0775)
#endif

#define FLAT_DBLM_GLOBAL_ENVS 64

typedef struct FlatDblmGlobalEnv {
    MDB_env *env;
    MDB_dbi dbi;
    char path[FLAT_DBLM_PATH_MAX];
    unsigned refs;
} FlatDblmGlobalEnv;

/* LMDB explicitly forbids opening the same environment more than once in one
 * process. Per-VM handles therefore share a process-wide environment registry. */
static FlatDblmGlobalEnv flat_dblm_global_envs[FLAT_DBLM_GLOBAL_ENVS];
static atomic_flag flat_dblm_global_lock = ATOMIC_FLAG_INIT;

static void dblm_lock(void) {
    while (atomic_flag_test_and_set_explicit(&flat_dblm_global_lock, memory_order_acquire)) { }
}
static void dblm_unlock(void) {
    atomic_flag_clear_explicit(&flat_dblm_global_lock, memory_order_release);
}

static void dblm_error(char *err, size_t err_sz, const char *op, int rc) {
    if (err && err_sz) snprintf(err, err_sz, "dblm.%s: %s (%d)", op, mdb_strerror(rc), rc);
}

static int dblm_ensure_directory(const char *path) {
    char tmp[FLAT_DBLM_PATH_MAX];
    size_t n, i, start = 1;
    struct stat st;
    if (!path || !(n = strlen(path)) || n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
#if defined(_WIN32)
    if (n >= 3 && tmp[1] == ':') start = 3;
#endif
    for (i = start; i <= n; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\' || tmp[i] == '\0') {
            char saved = tmp[i];
            if (i == 0) continue;
            tmp[i] = '\0';
            if (tmp[0] && strcmp(tmp, ".") != 0 && strcmp(tmp, "..") != 0) {
                if (stat(tmp, &st) != 0) {
                    if (dblm_mkdir(tmp) != 0 && errno != EEXIST) {
                        tmp[i] = saved;
                        return -1;
                    }
                    if (stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
                        tmp[i] = saved;
                        return -1;
                    }
                } else if (!S_ISDIR(st.st_mode)) {
                    tmp[i] = saved;
                    return -1;
                }
            }
            tmp[i] = saved;
        }
    }
    return 0;
}

static int dblm_canonical_path(const char *path, char *out, size_t out_sz) {
#if defined(_WIN32)
    if (!_fullpath(out, path, out_sz)) return -1;
#else
    if (!realpath(path, out)) return -1;
#endif
    return strlen(out) < out_sz ? 0 : -1;
}

static int dblm_local_slot(FlatDblmRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !id) return -1;
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i)
        if (rt->entries[i].id == id) return i;
    return -1;
}

static FlatDblmGlobalEnv *dblm_global_for(FlatDblmRuntime *rt, uint32_t id) {
    int slot = dblm_local_slot(rt, id);
    int global_index;
    if (slot < 0) return NULL;
    global_index = rt->entries[slot].global_index;
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return NULL;
    if (!flat_dblm_global_envs[global_index].env) return NULL;
    return &flat_dblm_global_envs[global_index];
}

void flat_dblm_runtime_init(FlatDblmRuntime *rt) {
    if (!rt) return;
    memset(rt, 0, sizeof *rt);
    rt->next_id = 1;
}

int flat_dblm_close(FlatDblmRuntime *rt, uint32_t id, char *err, size_t err_sz,
                    int *out_lmdb_code) {
    int slot, global_index;
    if (out_lmdb_code) *out_lmdb_code = 0;
    slot = dblm_local_slot(rt, id);
    if (slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.close.handle");
        return -1;
    }
    global_index = rt->entries[slot].global_index;
    dblm_lock();
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS ||
        !flat_dblm_global_envs[global_index].env || !flat_dblm_global_envs[global_index].refs) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.close.registry");
        return -1;
    }
    if (--flat_dblm_global_envs[global_index].refs == 0) {
        mdb_dbi_close(flat_dblm_global_envs[global_index].env, flat_dblm_global_envs[global_index].dbi);
        mdb_env_close(flat_dblm_global_envs[global_index].env);
        memset(&flat_dblm_global_envs[global_index], 0, sizeof flat_dblm_global_envs[global_index]);
    }
    dblm_unlock();
    memset(&rt->entries[slot], 0, sizeof rt->entries[slot]);
    rt->entries[slot].global_index = -1;
    return 0;
}

void flat_dblm_runtime_destroy(FlatDblmRuntime *rt) {
    int i;
    if (!rt) return;
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i) {
        if (rt->entries[i].id) {
            char ignored[64]; int code = 0;
            (void)flat_dblm_close(rt, rt->entries[i].id, ignored, sizeof ignored, &code);
        }
    }
    memset(rt, 0, sizeof *rt);
}

int flat_dblm_open(FlatDblmRuntime *rt, const char *path, uint32_t *out_id,
                   char *err, size_t err_sz, int *out_lmdb_code) {
    char canonical[FLAT_DBLM_PATH_MAX];
    int local_slot = -1, global_index = -1, free_global = -1, i, rc;
    uint32_t id;
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !path || !path[0] || !out_id ||
        strcmp(path, ":memory:") == 0 || strcmp(path, "-") == 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i)
        if (!rt->entries[i].id) { local_slot = i; break; }
    if (local_slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.capacity");
        return -1;
    }
    if (dblm_ensure_directory(path) != 0 || dblm_canonical_path(path, canonical, sizeof canonical) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }
    dblm_lock();
    for (i = 0; i < FLAT_DBLM_GLOBAL_ENVS; ++i) {
        if (!flat_dblm_global_envs[i].env) {
            if (free_global < 0) free_global = i;
        } else if (strcmp(flat_dblm_global_envs[i].path, canonical) == 0) {
            global_index = i;
            break;
        }
    }
    if (global_index >= 0) {
        flat_dblm_global_envs[global_index].refs++;
    } else {
        if (free_global < 0) {
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.open.global_capacity");
            return -1;
        }
        rc = mdb_env_create(&env);
        if (rc == 0) rc = mdb_env_set_maxreaders(env, 256);
        if (rc == 0) rc = mdb_env_open(env, canonical, 0, 0664);
        if (rc == 0) rc = mdb_txn_begin(env, NULL, 0, &txn);
        if (rc == 0) rc = mdb_dbi_open(txn, NULL, 0, &dbi);
        if (rc == 0) {
            rc = mdb_txn_commit(txn);
            txn = NULL;
        }
        if (rc != 0) {
            if (txn) mdb_txn_abort(txn);
            if (env) mdb_env_close(env);
            dblm_error(err, err_sz, "open", rc);
            if (out_lmdb_code) *out_lmdb_code = rc;
            dblm_unlock();
            return -1;
        }
        global_index = free_global;
        flat_dblm_global_envs[global_index].env = env;
        flat_dblm_global_envs[global_index].dbi = dbi;
        flat_dblm_global_envs[global_index].refs = 1;
        snprintf(flat_dblm_global_envs[global_index].path,
                 sizeof flat_dblm_global_envs[global_index].path, "%s", canonical);
    }
    dblm_unlock();
    id = rt->next_id++;
    if (!id) id = rt->next_id++;
    rt->entries[local_slot].id = id;
    rt->entries[local_slot].global_index = global_index;
    *out_id = id;
    return 0;
}

static int dblm_validate_key(MDB_env *env, const void *key, size_t key_len,
                             MDB_val *out, char *err, size_t err_sz) {
    int max_key;
    if (!env || (!key && key_len) || key_len == 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.invalid");
        return -1;
    }
    max_key = mdb_env_get_maxkeysize(env);
    if (max_key <= 0 || key_len > (size_t)max_key) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.too_long");
        return -1;
    }
    out->mv_size = key_len;
    out->mv_data = (void *)key;
    return 0;
}

int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    MDB_dbi dbi = global ? global->dbi : 0;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!env || (!value && value_len) || dblm_validate_key(env, key, key_len, &k, err, err_sz) != 0) return -1;
    v.mv_size = value_len; v.mv_data = (void *)value;
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc == 0) rc = mdb_put(txn, dbi, &k, &v, 0);
    if (rc != 0) {
        if (txn) mdb_txn_abort(txn);
        dblm_error(err, err_sz, "set", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    rc = mdb_txn_commit(txn);
    if (rc != 0) {
        dblm_error(err, err_sz, "set", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

int flat_dblm_get(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, FlatValue *out, FlatStringPool *pool,
                  int *out_found, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    MDB_dbi dbi = global ? global->dbi : 0;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!env || !out || !out_found || dblm_validate_key(env, key, key_len, &k, err, err_sz) != 0) return -1;
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc == 0) rc = mdb_get(txn, dbi, &k, &v);
    if (rc == MDB_NOTFOUND) {
        mdb_txn_abort(txn);
        return flat_value_set_null(out);
    }
    if (rc != 0) {
        if (txn) mdb_txn_abort(txn);
        dblm_error(err, err_sz, "get", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    if (v.mv_size <= FLAT_INLINE_STR_MAX) {
        if (flat_value_set_str_inline(out, (const char *)v.mv_data, v.mv_size) != 0) {
            mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.get.value");
            return -1;
        }
    } else {
        uint32_t ref;
        if (!pool || flat_pool_alloc_copy(pool, v.mv_data, v.mv_size, &ref) != 0) {
            mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.memory");
            return -1;
        }
        if (flat_value_set_str_ref(out, ref) != 0) {
            mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.memory");
            return -1;
        }
    }
    *out_found = 1;
    mdb_txn_abort(txn);
    return 0;
}

int flat_dblm_del(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, int *out_deleted,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    MDB_dbi dbi = global ? global->dbi : 0;
    MDB_txn *txn = NULL;
    MDB_val k;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_deleted) *out_deleted = 0;
    if (!env || !out_deleted || dblm_validate_key(env, key, key_len, &k, err, err_sz) != 0) return -1;
    rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc == 0) rc = mdb_del(txn, dbi, &k, NULL);
    if (rc == MDB_NOTFOUND) {
        mdb_txn_abort(txn);
        return 0;
    }
    if (rc != 0) {
        if (txn) mdb_txn_abort(txn);
        dblm_error(err, err_sz, "del", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    rc = mdb_txn_commit(txn);
    if (rc != 0) {
        dblm_error(err, err_sz, "del", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    *out_deleted = 1;
    return 0;
}

int flat_dblm_has(FlatDblmRuntime *rt, uint32_t id,
                  const void *key, size_t key_len, int *out_found,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    MDB_dbi dbi = global ? global->dbi : 0;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!env || !out_found || dblm_validate_key(env, key, key_len, &k, err, err_sz) != 0) return -1;
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc == 0) rc = mdb_get(txn, dbi, &k, &v);
    if (txn) mdb_txn_abort(txn);
    if (rc == MDB_NOTFOUND) return 0;
    if (rc != 0) {
        dblm_error(err, err_sz, "has", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    *out_found = 1;
    return 0;
}

int flat_dblm_sync(FlatDblmRuntime *rt, uint32_t id,
                   char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!env) { if (err && err_sz) snprintf(err, err_sz, "dblm.sync.handle"); return -1; }
    rc = mdb_env_sync(env, 1);
    if (rc != 0) {
        dblm_error(err, err_sz, "sync", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

int flat_dblm_count(FlatDblmRuntime *rt, uint32_t id, uint64_t *out_count,
                    char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_env *env = global ? global->env : NULL;
    MDB_dbi dbi = global ? global->dbi : 0;
    MDB_txn *txn = NULL;
    MDB_stat stat;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!env || !out_count) { if (err && err_sz) snprintf(err, err_sz, "dblm.count.handle"); return -1; }
    rc = mdb_txn_begin(env, NULL, MDB_RDONLY, &txn);
    if (rc == 0) rc = mdb_stat(txn, dbi, &stat);
    if (txn) mdb_txn_abort(txn);
    if (rc != 0) {
        dblm_error(err, err_sz, "count", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    *out_count = (uint64_t)stat.ms_entries;
    return 0;
}
