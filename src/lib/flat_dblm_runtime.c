#include "flat_dblm_runtime.h"

#include "lmdb.h"
#include "flat_number.h"
#include "flat_sync.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#define dblm_mkdir(path) _mkdir(path)
#elif defined(__EMSCRIPTEN__)
#include <unistd.h>
#define dblm_mkdir(path) mkdir((path), 0775)
#else
#include <pthread.h>
#include <unistd.h>
#define dblm_mkdir(path) mkdir((path), 0775)
#endif

#define FLAT_DBLM_GLOBAL_ENVS 64
#define FLAT_DBLM_CATALOG_DBI_NAME "__flat_dblm_index_catalog_v1"
#define FLAT_DBLM_INDEX_DBI_PREFIX "__flat_dblm_idx_"
#define FLAT_DBLM_INDEX_DBI_PREFIX_LEN (sizeof(FLAT_DBLM_INDEX_DBI_PREFIX) - 1)

typedef struct FlatDblmGlobalEnv {
    MDB_env *env;
    MDB_dbi dbi;
    MDB_dbi catalog_dbi;
    MDB_dbi index_dbis[FLAT_DBLM_MAX_INDEXES];
    char index_names[FLAT_DBLM_MAX_INDEXES][FLAT_DBLM_INDEX_NAME_MAX + 1];
    unsigned index_count;
    char path[FLAT_DBLM_PATH_MAX];
    unsigned refs;
    int state; /* 0 empty, 1 opening, 2 ready, 3 closing */
    int writer_active;
    FlatDblmThreadId writer_thread;
} FlatDblmGlobalEnv;

/* LMDB explicitly forbids opening the same environment more than once in one
 * process. Per-VM handles and transaction handles share this registry. */
static FlatDblmGlobalEnv flat_dblm_global_envs[FLAT_DBLM_GLOBAL_ENVS];
static FlatMutex flat_dblm_global_mutex = FLAT_MUTEX_INITIALIZER;
static FlatCond flat_dblm_global_cond = FLAT_COND_INITIALIZER;

static void dblm_lock(void) { (void)flat_mutex_lock(&flat_dblm_global_mutex); }
static void dblm_unlock(void) { (void)flat_mutex_unlock(&flat_dblm_global_mutex); }

static int dblm_index_cache_find(FlatDblmGlobalEnv *global, const char *name) {
    unsigned i;
    for (i = 0; i < global->index_count; ++i)
        if (strcmp(global->index_names[i], name) == 0) return (int)i;
    return -1;
}

static void dblm_index_cache_add(FlatDblmGlobalEnv *global, const char *name, MDB_dbi dbi) {
    int slot;
    slot = dblm_index_cache_find(global, name);
    if (slot < 0 && global->index_count < FLAT_DBLM_MAX_INDEXES) slot = (int)global->index_count++;
    if (slot >= 0) {
        snprintf(global->index_names[slot], sizeof(global->index_names[slot]), "%s", name);
        global->index_dbis[slot] = dbi;
    }
}

static void dblm_index_cache_remove(FlatDblmGlobalEnv *global, const char *name) {
    int slot; unsigned i;
    slot = dblm_index_cache_find(global, name);
    if (slot >= 0) {
        for (i = (unsigned)slot + 1; i < global->index_count; ++i) {
            global->index_dbis[i - 1] = global->index_dbis[i];
            memcpy(global->index_names[i - 1], global->index_names[i], sizeof(global->index_names[i - 1]));
        }
        global->index_count--;
    }
}

static int dblm_index_cache_get(FlatDblmGlobalEnv *global, const char *name, MDB_dbi *out) {
    int slot;
    dblm_lock(); slot = dblm_index_cache_find(global, name);
    if (slot >= 0) *out = global->index_dbis[slot];
    dblm_unlock();
    return slot >= 0 ? 0 : -1;
}

static FlatDblmThreadId dblm_current_thread(void) {
#if defined(_WIN32)
    return (FlatDblmThreadId)GetCurrentThreadId();
#elif defined(__EMSCRIPTEN__)
    /* The current WASM build is single-threaded. Task ownership is still
     * checked independently through FlatL's task bridge. */
    return (FlatDblmThreadId)1;
#else
    return pthread_self();
#endif
}

static int dblm_same_thread(FlatDblmThreadId a, FlatDblmThreadId b) {
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    return a == b;
#else
    return pthread_equal(a, b) != 0;
#endif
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
    if (!rt || !id || (id & (FLAT_DBLM_TX_HANDLE_BIT | FLAT_DBLM_CURSOR_HANDLE_BIT))) return -1;
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i)
        if (rt->entries[i].id == id) return i;
    return -1;
}

static int dblm_cursor_slot(FlatDblmRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !(id & FLAT_DBLM_CURSOR_HANDLE_BIT) || (id & FLAT_DBLM_TX_HANDLE_BIT)) return -1;
    for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i)
        if (rt->cursors[i].id == id) return i;
    return -1;
}

static int dblm_tx_slot(FlatDblmRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !(id & FLAT_DBLM_TX_HANDLE_BIT)) return -1;
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i)
        if (rt->transactions[i].id == id) return i;
    return -1;
}

static FlatDblmGlobalEnv *dblm_global_at(int global_index) {
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return NULL;
    /* A published handle owns a reference, so the environment cannot transition
     * to CLOSING while this handle is valid. Keep this read lock-free: callers
     * also use this helper while holding the registry mutex. */
    if (!flat_dblm_global_envs[global_index].env) return NULL;
    return &flat_dblm_global_envs[global_index];
}

static FlatDblmGlobalEnv *dblm_global_for(FlatDblmRuntime *rt, uint32_t id) {
    int slot = dblm_local_slot(rt, id);
    if (slot < 0) return NULL;
    return dblm_global_at(rt->entries[slot].global_index);
}

/* A transaction owns an extra environment reference, so closing the DB handle
 * cannot invalidate an active transaction. */
static void dblm_release_global_ref(int global_index) {
    MDB_env *env = NULL;
    MDB_dbi dbi = 0, catalog_dbi = 0, index_dbis[FLAT_DBLM_MAX_INDEXES];
    unsigned index_count = 0, i;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 2 &&
        flat_dblm_global_envs[global_index].refs) {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        if (--g->refs == 0) {
            g->state = 3; /* Keep the path reserved until LMDB has fully closed. */
            env = g->env; dbi = g->dbi; catalog_dbi = g->catalog_dbi;
            index_count = g->index_count;
            for (i = 0; i < index_count; ++i) index_dbis[i] = g->index_dbis[i];
        }
    }
    dblm_unlock();
    if (!env) return;
    for (i = 0; i < index_count; ++i) mdb_dbi_close(env, index_dbis[i]);
    mdb_dbi_close(env, catalog_dbi);
    mdb_dbi_close(env, dbi);
    mdb_env_close(env);
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 3) {
        memset(&flat_dblm_global_envs[global_index], 0, sizeof flat_dblm_global_envs[global_index]);
        (void)flat_cond_broadcast(&flat_dblm_global_cond);
    }
    dblm_unlock();
}

static FlatDblmTransaction *dblm_transaction_for(FlatDblmRuntime *rt, uint32_t id,
                                                  uint64_t task_id, char *err,
                                                  size_t err_sz) {
    int slot = dblm_tx_slot(rt, id);
    FlatDblmTransaction *tx;
    if (slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.handle");
        return NULL;
    }
    tx = &rt->transactions[slot];
    if (tx->owner_task_id != task_id || !dblm_same_thread(tx->owner_thread, dblm_current_thread())) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.owner");
        return NULL;
    }
    if (!tx->txn || !dblm_global_at(tx->global_index)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.closed");
        return NULL;
    }
    return tx;
}

static void dblm_tx_clear(FlatDblmRuntime *rt, int slot) {
    FlatDblmTransaction *tx = &rt->transactions[slot];
    int global_index = tx->global_index;
    int readonly = tx->readonly;
    FlatDblmThreadId owner_thread = tx->owner_thread;
    if (!readonly) {
        dblm_lock();
        if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
            flat_dblm_global_envs[global_index].env &&
            flat_dblm_global_envs[global_index].writer_active &&
            dblm_same_thread(flat_dblm_global_envs[global_index].writer_thread, owner_thread)) {
            flat_dblm_global_envs[global_index].writer_active = 0;
        }
        dblm_unlock();
    }
    free(tx->index_defs);
    memset(tx, 0, sizeof *tx);
    tx->global_index = -1;
    dblm_release_global_ref(global_index);
}

void flat_dblm_runtime_init(FlatDblmRuntime *rt) {
    int i;
    if (!rt) return;
    memset(rt, 0, sizeof *rt);
    rt->next_id = 1;
    rt->next_tx_id = FLAT_DBLM_TX_HANDLE_BIT | 1u;
    rt->next_cursor_id = FLAT_DBLM_CURSOR_HANDLE_BIT | 1u;
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i) rt->entries[i].global_index = -1;
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) rt->transactions[i].global_index = -1;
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
    memset(&rt->entries[slot], 0, sizeof rt->entries[slot]);
    rt->entries[slot].global_index = -1;
    dblm_release_global_ref(global_index);
    return 0;
}

int flat_dblm_begin(FlatDblmRuntime *rt, uint32_t db_id, int readonly,
                    uint64_t task_id, uint32_t *out_tx_id, char *err, size_t err_sz,
                    int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, db_id);
    FlatDblmThreadId thread_id = dblm_current_thread();
    MDB_txn *txn = NULL;
    uint32_t tx_id;
    int slot = -1, i, rc, global_index;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !out_tx_id) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.begin.handle");
        return -1;
    }
    global_index = rt->entries[dblm_local_slot(rt, db_id)].global_index;
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i)
        if (!rt->transactions[i].id && slot < 0) slot = i;
    if (slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.capacity");
        return -1;
    }
    dblm_lock();
    if (!dblm_global_at(global_index)) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.begin.handle");
        return -1;
    }
    if (!readonly && flat_dblm_global_envs[global_index].writer_active &&
        dblm_same_thread(flat_dblm_global_envs[global_index].writer_thread, thread_id)) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.write_active");
        return -1;
    }
    flat_dblm_global_envs[global_index].refs++;
    dblm_unlock();

    rc = mdb_txn_begin(global->env, NULL, readonly ? MDB_RDONLY : 0, &txn);
    if (rc != 0) {
        dblm_release_global_ref(global_index);
        dblm_error(err, err_sz, "begin", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    if (!readonly) {
        dblm_lock();
        flat_dblm_global_envs[global_index].writer_active = 1;
        flat_dblm_global_envs[global_index].writer_thread = thread_id;
        dblm_unlock();
    }
    tx_id = rt->next_tx_id++;
    if (!(tx_id & FLAT_DBLM_TX_HANDLE_BIT)) {
        rt->next_tx_id = FLAT_DBLM_TX_HANDLE_BIT | 1u;
    rt->next_cursor_id = FLAT_DBLM_CURSOR_HANDLE_BIT | 1u;
        tx_id = rt->next_tx_id++;
    }
    if (!tx_id) tx_id = FLAT_DBLM_TX_HANDLE_BIT | 1u;
    rt->transactions[slot].id = tx_id;
    rt->transactions[slot].global_index = global_index;
    rt->transactions[slot].txn = txn;
    rt->transactions[slot].owner_task_id = task_id;
    rt->transactions[slot].owner_thread = thread_id;
    rt->transactions[slot].readonly = readonly ? 1 : 0;
    *out_tx_id = tx_id;
    return 0;
}

int flat_dblm_commit(FlatDblmRuntime *rt, uint32_t tx_id, uint64_t task_id,
                     char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmTransaction *tx;
    int slot, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    tx = dblm_transaction_for(rt, tx_id, task_id, err, err_sz);
    if (!tx) return -1;
    slot = dblm_tx_slot(rt, tx_id);
    if (tx->cursor_count) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.cursor_open");
        return -1;
    }
    rc = mdb_txn_commit((MDB_txn *)tx->txn);
    tx->txn = NULL; /* LMDB frees the transaction even when commit reports an error. */
    dblm_tx_clear(rt, slot);
    if (rc != 0) {
        dblm_error(err, err_sz, "commit", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

int flat_dblm_abort(FlatDblmRuntime *rt, uint32_t tx_id, uint64_t task_id,
                    char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmTransaction *tx;
    int slot;
    if (out_lmdb_code) *out_lmdb_code = 0;
    tx = dblm_transaction_for(rt, tx_id, task_id, err, err_sz);
    if (!tx) return -1;
    slot = dblm_tx_slot(rt, tx_id);
    if (tx->cursor_count) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.tx.cursor_open");
        return -1;
    }
    mdb_txn_abort((MDB_txn *)tx->txn);
    tx->txn = NULL;
    dblm_tx_clear(rt, slot);
    return 0;
}


static int dblm_is_catalog_key(const void *key, size_t key_len);
static int dblm_index_name_valid(const char *name, size_t len);
static int dblm_index_path_valid(const char *path, size_t len);
static int dblm_validate_key(MDB_env *env, const void *key, size_t key_len, MDB_val *out, char *err, size_t err_sz);

static FlatDblmCursor *dblm_cursor_for(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                      char *err, size_t err_sz) {
    int slot = dblm_cursor_slot(rt, id);
    FlatDblmCursor *cur;
    if (slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.handle"); return NULL; }
    cur = &rt->cursors[slot];
    if (cur->owner_task_id != task_id || !dblm_same_thread(cur->owner_thread, dblm_current_thread())) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.owner");
        return NULL;
    }
    if (!cur->cursor || !cur->txn || !dblm_global_at(cur->global_index)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.closed");
        return NULL;
    }
    return cur;
}

static void dblm_cursor_clear(FlatDblmRuntime *rt, int slot) {
    FlatDblmCursor *cur = &rt->cursors[slot];
    int global_index = cur->global_index;
    uint32_t tx_id = cur->tx_id;
    int owns_txn = cur->owns_txn;
    if (cur->cursor) mdb_cursor_close((MDB_cursor *)cur->cursor);
    if (owns_txn && cur->txn) mdb_txn_abort((MDB_txn *)cur->txn);
    if (tx_id) {
        int tx_slot = dblm_tx_slot(rt, tx_id);
        if (tx_slot >= 0 && rt->transactions[tx_slot].cursor_count)
            rt->transactions[tx_slot].cursor_count--;
    }
    memset(cur, 0, sizeof *cur);
    cur->global_index = -1;
    if (owns_txn) dblm_release_global_ref(global_index);
}

int flat_dblm_cursor_open(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          uint32_t *out_cursor_id, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    FlatDblmTransaction *tx = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    uint32_t cursor_id;
    int slot = -1, i, owns_txn = 0, global_index = -1, rc;
    FlatDblmThreadId thread_id = dblm_current_thread();
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !out_cursor_id) { if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.args"); return -1; }
    for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i) if (!rt->cursors[i].id) { slot = i; break; }
    if (slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.capacity"); return -1; }
    if (id & FLAT_DBLM_TX_HANDLE_BIT) {
        tx = dblm_transaction_for(rt, id, task_id, err, err_sz);
        if (!tx) return -1;
        global_index = tx->global_index;
        global = dblm_global_at(global_index);
        txn = (MDB_txn *)tx->txn;
        if (!global) { if (err && err_sz) snprintf(err, err_sz, "dblm.tx.closed"); return -1; }
    } else {
        int db_slot = dblm_local_slot(rt, id);
        if (db_slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid"); return -1; }
        global_index = rt->entries[db_slot].global_index;
        global = dblm_global_at(global_index);
        if (!global) { if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid"); return -1; }
        dblm_lock();
        if (!dblm_global_at(global_index)) { dblm_unlock(); if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid"); return -1; }
        flat_dblm_global_envs[global_index].refs++;
        dblm_unlock();
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) { dblm_release_global_ref(global_index); dblm_error(err, err_sz, "cursor.begin", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
        owns_txn = 1;
    }
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc != 0) {
        if (owns_txn) { mdb_txn_abort(txn); dblm_release_global_ref(global_index); }
        dblm_error(err, err_sz, "cursor.open", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1;
    }
    cursor_id = rt->next_cursor_id++;
    if (!(cursor_id & FLAT_DBLM_CURSOR_HANDLE_BIT) || (cursor_id & FLAT_DBLM_TX_HANDLE_BIT)) {
        rt->next_cursor_id = FLAT_DBLM_CURSOR_HANDLE_BIT | 1u;
        cursor_id = rt->next_cursor_id++;
    }
    rt->cursors[slot].id = cursor_id;
    rt->cursors[slot].global_index = global_index;
    rt->cursors[slot].txn = txn;
    rt->cursors[slot].cursor = cursor;
    rt->cursors[slot].tx_id = tx ? id : 0;
    rt->cursors[slot].owner_task_id = task_id;
    rt->cursors[slot].owner_thread = thread_id;
    rt->cursors[slot].owns_txn = owns_txn;
    if (tx) tx->cursor_count++;
    *out_cursor_id = cursor_id;
    return 0;
}

int flat_dblm_cursor_close(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                           char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmCursor *cur;
    int slot;
    if (out_lmdb_code) *out_lmdb_code = 0;
    cur = dblm_cursor_for(rt, cursor_id, task_id, err, err_sz);
    if (!cur) return -1;
    slot = dblm_cursor_slot(rt, cursor_id);
    dblm_cursor_clear(rt, slot);
    return 0;
}

int flat_dblm_cursor_move(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                          int operation, const void *key, size_t key_len, int *out_found,
                          char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmCursor *cur;
    MDB_val k, v;
    MDB_cursor_op op;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!out_found || !(cur = dblm_cursor_for(rt, cursor_id, task_id, err, err_sz))) return -1;
    switch (operation) {
        case 0: op = MDB_FIRST; break;
        case 1: op = MDB_LAST; break;
        case 2: op = MDB_NEXT; break;
        case 3: op = MDB_PREV; break;
        case 4:
            if (dblm_validate_key(dblm_global_at(cur->global_index)->env, key, key_len, &k, err, err_sz) != 0) return -1;
            op = MDB_SET_RANGE; break;
        default: if (err && err_sz) snprintf(err, err_sz, "dblm.cursor.operation"); return -1;
    }
    rc = mdb_cursor_get((MDB_cursor *)cur->cursor, &k, &v, op);
    while (rc == 0 && dblm_is_catalog_key(k.mv_data, k.mv_size)) {
        MDB_cursor_op skip_op = (operation == 1 || operation == 3) ? MDB_PREV : MDB_NEXT;
        rc = mdb_cursor_get((MDB_cursor *)cur->cursor, &k, &v, skip_op);
    }
    if (rc == MDB_NOTFOUND) return 0;
    if (rc != 0) { dblm_error(err, err_sz, "cursor.move", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
    *out_found = 1;
    return 0;
}

int flat_dblm_cursor_value(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                           int want_key, FlatValue *out, FlatStringPool *pool,
                           char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmCursor *cur;
    MDB_val k, v;
    MDB_val *selected;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!out || !(cur = dblm_cursor_for(rt, cursor_id, task_id, err, err_sz))) return -1;
    rc = mdb_cursor_get((MDB_cursor *)cur->cursor, &k, &v, MDB_GET_CURRENT);
    if (rc != 0) { if (rc == MDB_NOTFOUND && err && err_sz) snprintf(err, err_sz, "dblm.cursor.position"); else dblm_error(err, err_sz, "cursor.current", rc); if (out_lmdb_code) *out_lmdb_code = rc == MDB_NOTFOUND ? 0 : rc; return -1; }
    selected = want_key ? &k : &v;
    if (selected->mv_size <= FLAT_INLINE_STR_MAX)
        return flat_value_set_str_inline(out, (const char *)selected->mv_data, selected->mv_size);
    else {
        uint32_t ref;
        if (!pool || flat_pool_alloc_copy(pool, selected->mv_data, selected->mv_size, &ref) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.memory");
            return -1;
        }
        if (flat_value_set_str_ref(out, ref) != 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.memory"); return -1; }
        return 0;
    }
}

void flat_dblm_runtime_destroy(FlatDblmRuntime *rt) {
    int i;
    if (!rt) return;
    /* Cursors must be closed before their owning transactions are ended. */
    for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i)
        if (rt->cursors[i].id) dblm_cursor_clear(rt, i);
    /* VM/task teardown aborts every still-open transaction before releasing DB
     * handles. This also covers panic and cooperative task cancellation. */
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) {
        if (rt->transactions[i].id) {
            if (rt->transactions[i].txn)
                mdb_txn_abort((MDB_txn *)rt->transactions[i].txn);
            dblm_tx_clear(rt, i);
        }
    }
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i) {
        if (rt->entries[i].id) {
            int global_index = rt->entries[i].global_index;
            memset(&rt->entries[i], 0, sizeof rt->entries[i]);
            rt->entries[i].global_index = -1;
            dblm_release_global_ref(global_index);
        }
    }
    memset(rt, 0, sizeof *rt);
}

int flat_dblm_open(FlatDblmRuntime *rt, const char *path, uint32_t *out_id,
                   char *err, size_t err_sz, int *out_lmdb_code) {
    char canonical[FLAT_DBLM_PATH_MAX];
    int local_slot = -1, global_index = -1, free_global, i, rc = 0, reserved = 0;
    uint32_t id;
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0, catalog_dbi = 0, opened_index_dbis[FLAT_DBLM_MAX_INDEXES];
    char opened_index_names[FLAT_DBLM_MAX_INDEXES][FLAT_DBLM_INDEX_NAME_MAX + 1];
    unsigned opened_index_count = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !path || !path[0] || !out_id || strcmp(path, ":memory:") == 0 || strcmp(path, "-") == 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i)
        if (!rt->entries[i].id) { local_slot = i; break; }
    if (local_slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.open.capacity"); return -1; }
    if (dblm_ensure_directory(path) != 0 || dblm_canonical_path(path, canonical, sizeof canonical) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }

    /* Reserve one registry slot under the mutex, but never perform LMDB I/O
     * while holding it. Waiters for this path reuse the published environment. */
    for (;;) {
        free_global = -1; global_index = -1;
        dblm_lock();
        for (i = 0; i < FLAT_DBLM_GLOBAL_ENVS; ++i) {
            FlatDblmGlobalEnv *g = &flat_dblm_global_envs[i];
            if (g->state == 0) { if (free_global < 0) free_global = i; }
            else if (strcmp(g->path, canonical) == 0) {
                global_index = i;
                if (g->state == 2) {
                    g->refs++;
                    dblm_unlock();
                    goto opened;
                }
                /* Opening/closing same path: wait until it is published or released. */
                (void)flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
                dblm_unlock();
                break;
            }
        }
        if (global_index >= 0) continue;
        if (free_global < 0) {
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.open.global_capacity");
            return -1;
        }
        global_index = free_global;
        memset(&flat_dblm_global_envs[global_index], 0, sizeof flat_dblm_global_envs[global_index]);
        flat_dblm_global_envs[global_index].state = 1;
        snprintf(flat_dblm_global_envs[global_index].path, sizeof flat_dblm_global_envs[global_index].path, "%s", canonical);
        reserved = 1;
        dblm_unlock();
        break;
    }

    rc = mdb_env_create(&env);
    if (rc == 0) rc = mdb_env_set_maxreaders(env, 256);
    if (rc == 0) rc = mdb_env_set_maxdbs(env, 64);
    if (rc == 0) rc = mdb_env_open(env, canonical, 0, 0664);
    if (rc == 0) rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc == 0) rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_CATALOG_DBI_NAME, MDB_CREATE, &catalog_dbi);
    if (rc == 0) {
        MDB_cursor *ic = NULL; MDB_val ik, iv;
        rc = mdb_cursor_open(txn, catalog_dbi, &ic);
        if (rc == 0) rc = mdb_cursor_get(ic, &ik, &iv, MDB_FIRST);
        while (rc == 0) {
            if (iv.mv_size >= 3 && ((unsigned char *)iv.mv_data)[0] == 2 && ((unsigned char *)iv.mv_data)[2] == 1) {
                char iname[FLAT_DBLM_INDEX_NAME_MAX + 1];
                char dbname[FLAT_DBLM_INDEX_DBI_PREFIX_LEN + FLAT_DBLM_INDEX_NAME_MAX + 1];
                MDB_dbi idbi; size_t path_len;
                if (ik.mv_size == 0 || ik.mv_size > FLAT_DBLM_INDEX_NAME_MAX ||
                    opened_index_count >= FLAT_DBLM_MAX_INDEXES || iv.mv_size < 4) { rc = MDB_BAD_VALSIZE; break; }
                memcpy(iname, ik.mv_data, ik.mv_size); iname[ik.mv_size] = 0;
                path_len = iv.mv_size - 3;
                if (!dblm_index_name_valid(iname, ik.mv_size) || path_len > FLAT_DBLM_INDEX_PATH_MAX ||
                    !dblm_index_path_valid((const char *)iv.mv_data + 3, path_len)) { rc = MDB_BAD_VALSIZE; break; }
                snprintf(dbname, sizeof(dbname), "%s%s", FLAT_DBLM_INDEX_DBI_PREFIX, iname);
                rc = mdb_dbi_open(txn, dbname, 0, &idbi);
                if (rc != 0) break;
                snprintf(opened_index_names[opened_index_count], sizeof(opened_index_names[opened_index_count]), "%s", iname);
                opened_index_dbis[opened_index_count++] = idbi;
            }
            if (rc == 0) rc = mdb_cursor_get(ic, &ik, &iv, MDB_NEXT);
        }
        if (ic) mdb_cursor_close(ic);
        if (rc == MDB_NOTFOUND) rc = 0;
    }
    if (rc == 0) { rc = mdb_txn_commit(txn); txn = NULL; }
    if (rc != 0) {
        if (txn) mdb_txn_abort(txn);
        if (env) mdb_env_close(env);
        if (reserved) {
            dblm_lock();
            if (flat_dblm_global_envs[global_index].state == 1)
                memset(&flat_dblm_global_envs[global_index], 0, sizeof flat_dblm_global_envs[global_index]);
            (void)flat_cond_broadcast(&flat_dblm_global_cond);
            dblm_unlock();
        }
        dblm_error(err, err_sz, "open", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    dblm_lock();
    {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        g->env = env; g->dbi = dbi; g->catalog_dbi = catalog_dbi;
        g->index_count = opened_index_count;
        for (i = 0; i < (int)opened_index_count; ++i) {
            g->index_dbis[i] = opened_index_dbis[i];
            snprintf(g->index_names[i], sizeof(g->index_names[i]), "%s", opened_index_names[i]);
        }
        g->refs = 1; g->state = 2;
        (void)flat_cond_broadcast(&flat_dblm_global_cond);
    }
    dblm_unlock();
opened:
    id = rt->next_id++;
    if (!id || (id & (FLAT_DBLM_TX_HANDLE_BIT | FLAT_DBLM_CURSOR_HANDLE_BIT))) {
        rt->next_id = 1; id = rt->next_id++;
    }
    rt->entries[local_slot].id = id;
    rt->entries[local_slot].global_index = global_index;
    *out_id = id;
    return 0;
}

static int dblm_is_catalog_key(const void *key, size_t key_len) {
    static const char reserved[] = FLAT_DBLM_CATALOG_DBI_NAME;
    const char *s = (const char *)key;
    if (!key) return 0;
    if ((key_len == sizeof(reserved) - 1 ||
         (key_len == sizeof(reserved) && s[sizeof(reserved) - 1] == '\0')) &&
        memcmp(key, reserved, sizeof(reserved) - 1) == 0) return 1;
    /* All internal named DBIs use this namespace; their LMDB descriptors are
     * stored in the primary DBI and must remain invisible to public KV APIs. */
    if (key_len >= FLAT_DBLM_INDEX_DBI_PREFIX_LEN &&
        memcmp(key, FLAT_DBLM_INDEX_DBI_PREFIX, FLAT_DBLM_INDEX_DBI_PREFIX_LEN) == 0)
        return 1;
    return 0;
}

static int dblm_validate_key(MDB_env *env, const void *key, size_t key_len,
                             MDB_val *out, char *err, size_t err_sz) {
    int max_key;
    if (!env || (!key && key_len) || key_len == 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.invalid");
        return -1;
    }
    if (dblm_is_catalog_key(key, key_len)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.reserved");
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

/* Resolve either a database handle (implicit transaction) or an explicit
 * transaction handle. Explicit transactions are always task/thread-affine. */
static int dblm_resolve(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                        int write, FlatDblmGlobalEnv **out_global,
                        MDB_txn **out_txn, int *out_explicit,
                        char *err, size_t err_sz) {
    if (id & FLAT_DBLM_TX_HANDLE_BIT) {
        FlatDblmTransaction *tx = dblm_transaction_for(rt, id, task_id, err, err_sz);
        FlatDblmGlobalEnv *global;
        if (!tx) return -1;
        if (write && tx->readonly) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.tx.read_only");
            return -1;
        }
        global = dblm_global_at(tx->global_index);
        if (!global) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.tx.closed");
            return -1;
        }
        *out_global = global;
        *out_txn = (MDB_txn *)tx->txn;
        *out_explicit = 1;
        return 0;
    }
    *out_global = dblm_global_for(rt, id);
    *out_txn = NULL;
    *out_explicit = 0;
    if (!*out_global) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid");
        return -1;
    }
    return 0;
}

static int dblm_index_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                   FlatDblmTransaction *tx_owner,
                                   const void *primary_key, size_t primary_len,
                                   const void *old_value, size_t old_len,
                                   const void *new_value, size_t new_len);

int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v, old;
    int explicit_txn = 0, rc, have_old = 0;
    FlatDblmTransaction *tx_owner = NULL;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        (!value && value_len) || dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (explicit_txn) {
        tx_owner = dblm_transaction_for(rt, id, task_id, err, err_sz);
        if (!tx_owner) return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_get(txn, global->dbi, &k, &old);
    if (rc == 0) have_old = 1;
    else if (rc != MDB_NOTFOUND) goto fail_txn;
    rc = dblm_index_update_record(txn, global, tx_owner, key, key_len,
                                  have_old ? old.mv_data : NULL, have_old ? old.mv_size : 0,
                                  value, value_len);
    if (rc != 0) goto fail_txn;
    v.mv_size = value_len; v.mv_data = (void *)value;
    rc = mdb_put(txn, global->dbi, &k, &v, 0);
    if (rc != 0) goto fail_txn;
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    return 0;
fail_txn:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
fail:
    dblm_error(err, err_sz, "set", rc);
    if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_get(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, FlatValue *out, FlatStringPool *pool,
                  int *out_found, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!out || !out_found ||
        dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_get(txn, global->dbi, &k, &v);
    if (rc == MDB_NOTFOUND) {
        if (!explicit_txn) mdb_txn_abort(txn);
        return flat_value_set_null(out);
    }
    if (rc != 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        goto fail;
    }
    if (v.mv_size <= FLAT_INLINE_STR_MAX) {
        if (flat_value_set_str_inline(out, (const char *)v.mv_data, v.mv_size) != 0) {
            if (!explicit_txn) mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.get.value");
            return -1;
        }
    } else {
        uint32_t ref;
        if (!pool || flat_pool_alloc_copy(pool, v.mv_data, v.mv_size, &ref) != 0) {
            if (!explicit_txn) mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.memory");
            return -1;
        }
        if (flat_value_set_str_ref(out, ref) != 0) {
            if (!explicit_txn) mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.memory");
            return -1;
        }
    }
    *out_found = 1;
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    dblm_error(err, err_sz, "get", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_del(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, int *out_deleted,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, old;
    int explicit_txn = 0, rc;
    FlatDblmTransaction *tx_owner = NULL;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_deleted) *out_deleted = 0;
    if (!out_deleted || dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (explicit_txn) {
        tx_owner = dblm_transaction_for(rt, id, task_id, err, err_sz);
        if (!tx_owner) return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_get(txn, global->dbi, &k, &old);
    if (rc == MDB_NOTFOUND) { if (!explicit_txn) mdb_txn_abort(txn); return 0; }
    if (rc != 0) goto fail_txn;
    rc = dblm_index_update_record(txn, global, tx_owner, key, key_len, old.mv_data, old.mv_size, NULL, 0);
    if (rc != 0) goto fail_txn;
    rc = mdb_del(txn, global->dbi, &k, NULL);
    if (rc != 0) goto fail_txn;
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    *out_deleted = 1;
    return 0;
fail_txn:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
fail:
    dblm_error(err, err_sz, "del", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_has(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, int *out_found,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!out_found || dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_get(txn, global->dbi, &k, &v);
    if (!explicit_txn) mdb_txn_abort(txn);
    if (rc == MDB_NOTFOUND) return 0;
    if (rc != 0) goto fail;
    *out_found = 1;
    return 0;
fail:
    dblm_error(err, err_sz, "has", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_sync(FlatDblmRuntime *rt, uint32_t id,
                   char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global) { if (err && err_sz) snprintf(err, err_sz, "dblm.sync.handle"); return -1; }
    rc = mdb_env_sync(global->env, 1);
    if (rc != 0) {
        dblm_error(err, err_sz, "sync", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

int flat_dblm_count(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id, uint64_t *out_count,
                    char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_stat stat;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!out_count || dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.count.handle");
        return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_stat(txn, global->dbi, &stat);
    if (rc != 0) { if (!explicit_txn) mdb_txn_abort(txn); goto fail; }
    /* Internal named-DBI descriptors are stored in the primary DBI. Count
     * the catalog descriptor plus READY index descriptors from this exact
     * MVCC snapshot; the catalog is bounded to FLAT_DBLM_MAX_INDEXES. */
    {
        MDB_cursor *cursor = NULL;
        MDB_val name, defv;
        uint64_t internal = 1; /* catalog DBI descriptor */
        unsigned catalog_entries = 0;
        rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
        if (rc == 0) rc = mdb_cursor_get(cursor, &name, &defv, MDB_FIRST);
        while (rc == 0) {
            const unsigned char *record = (const unsigned char *)defv.mv_data;
            if (++catalog_entries > FLAT_DBLM_MAX_INDEXES ||
                name.mv_size == 0 || name.mv_size > FLAT_DBLM_INDEX_NAME_MAX ||
                !dblm_index_name_valid((const char *)name.mv_data, name.mv_size) ||
                defv.mv_size < 3 || (record[0] != 1 && record[0] != 2) ||
                record[1] > 1 || (record[0] == 2 && record[2] > 1)) {
                rc = MDB_BAD_VALSIZE;
                break;
            }
            if (record[0] == 2 && record[2] == 1) {
                size_t path_len = defv.mv_size - 3;
                if (!dblm_index_path_valid((const char *)record + 3, path_len)) {
                    rc = MDB_BAD_VALSIZE;
                    break;
                }
                internal++;
            }
            rc = mdb_cursor_get(cursor, &name, &defv, MDB_NEXT);
        }
        if (cursor) mdb_cursor_close(cursor);
        if (rc == MDB_NOTFOUND) rc = 0;
        if (rc != 0) { if (!explicit_txn) mdb_txn_abort(txn); goto fail; }
        *out_count = stat.ms_entries >= internal ? (uint64_t)stat.ms_entries - internal : 0;
    }
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    dblm_error(err, err_sz, "count", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

static int dblm_bytes_compare(const void *a, size_t an, const void *b, size_t bn) {
    size_t n = an < bn ? an : bn;
    int c = n ? memcmp(a, b, n) : 0;
    if (c) return c;
    return an < bn ? -1 : an > bn ? 1 : 0;
}


static int dblm_index_name_valid(const char *name, size_t len) {
    size_t i;
    if (!name || !len || len > FLAT_DBLM_INDEX_NAME_MAX) return 0;
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

static int dblm_index_path_valid(const char *path, size_t len) {
    size_t i, seg = 0;
    if (!path || !len || len > FLAT_DBLM_INDEX_PATH_MAX || path[0] == '.' || path[len-1] == '.') return 0;
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)path[i];
        if (c == '.') { if (!seg) return 0; seg = 0; continue; }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
        if (++seg > FLAT_OBJ_KEY_MAX) return 0;
    }
    return seg != 0;
}

static int dblm_index_schema_begin(FlatDblmGlobalEnv *global, MDB_txn **txn,
                                   char *err, size_t err_sz, int *out_lmdb_code,
                                   const char *op) {
    int rc;
    if (!global || !global->env) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.handle"); return -1; }
    dblm_lock();
    if (global->writer_active && dblm_same_thread(global->writer_thread, dblm_current_thread())) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.write_active");
        return -1;
    }
    dblm_unlock();
    rc = mdb_txn_begin(global->env, NULL, 0, txn);
    if (rc != 0) {
        dblm_error(err, err_sz, op, rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

static int dblm_index_dbi_name(const char *name, char *out, size_t out_sz) {
    int n = snprintf(out, out_sz, "%s%s", FLAT_DBLM_INDEX_DBI_PREFIX, name);
    return n > 0 && (size_t)n < out_sz ? 0 : -1;
}

typedef struct DblmExtractedKeys {
    unsigned char **keys;
    size_t *lens;
    size_t count;
} DblmExtractedKeys;

static void dblm_index_keys_free(DblmExtractedKeys *set) {
    size_t i;
    if (!set) return;
    for (i = 0; i < set->count; ++i) free(set->keys[i]);
    free(set->keys); free(set->lens); memset(set, 0, sizeof(*set));
}

static int dblm_index_encode_scalar(FlatStringPool *pool, const FlatValue *value,
                                    unsigned char **out, size_t *out_len) {
    unsigned char *encoded = NULL;
    *out = NULL; *out_len = 0;
    if (value->tag == VAL_STR_INLINE || value->tag == VAL_STR_REF) {
        const void *bytes; size_t len;
        if (value->tag == VAL_STR_INLINE) { bytes = value->u.ins.bytes; len = value->u.ins.len; }
        else bytes = flat_pool_read(pool, value->u.ref_id, &len);
        if (!bytes || len > SIZE_MAX - 1) return 0;
        encoded = (unsigned char *)malloc(len + 1);
        if (!encoded) return -1;
        encoded[0] = 1; if (len) memcpy(encoded + 1, bytes, len); *out_len = len + 1;
    } else if (value->tag == VAL_BOOL) {
        encoded = (unsigned char *)malloc(2); if (!encoded) return -1;
        encoded[0] = 3; encoded[1] = value->u.boolean ? 1 : 0; *out_len = 2;
    } else if (value->tag == VAL_NUMBER) {
        double d = flat_number_as_f64(value); uint64_t bits; int i;
        if (d != d) return 0;
        if (d == 0.0) d = 0.0;
        memcpy(&bits, &d, sizeof(bits));
        encoded = (unsigned char *)malloc(9); if (!encoded) return -1;
        encoded[0] = 2;
        for (i = 0; i < 8; ++i) encoded[i + 1] = (unsigned char)(bits >> (56 - i * 8));
        *out_len = 9;
    } else return 0;
    *out = encoded; return 1;
}

static int dblm_index_keys_add(DblmExtractedKeys *set, unsigned char *key, size_t len) {
    size_t i; unsigned char **keys; size_t *lens;
    for (i = 0; i < set->count; ++i) {
        if (set->lens[i] == len && memcmp(set->keys[i], key, len) == 0) { free(key); return 0; }
    }
    keys = (unsigned char **)realloc(set->keys, (set->count + 1) * sizeof(*keys));
    if (!keys) { free(key); return -1; }
    set->keys = keys;
    lens = (size_t *)realloc(set->lens, (set->count + 1) * sizeof(*lens));
    if (!lens) { free(key); return -1; }
    set->lens = lens; set->keys[set->count] = key; set->lens[set->count] = len; set->count++;
    return 0;
}

/* Extracts one posting for a scalar or one posting per distinct scalar list
 * element. Unsupported values are ignored; a resolved list may be empty. */
static int dblm_index_extract(const FlatDblmIndexDef *def, const void *json, size_t json_len,
                              DblmExtractedKeys *out) {
    FlatStringPool *pool = NULL; FlatCollectionPool *coll = NULL;
    FlatValue value; char *source = NULL, path[FLAT_DBLM_INDEX_PATH_MAX + 1], *part, *save = NULL;
    int rc = 0;
    memset(out, 0, sizeof(*out));
    if (!json || !json_len || json_len == SIZE_MAX || memchr(json, 0, json_len)) return 0;
    source = (char *)malloc(json_len + 1); if (!source) return -1;
    memcpy(source, json, json_len); source[json_len] = 0;
    pool = flat_pool_create(); coll = flat_coll_create();
    if (!pool || !coll) { rc = -1; goto done; }
    if (flat_json_parse(source, &value, pool, coll) != 0 || value.tag != VAL_OBJECT) goto done;
    snprintf(path, sizeof(path), "%s", def->path);
    part = strtok_r(path, ".", &save);
    while (part) {
        FlatValue next;
        if (value.tag != VAL_OBJECT || flat_obj_get(coll, value.u.coll_id, part, &next) != 0) goto done;
        value = next; part = strtok_r(NULL, ".", &save);
    }
    if (value.tag == VAL_LIST) {
        int len = 0, i;
        if (flat_list_len(coll, value.u.coll_id, &len) != 0 || len < 0) goto done;
        for (i = 0; i < len; ++i) {
            FlatValue item; unsigned char *key = NULL; size_t key_len = 0;
            int er;
            if (flat_list_get(coll, value.u.coll_id, (uint32_t)i, &item) != 0) continue;
            er = dblm_index_encode_scalar(pool, &item, &key, &key_len);
            if (er < 0 || (er > 0 && dblm_index_keys_add(out, key, key_len) != 0)) { rc = -1; goto done; }
        }
        rc = 1;
    } else {
        unsigned char *key = NULL; size_t key_len = 0;
        int er = dblm_index_encode_scalar(pool, &value, &key, &key_len);
        if (er < 0) rc = -1;
        else if (er > 0) { if (dblm_index_keys_add(out, key, key_len) != 0) rc = -1; else rc = 1; }
    }
done:
    free(source); if (coll) flat_coll_destroy(coll); if (pool) flat_pool_destroy(pool);
    if (rc < 0) dblm_index_keys_free(out);
    return rc;
}

static int dblm_index_insert(MDB_txn *txn, MDB_dbi dbi, int unique,
                             const void *index_key, size_t index_len,
                             const void *primary_key, size_t primary_len) {
    MDB_val k, v; int rc;
    k.mv_data = (void *)index_key; k.mv_size = index_len;
    v.mv_data = (void *)primary_key; v.mv_size = primary_len;
    rc = mdb_put(txn, dbi, &k, &v, unique ? MDB_NOOVERWRITE : MDB_NODUPDATA);
    return rc;
}

static int dblm_index_remove(MDB_txn *txn, MDB_dbi dbi, int unique,
                             const void *index_key, size_t index_len,
                             const void *primary_key, size_t primary_len) {
    MDB_val k, v; int rc;
    k.mv_data = (void *)index_key; k.mv_size = index_len;
    if (unique) {
        rc = mdb_get(txn, dbi, &k, &v);
        if (rc == MDB_NOTFOUND) return 0;
        if (rc != 0) return rc;
        if (v.mv_size != primary_len || memcmp(v.mv_data, primary_key, primary_len) != 0) return 0;
        return mdb_del(txn, dbi, &k, NULL);
    }
    v.mv_data = (void *)primary_key; v.mv_size = primary_len;
    rc = mdb_del(txn, dbi, &k, &v);
    return rc == MDB_NOTFOUND ? 0 : rc;
}

static int dblm_index_defs_txn(FlatDblmGlobalEnv *global, MDB_txn *txn,
                               FlatDblmTransaction *tx_owner,
                               FlatDblmIndexDef *defs, size_t *count) {
    MDB_cursor *cursor = NULL; MDB_val k, v; int rc; size_t n = 0;
    if (tx_owner && tx_owner->index_defs_cached) {
        *count = tx_owner->index_def_count;
        if (*count) memcpy(defs, tx_owner->index_defs, *count * sizeof(*defs));
        return 0;
    }
    rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        size_t off, plen;
        if (n >= FLAT_DBLM_MAX_INDEXES || k.mv_size == 0 || k.mv_size > FLAT_DBLM_INDEX_NAME_MAX || v.mv_size < 3) { rc = MDB_BAD_VALSIZE; break; }
        off = ((unsigned char *)v.mv_data)[0] == 2 ? 3 : 2;
        if ((((unsigned char *)v.mv_data)[0] != 1 && ((unsigned char *)v.mv_data)[0] != 2) ||
            ((unsigned char *)v.mv_data)[1] > 1 || v.mv_size < off ||
            (off == 3 && ((unsigned char *)v.mv_data)[2] > 1)) { rc = MDB_BAD_VALSIZE; break; }
        plen = v.mv_size - off;
        if (plen > FLAT_DBLM_INDEX_PATH_MAX) { rc = MDB_BAD_VALSIZE; break; }
        memcpy(defs[n].name, k.mv_data, k.mv_size); defs[n].name[k.mv_size] = 0;
        memcpy(defs[n].path, (unsigned char *)v.mv_data + off, plen); defs[n].path[plen] = 0;
        defs[n].unique = ((unsigned char *)v.mv_data)[1] != 0;
        defs[n].ready = off == 3 && ((unsigned char *)v.mv_data)[2] != 0;
        if (!dblm_index_name_valid(defs[n].name, k.mv_size) || !dblm_index_path_valid(defs[n].path, plen)) { rc = MDB_BAD_VALSIZE; break; }
        n++; rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    if (cursor) mdb_cursor_close(cursor);
    if (rc == MDB_NOTFOUND) {
        *count = n;
        if (tx_owner) {
            if (n) {
                tx_owner->index_defs = (FlatDblmIndexDef *)malloc(n * sizeof(*tx_owner->index_defs));
                if (!tx_owner->index_defs) return ENOMEM;
                memcpy(tx_owner->index_defs, defs, n * sizeof(*defs));
            }
            tx_owner->index_def_count = n;
            tx_owner->index_defs_cached = 1;
        }
        return 0;
    }
    return rc;
}

static int dblm_index_open_ready(FlatDblmGlobalEnv *global, FlatDblmIndexDef *defs,
                                 size_t count, MDB_dbi *dbis) {
    size_t i; int rc;
    for (i = 0; i < count; ++i) {
        if (!defs[i].ready) { dbis[i] = 0; continue; }
        rc = dblm_index_cache_get(global, defs[i].name, &dbis[i]);
        if (rc != 0) return MDB_BAD_DBI;
    }
    return 0;
}

static int dblm_index_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                   FlatDblmTransaction *tx_owner,
                                   const void *primary_key, size_t primary_len,
                                   const void *old_value, size_t old_len,
                                   const void *new_value, size_t new_len) {
    FlatDblmIndexDef defs[FLAT_DBLM_MAX_INDEXES]; MDB_dbi dbis[FLAT_DBLM_MAX_INDEXES];
    DblmExtractedKeys old_sets[FLAT_DBLM_MAX_INDEXES] = {0};
    DblmExtractedKeys new_sets[FLAT_DBLM_MAX_INDEXES] = {0};
    size_t count = 0, i, j; int rc = dblm_index_defs_txn(global, txn, tx_owner, defs, &count);
    if (rc != 0) return rc;
    rc = dblm_index_open_ready(global, defs, count, dbis); if (rc != 0) return rc;
    for (i = 0; i < count; ++i) if (defs[i].ready) {
        if (old_value && dblm_index_extract(&defs[i], old_value, old_len, &old_sets[i]) < 0) { rc = ENOMEM; goto done; }
        if (new_value && dblm_index_extract(&defs[i], new_value, new_len, &new_sets[i]) < 0) { rc = ENOMEM; goto done; }
        if (defs[i].unique) for (j = 0; j < new_sets[i].count; ++j) {
            MDB_val k, existing; k.mv_data = new_sets[i].keys[j]; k.mv_size = new_sets[i].lens[j];
            rc = mdb_get(txn, dbis[i], &k, &existing);
            if (rc == 0) {
                if (existing.mv_size != primary_len || memcmp(existing.mv_data, primary_key, primary_len) != 0) { rc = MDB_KEYEXIST; goto done; }
                rc = 0;
            } else if (rc == MDB_NOTFOUND) rc = 0; else goto done;
        }
    }
    for (i = 0; i < count; ++i) if (defs[i].ready)
        for (j = 0; j < old_sets[i].count; ++j) {
            rc = dblm_index_remove(txn, dbis[i], defs[i].unique, old_sets[i].keys[j], old_sets[i].lens[j], primary_key, primary_len);
            if (rc != 0) goto done;
        }
    for (i = 0; i < count; ++i) if (defs[i].ready)
        for (j = 0; j < new_sets[i].count; ++j) {
            rc = dblm_index_insert(txn, dbis[i], defs[i].unique, new_sets[i].keys[j], new_sets[i].lens[j], primary_key, primary_len);
            if (rc != 0) goto done;
        }
    rc = 0;
done:
    for (i = 0; i < FLAT_DBLM_MAX_INDEXES; ++i) { dblm_index_keys_free(&old_sets[i]); dblm_index_keys_free(&new_sets[i]); }
    return rc;
}

static int dblm_index_build_internal(FlatDblmRuntime *rt, uint32_t id,
                          const char *name, size_t name_len,
                          int rebuild, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_cursor *cursor = NULL; MDB_dbi index_dbi = 0;
    MDB_val k, v, catalog_value; char dbname[FLAT_DBLM_INDEX_DBI_PREFIX_LEN + FLAT_DBLM_INDEX_NAME_MAX + 1];
    FlatDblmIndexDef def; int rc; unsigned int dbi_flags = 0; unsigned char *record = NULL;
    const char *op = rebuild ? "index.rebuild" : "index.build";
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.name"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, op) != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &catalog_value);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found"); return -1; }
    if (rc != 0) goto fail;
    memset(&def, 0, sizeof(def)); memcpy(def.name, name, name_len); def.name[name_len] = 0;
    if (catalog_value.mv_size < 3 ||
        (((unsigned char *)catalog_value.mv_data)[0] != 1 && ((unsigned char *)catalog_value.mv_data)[0] != 2) ||
        ((unsigned char *)catalog_value.mv_data)[1] > 1 ||
        (((unsigned char *)catalog_value.mv_data)[0] == 2 && ((unsigned char *)catalog_value.mv_data)[2] > 1)) {
        rc = MDB_BAD_VALSIZE; goto fail;
    }
    def.unique = ((unsigned char *)catalog_value.mv_data)[1] != 0;
    def.ready = ((unsigned char *)catalog_value.mv_data)[0] == 2 &&
                ((unsigned char *)catalog_value.mv_data)[2] != 0;
    if (def.ready && !rebuild) { mdb_txn_abort(txn); return 0; }
    if (rebuild && !def.ready) {
        mdb_txn_abort(txn);
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        return -1;
    }
    {
        size_t off = ((unsigned char *)catalog_value.mv_data)[0] == 2 ? 3 : 2;
        size_t plen = catalog_value.mv_size - off;
        if (plen > FLAT_DBLM_INDEX_PATH_MAX) { rc = MDB_BAD_VALSIZE; goto fail; }
        memcpy(def.path, (unsigned char *)catalog_value.mv_data + off, plen); def.path[plen] = 0;
        if (!dblm_index_path_valid(def.path, plen)) { rc = MDB_BAD_VALSIZE; goto fail; }
    }
    if (dblm_index_dbi_name(name, dbname, sizeof(dbname)) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    if (def.ready) {
        if (dblm_index_cache_get(global, name, &index_dbi) != 0) {
            rc = mdb_dbi_open(txn, dbname, 0, &index_dbi);
            if (rc != 0) goto fail;
        }
        rc = mdb_dbi_flags(txn, index_dbi, &dbi_flags);
        if (rc != 0) goto fail;
        if (((dbi_flags & MDB_DUPSORT) != 0) == (def.unique != 0)) {
            rc = MDB_INCOMPATIBLE;
            goto fail;
        }
        /* Empty and repopulate the existing DBI in this same write
         * transaction. Readers on older snapshots keep the old contents;
         * abort restores them if any part of the rebuild fails. */
        rc = mdb_drop(txn, index_dbi, 0);
        if (rc != 0) goto fail;
    } else {
        rc = mdb_dbi_open(txn, dbname, MDB_CREATE | (def.unique ? 0 : MDB_DUPSORT), &index_dbi);
        if (rc != 0) goto fail;
    }
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        if (!dblm_is_catalog_key(k.mv_data, k.mv_size)) {
            DblmExtractedKeys extracted; size_t ei;
            int er = dblm_index_extract(&def, v.mv_data, v.mv_size, &extracted);
            if (er < 0) { rc = ENOMEM; dblm_index_keys_free(&extracted); break; }
            for (ei = 0; ei < extracted.count; ++ei) {
                MDB_val ik, iv; ik.mv_data = extracted.keys[ei]; ik.mv_size = extracted.lens[ei]; iv = k;
                rc = mdb_put(txn, index_dbi, &ik, &iv, def.unique ? MDB_NOOVERWRITE : MDB_NODUPDATA);
                if (rc != 0) break;
            }
            dblm_index_keys_free(&extracted);
            if (rc != 0) break;
        }
        rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
    if (rc != MDB_NOTFOUND && rc != 0) goto fail;
    record = (unsigned char *)malloc(strlen(def.path) + 3);
    if (!record) { rc = ENOMEM; goto fail; }
    record[0] = 2; record[1] = (unsigned char)def.unique; record[2] = 1;
    memcpy(record + 3, def.path, strlen(def.path));
    catalog_value.mv_data = record; catalog_value.mv_size = strlen(def.path) + 3;
    { MDB_val ck; ck.mv_data = (void *)name; ck.mv_size = name_len;
      rc = mdb_put(txn, global->catalog_dbi, &ck, &catalog_value, 0); }
    free(record); record = NULL;
    if (rc != 0) goto fail;
    dblm_lock();
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc == 0) dblm_index_cache_add(global, name, index_dbi);
    dblm_unlock();
    if (rc != 0) goto fail;
    return 0;
fail:
    free(record);
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, op, rc);
    if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}


int flat_dblm_index_build(FlatDblmRuntime *rt, uint32_t id,
                          const char *name, size_t name_len,
                          char *err, size_t err_sz, int *out_lmdb_code) {
    return dblm_index_build_internal(rt, id, name, name_len, 0, err, err_sz, out_lmdb_code);
}

int flat_dblm_index_rebuild(FlatDblmRuntime *rt, uint32_t id,
                            const char *name, size_t name_len,
                            char *err, size_t err_sz, int *out_lmdb_code) {
    return dblm_index_build_internal(rt, id, name, name_len, 1, err, err_sz, out_lmdb_code);
}

int flat_dblm_index_define(FlatDblmRuntime *rt, uint32_t id,
                           const char *name, size_t name_len,
                           const char *path, size_t path_len, int unique,
                           char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_val k, v; unsigned char *record; int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !dblm_index_name_valid(name, name_len) ||
        !dblm_index_path_valid(path, path_len) || (unique != 0 && unique != 1)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.definition");
        return -1;
    }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "index.define") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &v);
    if (rc == 0) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.index.exists"); return -1; }
    if (rc != MDB_NOTFOUND) { mdb_txn_abort(txn); dblm_error(err, err_sz, "index.define", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
    {
        MDB_stat stat;
        rc = mdb_stat(txn, global->catalog_dbi, &stat);
        if (rc != 0) { mdb_txn_abort(txn); dblm_error(err, err_sz, "index.define", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
        if (stat.ms_entries >= FLAT_DBLM_MAX_INDEXES) {
            mdb_txn_abort(txn);
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.capacity");
            return -1;
        }
    }
    record = (unsigned char *)malloc(path_len + 2);
    if (!record) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.memory"); return -1; }
    record[0] = 1; record[1] = (unsigned char)unique; memcpy(record + 2, path, path_len);
    v.mv_data = record; v.mv_size = path_len + 2;
    rc = mdb_put(txn, global->catalog_dbi, &k, &v, MDB_NOOVERWRITE);
    free(record);
    if (rc == 0) rc = mdb_txn_commit(txn); else mdb_txn_abort(txn);
    if (rc != 0) { dblm_error(err, err_sz, "index.define", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
    return 0;
}

int flat_dblm_index_drop(FlatDblmRuntime *rt, uint32_t id,
                         const char *name, size_t name_len, int *out_dropped,
                         char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_val k, v; MDB_dbi index_dbi = 0; int rc, dropped_index = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_dropped) *out_dropped = 0;
    if (!global || !out_dropped || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.name"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "index.drop") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &v);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); return 0; }
    if (rc != 0) goto fail;
    if (v.mv_size >= 3 && ((unsigned char *)v.mv_data)[0] == 2 && ((unsigned char *)v.mv_data)[2]) {
        if (dblm_index_cache_get(global, name, &index_dbi) != 0) { rc = MDB_BAD_DBI; goto fail; }
        rc = mdb_drop(txn, index_dbi, 1);
        if (rc != 0) goto fail;
        dropped_index = 1;
    }
    rc = mdb_del(txn, global->catalog_dbi, &k, NULL);
    if (rc == 0) {
        dblm_lock();
        rc = mdb_txn_commit(txn); txn = NULL;
        if (rc == 0 && index_dbi) dblm_index_cache_remove(global, name);
        dblm_unlock();
    } else { mdb_txn_abort(txn); txn = NULL; }
    if (rc != 0) goto fail;
    *out_dropped = 1;
    return 0;
fail:
    if (txn) mdb_txn_abort(txn);
    if (dropped_index) {
        MDB_txn *restore_txn = NULL; MDB_dbi restored = 0;
        char restore_name[FLAT_DBLM_INDEX_DBI_PREFIX_LEN + FLAT_DBLM_INDEX_NAME_MAX + 1];
        snprintf(restore_name, sizeof(restore_name), "%s%.*s", FLAT_DBLM_INDEX_DBI_PREFIX, (int)name_len, name);
        dblm_lock();
        dblm_index_cache_remove(global, name);
        if (mdb_txn_begin(global->env, NULL, 0, &restore_txn) == 0) {
            int rrc = mdb_dbi_open(restore_txn, restore_name, 0, &restored);
            if (rrc == 0) rrc = mdb_txn_commit(restore_txn); else mdb_txn_abort(restore_txn);
            if (rrc == 0) dblm_index_cache_add(global, name, restored);
        }
        dblm_unlock();
    }
    dblm_error(err, err_sz, "index.drop", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1;
}

int flat_dblm_index_list(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                         FlatDblmIndexDef *out, size_t capacity, size_t *out_count,
                         char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL; MDB_cursor *cursor = NULL; MDB_val k, v;
    int rc, explicit_txn = 0;
    size_t count = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!out || !out_count || dblm_resolve(rt, id, task_id, 0, &global, &txn,
                                           &explicit_txn, err, err_sz) != 0) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.index.list.args");
        return -1;
    }
    if (!explicit_txn) rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
    else rc = 0;
    if (rc == 0) rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        if (count >= capacity || k.mv_size == 0 || k.mv_size > FLAT_DBLM_INDEX_NAME_MAX ||
            v.mv_size < 3 || (((unsigned char *)v.mv_data)[0] != 1 && ((unsigned char *)v.mv_data)[0] != 2) ||
            ((unsigned char *)v.mv_data)[1] > 1 ||
            (((unsigned char *)v.mv_data)[0] == 2 && ((unsigned char *)v.mv_data)[2] > 1) ||
            v.mv_size - (((unsigned char *)v.mv_data)[0] == 2 ? 3 : 2) > FLAT_DBLM_INDEX_PATH_MAX) {
            if (err && err_sz) snprintf(err, err_sz, count >= capacity ? "dblm.index.capacity" : "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; break;
        }
        memcpy(out[count].name, k.mv_data, k.mv_size); out[count].name[k.mv_size] = '\0';
         { size_t off = ((unsigned char *)v.mv_data)[0] == 2 ? 3 : 2; size_t plen = v.mv_size - off;
            memcpy(out[count].path, (unsigned char *)v.mv_data + off, plen); out[count].path[plen] = '\0';
            out[count].ready = off == 3 ? ((unsigned char *)v.mv_data)[2] : 0;
            if (!dblm_index_name_valid(out[count].name, k.mv_size) || !dblm_index_path_valid(out[count].path, plen)) {
                if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
                rc = MDB_BAD_VALSIZE; break;
            }
        }
        out[count].unique = ((unsigned char *)v.mv_data)[1] ? 1 : 0;
        if (!dblm_index_name_valid(out[count].name, k.mv_size)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE;
            break;
        }
        count++;
        rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    if (cursor) mdb_cursor_close(cursor);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc != MDB_NOTFOUND) {
        if (rc != MDB_BAD_VALSIZE) { dblm_error(err, err_sz, "index.list", rc); if (out_lmdb_code) *out_lmdb_code = rc; }
        return -1;
    }
    *out_count = count;
    return 0;
}


int flat_dblm_index_check(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          const char *name, size_t name_len, FlatDblmIndexCheck *out,
                          char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *primary = NULL, *index = NULL;
    MDB_val ck, cv, pk, pv, ik, iv;
    MDB_dbi index_dbi = 0;
    char safe_name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    FlatDblmIndexDef def;
    int explicit_txn = 0, rc;
    unsigned int flags = 0;
    size_t path_off;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!out || !dblm_index_name_valid(name, name_len)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexCheck.args");
        return -1;
    }
    memcpy(safe_name, name, name_len); safe_name[name_len] = '\0';
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    ck.mv_data = (void *)name; ck.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &ck, &cv);
    if (rc == MDB_NOTFOUND) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found");
        goto fail_no_lmdb;
    }
    if (rc != 0) goto fail;
    if (cv.mv_size < 3 ||
        (((unsigned char *)cv.mv_data)[0] != 1 && ((unsigned char *)cv.mv_data)[0] != 2) ||
        ((unsigned char *)cv.mv_data)[1] > 1 ||
        (((unsigned char *)cv.mv_data)[0] == 2 && ((unsigned char *)cv.mv_data)[2] > 1)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE; goto fail;
    }
    path_off = ((unsigned char *)cv.mv_data)[0] == 2 ? 3 : 2;
    if (path_off != 3 || !((unsigned char *)cv.mv_data)[2]) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        goto fail_no_lmdb;
    }
    if (cv.mv_size - path_off > FLAT_DBLM_INDEX_PATH_MAX ||
        !dblm_index_path_valid((const char *)cv.mv_data + path_off, cv.mv_size - path_off)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE; goto fail;
    }
    memset(&def, 0, sizeof(def));
    memcpy(def.name, name, name_len); def.name[name_len] = '\0';
    memcpy(def.path, (const char *)cv.mv_data + path_off, cv.mv_size - path_off);
    def.path[cv.mv_size - path_off] = '\0';
    def.unique = ((unsigned char *)cv.mv_data)[1] != 0; def.ready = 1;
    if (dblm_index_cache_get(global, safe_name, &index_dbi) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing");
        goto fail_no_lmdb;
    }
    rc = mdb_dbi_flags(txn, index_dbi, &flags);
    if (rc != 0) goto fail;
    if (((flags & MDB_DUPSORT) != 0) == (def.unique != 0)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_flags");
        goto fail_no_lmdb;
    }
    rc = mdb_cursor_open(txn, global->dbi, &primary);
    if (rc != 0) goto fail;
    rc = mdb_cursor_open(txn, index_dbi, &index);
    if (rc != 0) goto fail;

    /* First pass: every primary record contributes one posting per distinct
     * supported scalar in its indexed value/list. */
    rc = mdb_cursor_get(primary, &pk, &pv, MDB_FIRST);
    while (rc == 0) {
        if (!dblm_is_catalog_key(pk.mv_data, pk.mv_size)) {
            DblmExtractedKeys extracted; size_t ei;
            out->checked_records++;
            if (dblm_index_extract(&def, pv.mv_data, pv.mv_size, &extracted) < 0) { rc = ENOMEM; goto fail; }
            for (ei = 0; ei < extracted.count; ++ei) {
                int found = 0, irc;
                out->expected_entries++;
                ik.mv_data = extracted.keys[ei]; ik.mv_size = extracted.lens[ei];
                irc = mdb_cursor_get(index, &ik, &iv, MDB_SET);
                if (irc == 0) {
                    if (def.unique) found = iv.mv_size == pk.mv_size && memcmp(iv.mv_data, pk.mv_data, pk.mv_size) == 0;
                    else do {
                        if (iv.mv_size == pk.mv_size && memcmp(iv.mv_data, pk.mv_data, pk.mv_size) == 0) { found = 1; break; }
                        irc = mdb_cursor_get(index, &ik, &iv, MDB_NEXT_DUP);
                    } while (irc == 0);
                    if (!def.unique && irc != MDB_NOTFOUND && irc != 0) { dblm_index_keys_free(&extracted); rc = irc; goto fail; }
                } else if (irc != MDB_NOTFOUND) { dblm_index_keys_free(&extracted); rc = irc; goto fail; }
                if (!found) out->missing_entries++;
            }
            dblm_index_keys_free(&extracted);
        }
        rc = mdb_cursor_get(primary, &pk, &pv, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;

    /* Second pass: each stored posting must be present in the record's
     * extracted set. */
    rc = mdb_cursor_get(index, &ik, &iv, MDB_FIRST);
    while (rc == 0) {
        MDB_val primary_value; DblmExtractedKeys expected; size_t ei; int found = 0;
        out->actual_entries++;
        primary_value.mv_data = NULL; primary_value.mv_size = 0;
        {
            int prc = mdb_get(txn, global->dbi, &iv, &primary_value);
            if (prc == MDB_NOTFOUND) out->orphan_entries++;
            else if (prc != 0) { rc = prc; goto fail; }
            else {
                if (dblm_index_extract(&def, primary_value.mv_data, primary_value.mv_size, &expected) < 0) { rc = ENOMEM; goto fail; }
                for (ei = 0; ei < expected.count; ++ei)
                    if (expected.lens[ei] == ik.mv_size && memcmp(expected.keys[ei], ik.mv_data, ik.mv_size) == 0) { found = 1; break; }
                if (!found) out->orphan_entries++;
                dblm_index_keys_free(&expected);
            }
        }
        rc = mdb_cursor_get(index, &ik, &iv, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(primary); primary = NULL;
    mdb_cursor_close(index); index = NULL;
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    if (primary) mdb_cursor_close(primary);
    if (index) mdb_cursor_close(index);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "index.check", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.indexCheck.failed");
    return -1;
fail_no_lmdb:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    return -1;
}


int flat_dblm_index_estimate(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                             const char *name, size_t name_len,
                             const char *expected_path, size_t expected_path_len,
                             const void *index_key, size_t index_key_len,
                             uint64_t *out_count, char *err, size_t err_sz,
                             int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val catalog_key, catalog_value, key, data;
    MDB_dbi index_dbi = 0;
    char safe_name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    size_t duplicate_count = 0;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!out_count || !dblm_index_name_valid(name, name_len) ||
        !index_key || !index_key_len) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexEstimate.args");
        return -1;
    }
    memcpy(safe_name, name, name_len);
    safe_name[name_len] = '\0';
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    catalog_key.mv_data = (void *)name;
    catalog_key.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &catalog_key, &catalog_value);
    if (rc == MDB_NOTFOUND) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found");
        goto fail_no_lmdb;
    }
    if (rc != 0) goto fail;
    if (catalog_value.mv_size < 3 ||
        (((unsigned char *)catalog_value.mv_data)[0] != 1 && ((unsigned char *)catalog_value.mv_data)[0] != 2) ||
        ((unsigned char *)catalog_value.mv_data)[1] > 1 ||
        (((unsigned char *)catalog_value.mv_data)[0] == 2 && ((unsigned char *)catalog_value.mv_data)[2] > 1)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE;
        goto fail;
    }
    {
        size_t path_off = ((unsigned char *)catalog_value.mv_data)[0] == 2 ? 3 : 2;
        size_t path_len = catalog_value.mv_size - path_off;
        if (!path_len || path_len > FLAT_DBLM_INDEX_PATH_MAX ||
            !dblm_index_path_valid((const char *)catalog_value.mv_data + path_off, path_len)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE;
            goto fail;
        }
        if (expected_path && (path_len != expected_path_len ||
            memcmp((const char *)catalog_value.mv_data + path_off, expected_path, path_len) != 0)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.path_changed");
            goto fail_no_lmdb;
        }
    }
    if (((unsigned char *)catalog_value.mv_data)[0] != 2 ||
        ((unsigned char *)catalog_value.mv_data)[2] != 1) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        goto fail_no_lmdb;
    }
    if (dblm_index_cache_get(global, safe_name, &index_dbi) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing");
        goto fail_no_lmdb;
    }
    rc = mdb_cursor_open(txn, index_dbi, &cursor);
    if (rc != 0) goto fail;
    key.mv_data = (void *)index_key;
    key.mv_size = index_key_len;
    rc = mdb_cursor_get(cursor, &key, &data, MDB_SET);
    if (rc == MDB_NOTFOUND) {
        rc = 0;
        duplicate_count = 0;
    } else if (rc != 0) goto fail;
    else {
        rc = mdb_cursor_count(cursor, &duplicate_count);
        if (rc != 0) goto fail;
    }
    mdb_cursor_close(cursor);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = (uint64_t)duplicate_count;
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "index.estimate", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (rc < 0 && err && err_sz && !err[0]) {
        snprintf(err, err_sz, "dblm.indexEstimate.failed");
    }
    return -1;
fail_no_lmdb:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    return -1;
}

int flat_dblm_index_lookup(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           const char *name, size_t name_len,
                           const char *expected_path, size_t expected_path_len,
                           const void *index_key, size_t index_key_len,
                           uint64_t limit, uint64_t offset,
                           FlatDblmIndexLookupCallback callback, void *user,
                           uint64_t *out_count, char *err, size_t err_sz,
                           int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val catalog_key, catalog_value, key, primary, primary_value;
    MDB_dbi index_dbi = 0;
    char safe_name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    int explicit_txn = 0, rc;
    uint64_t seen = 0, emitted = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!callback || !out_count || !dblm_index_name_valid(name, name_len) ||
        !index_key || !index_key_len) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.args");
        return -1;
    }
    memcpy(safe_name, name, name_len);
    safe_name[name_len] = '\0';
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    catalog_key.mv_data = (void *)name;
    catalog_key.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &catalog_key, &catalog_value);
    if (rc == MDB_NOTFOUND) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found");
        goto fail_no_lmdb;
    }
    if (rc != 0) goto fail;
    if (catalog_value.mv_size < 3 ||
        (((unsigned char *)catalog_value.mv_data)[0] != 1 && ((unsigned char *)catalog_value.mv_data)[0] != 2) ||
        ((unsigned char *)catalog_value.mv_data)[1] > 1 ||
        (((unsigned char *)catalog_value.mv_data)[0] == 2 && ((unsigned char *)catalog_value.mv_data)[2] > 1)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE;
        goto fail;
    }
    {
        size_t path_off = ((unsigned char *)catalog_value.mv_data)[0] == 2 ? 3 : 2;
        size_t path_len = catalog_value.mv_size - path_off;
        if (!path_len || path_len > FLAT_DBLM_INDEX_PATH_MAX ||
            !dblm_index_path_valid((const char *)catalog_value.mv_data + path_off, path_len)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE;
            goto fail;
        }
        if (expected_path && (path_len != expected_path_len ||
            memcmp((const char *)catalog_value.mv_data + path_off, expected_path, path_len) != 0)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.path_changed");
            goto fail_no_lmdb;
        }
    }
    if (((unsigned char *)catalog_value.mv_data)[0] != 2 || ((unsigned char *)catalog_value.mv_data)[2] != 1) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        goto fail_no_lmdb;
    }
    if (dblm_index_cache_get(global, safe_name, &index_dbi) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing");
        goto fail_no_lmdb;
    }
    if (limit == 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    rc = mdb_cursor_open(txn, index_dbi, &cursor);
    if (rc != 0) goto fail;
    key.mv_data = (void *)index_key;
    key.mv_size = index_key_len;
    rc = mdb_cursor_get(cursor, &key, &primary, MDB_SET);
    if (rc == MDB_NOTFOUND) rc = 0;
    else if (rc != 0) goto fail;
    else {
        for (;;) {
            MDB_val primary_key = primary;
            rc = mdb_get(txn, global->dbi, &primary_key, &primary_value);
            if (rc == MDB_NOTFOUND) {
                /* A committed index and primary record are updated atomically;
                 * this is defensive against a damaged/inconsistent database. */
                rc = 0;
            } else if (rc != 0) goto fail;
            else if (seen++ >= offset) {
                int cb = callback(primary.mv_data, primary.mv_size,
                                  primary_value.mv_data, primary_value.mv_size, user);
                if (cb < 0) {
                    if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.callback");
                    rc = -1;
                    goto fail;
                }
                emitted++;
                if (cb > 0 || emitted >= limit) break;
            }
            rc = mdb_cursor_get(cursor, &key, &primary, MDB_NEXT_DUP);
            if (rc == MDB_NOTFOUND) { rc = 0; break; }
            if (rc != 0) goto fail;
        }
    }
    if (cursor) mdb_cursor_close(cursor);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = emitted;
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "index.lookup", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (rc < 0 && err && err_sz && !err[0]) {
        snprintf(err, err_sz, "dblm.indexLookup.failed");
    }
    return -1;
fail_no_lmdb:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    return -1;
}


/* Range and prefix index lookups operate on STRING postings only. Index keys
 * are encoded as type byte 1 followed by the original UTF-8/binary bytes.
 * Their ordering is therefore bytewise and stable with existing indexes. */
static int dblm_index_lookup_string_select(FlatDblmRuntime *rt, uint32_t id,
                                           uint64_t task_id, const char *name,
                                           size_t name_len, int is_prefix,
                                           const void *start, size_t start_len,
                                           const void *end, size_t end_len,
                                           uint64_t limit, uint64_t offset,
                                           FlatDblmIndexLookupCallback callback,
                                           void *user, uint64_t *out_count,
                                           char *err, size_t err_sz,
                                           int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val catalog_key, catalog_value, key, primary, primary_value;
    MDB_dbi index_dbi = 0;
    char safe_name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    unsigned char *bound = NULL;
    size_t bound_len;
    int explicit_txn = 0, rc, have_entry = 0;
    uint64_t seen = 0, emitted = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!callback || !out_count || !dblm_index_name_valid(name, name_len) ||
        (!start && start_len) || (!is_prefix && !end)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.args");
        return -1;
    }
    if (!is_prefix && dblm_bytes_compare(start, start_len, end, end_len) > 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.range_order");
        return -1;
    }
    if (start_len == SIZE_MAX) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.args");
        return -1;
    }
    memcpy(safe_name, name, name_len);
    safe_name[name_len] = '\0';
    bound_len = start_len + 1;
    bound = (unsigned char *)malloc(bound_len);
    if (!bound) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.memory");
        return -1;
    }
    bound[0] = 1;
    if (start_len) memcpy(bound + 1, start, start_len);
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0) {
        free(bound);
        return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    catalog_key.mv_data = (void *)name;
    catalog_key.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &catalog_key, &catalog_value);
    if (rc == MDB_NOTFOUND) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found");
        goto fail_no_lmdb;
    }
    if (rc != 0) goto fail;
    if (catalog_value.mv_size < 3 ||
        (((unsigned char *)catalog_value.mv_data)[0] != 1 && ((unsigned char *)catalog_value.mv_data)[0] != 2) ||
        ((unsigned char *)catalog_value.mv_data)[1] > 1 ||
        (((unsigned char *)catalog_value.mv_data)[0] == 2 && ((unsigned char *)catalog_value.mv_data)[2] > 1)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE;
        goto fail;
    }
    {
        size_t path_off = ((unsigned char *)catalog_value.mv_data)[0] == 2 ? 3 : 2;
        size_t path_len = catalog_value.mv_size - path_off;
        if (!path_len || path_len > FLAT_DBLM_INDEX_PATH_MAX ||
            !dblm_index_path_valid((const char *)catalog_value.mv_data + path_off, path_len)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE;
            goto fail;
        }
    }
    if (((unsigned char *)catalog_value.mv_data)[0] != 2 || ((unsigned char *)catalog_value.mv_data)[2] != 1) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        goto fail_no_lmdb;
    }
    if (dblm_index_cache_get(global, safe_name, &index_dbi) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing");
        goto fail_no_lmdb;
    }
    if (limit == 0) {
        free(bound);
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    rc = mdb_cursor_open(txn, index_dbi, &cursor);
    if (rc != 0) goto fail;
    key.mv_data = bound;
    key.mv_size = bound_len;
    rc = mdb_cursor_get(cursor, &key, &primary, MDB_SET_RANGE);
    if (rc == MDB_NOTFOUND) rc = 0;
    else if (rc != 0) goto fail;
    else have_entry = 1;
    while (have_entry && key.mv_size >= 1 && ((unsigned char *)key.mv_data)[0] == 1) {
        const unsigned char *text = (const unsigned char *)key.mv_data + 1;
        size_t text_len = key.mv_size - 1;
        if (is_prefix) {
            if (text_len < start_len || (start_len && memcmp(text, start, start_len) != 0)) break;
        } else if (dblm_bytes_compare(text, text_len, end, end_len) > 0) {
            break;
        }
        {
            MDB_val primary_key = primary;
            rc = mdb_get(txn, global->dbi, &primary_key, &primary_value);
            if (rc == MDB_NOTFOUND) rc = 0;
            else if (rc != 0) goto fail;
            else if (seen++ >= offset) {
                int cb = callback(primary.mv_data, primary.mv_size,
                                  primary_value.mv_data, primary_value.mv_size, user);
                if (cb < 0) {
                    if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.callback");
                    rc = -1;
                    goto fail;
                }
                emitted++;
                if (cb > 0 || emitted >= limit) break;
            }
        }
        rc = mdb_cursor_get(cursor, &key, &primary, MDB_NEXT);
        if (rc == MDB_NOTFOUND) { rc = 0; have_entry = 0; }
        else if (rc != 0) goto fail;
    }
    if (cursor) mdb_cursor_close(cursor);
    free(bound);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = emitted;
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    free(bound);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "index.lookup", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (rc < 0 && err && err_sz && !err[0]) {
        snprintf(err, err_sz, "dblm.indexLookup.failed");
    }
    return -1;
fail_no_lmdb:
    free(bound);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    return -1;
}

int flat_dblm_index_lookup_prefix(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                  const char *name, size_t name_len,
                                  const void *prefix, size_t prefix_len,
                                  uint64_t limit, uint64_t offset,
                                  FlatDblmIndexLookupCallback callback, void *user,
                                  uint64_t *out_count, char *err, size_t err_sz,
                                  int *out_lmdb_code) {
    return dblm_index_lookup_string_select(rt, id, task_id, name, name_len, 1,
                                           prefix, prefix_len, NULL, 0, limit, offset,
                                           callback, user, out_count, err, err_sz,
                                           out_lmdb_code);
}

int flat_dblm_index_lookup_range(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                 const char *name, size_t name_len,
                                 const void *start, size_t start_len,
                                 const void *end, size_t end_len,
                                 uint64_t limit, uint64_t offset,
                                 FlatDblmIndexLookupCallback callback, void *user,
                                 uint64_t *out_count, char *err, size_t err_sz,
                                 int *out_lmdb_code) {
    return dblm_index_lookup_string_select(rt, id, task_id, name, name_len, 0,
                                           start, start_len, end, end_len, limit, offset,
                                           callback, user, out_count, err, err_sz,
                                           out_lmdb_code);
}

int flat_dblm_scan(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                   FlatDblmSelectorKind selector_kind,
                   const void *start, size_t start_len,
                   const void *end, size_t end_len,
                   FlatDblmScanCallback callback, void *user,
                   char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val key, value, bound;
    int explicit_txn = 0, rc, op, stop = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!callback || selector_kind < FLAT_DBLM_SELECT_ALL ||
        selector_kind > FLAT_DBLM_SELECT_RANGE) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.scan.args");
        return -1;
    }
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (selector_kind != FLAT_DBLM_SELECT_ALL) {
        if (dblm_validate_key(global->env, start, start_len, &bound, err, err_sz) != 0)
            return -1;
        if (selector_kind == FLAT_DBLM_SELECT_RANGE) {
            MDB_val end_bound;
            if (dblm_validate_key(global->env, end, end_len, &end_bound, err, err_sz) != 0)
                return -1;
            if (dblm_bytes_compare(start, start_len, end, end_len) > 0) {
                if (err && err_sz) snprintf(err, err_sz, "dblm.selector.range_order");
                return -1;
            }
        }
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc != 0) goto fail;
    memset(&key, 0, sizeof key);
    memset(&value, 0, sizeof value);
    if (selector_kind == FLAT_DBLM_SELECT_ALL) {
        op = MDB_FIRST;
    } else {
        key.mv_data = (void *)start;
        key.mv_size = start_len;
        op = selector_kind == FLAT_DBLM_SELECT_EXACT ? MDB_SET : MDB_SET_RANGE;
    }
    rc = mdb_cursor_get(cursor, &key, &value, (MDB_cursor_op)op);
    if (rc == MDB_NOTFOUND) rc = 0;
    else if (rc != 0) goto fail;
    else {
        while (!stop) {
            if (dblm_is_catalog_key(key.mv_data, key.mv_size)) {
                if (selector_kind == FLAT_DBLM_SELECT_EXACT) break;
                rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
                if (rc == MDB_NOTFOUND) { rc = 0; break; }
                if (rc != 0) goto fail;
                continue;
            }
            if (selector_kind == FLAT_DBLM_SELECT_EXACT &&
                dblm_bytes_compare(key.mv_data, key.mv_size, start, start_len) != 0)
                break;
            if (selector_kind == FLAT_DBLM_SELECT_PREFIX &&
                (key.mv_size < start_len || memcmp(key.mv_data, start, start_len) != 0))
                break;
            if (selector_kind == FLAT_DBLM_SELECT_RANGE &&
                dblm_bytes_compare(key.mv_data, key.mv_size, end, end_len) > 0)
                break;
            stop = callback(key.mv_data, key.mv_size, value.mv_data, value.mv_size, user);
            if (stop < 0) {
                if (err && err_sz) snprintf(err, err_sz, "dblm.scan.callback");
                rc = -1;
                goto fail;
            }
            if (stop > 0 || selector_kind == FLAT_DBLM_SELECT_EXACT) break;
            rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
            if (rc == MDB_NOTFOUND) { rc = 0; break; }
            if (rc != 0) goto fail;
        }
    }
    mdb_cursor_close(cursor);
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "scan", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    }
    return -1;
}
