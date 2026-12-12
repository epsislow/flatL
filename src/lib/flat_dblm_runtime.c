#include "flat_dblm_runtime.h"

#include "lmdb.h"

#include <errno.h>
#include <stdatomic.h>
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

typedef struct FlatDblmGlobalEnv {
    MDB_env *env;
    MDB_dbi dbi;
    MDB_dbi catalog_dbi;
    char path[FLAT_DBLM_PATH_MAX];
    unsigned refs;
    int writer_active;
    FlatDblmThreadId writer_thread;
} FlatDblmGlobalEnv;

/* LMDB explicitly forbids opening the same environment more than once in one
 * process. Per-VM handles and transaction handles share this registry. */
static FlatDblmGlobalEnv flat_dblm_global_envs[FLAT_DBLM_GLOBAL_ENVS];
static atomic_flag flat_dblm_global_lock = ATOMIC_FLAG_INIT;

static void dblm_lock(void) {
    while (atomic_flag_test_and_set_explicit(&flat_dblm_global_lock, memory_order_acquire)) { }
}
static void dblm_unlock(void) {
    atomic_flag_clear_explicit(&flat_dblm_global_lock, memory_order_release);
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
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].env && flat_dblm_global_envs[global_index].refs) {
        if (--flat_dblm_global_envs[global_index].refs == 0) {
            mdb_dbi_close(flat_dblm_global_envs[global_index].env,
                          flat_dblm_global_envs[global_index].catalog_dbi);
            mdb_dbi_close(flat_dblm_global_envs[global_index].env,
                          flat_dblm_global_envs[global_index].dbi);
            mdb_env_close(flat_dblm_global_envs[global_index].env);
            memset(&flat_dblm_global_envs[global_index], 0,
                   sizeof flat_dblm_global_envs[global_index]);
        }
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
    int local_slot = -1, global_index = -1, free_global = -1, i, rc;
    uint32_t id;
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_dbi dbi = 0, catalog_dbi = 0;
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
        if (rc == 0) rc = mdb_env_set_maxdbs(env, 64);
        if (rc == 0) rc = mdb_env_open(env, canonical, 0, 0664);
        if (rc == 0) rc = mdb_txn_begin(env, NULL, 0, &txn);
        if (rc == 0) rc = mdb_dbi_open(txn, NULL, 0, &dbi);
        if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_CATALOG_DBI_NAME, MDB_CREATE, &catalog_dbi);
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
        flat_dblm_global_envs[global_index].catalog_dbi = catalog_dbi;
        flat_dblm_global_envs[global_index].refs = 1;
        snprintf(flat_dblm_global_envs[global_index].path,
                 sizeof flat_dblm_global_envs[global_index].path, "%s", canonical);
    }
    dblm_unlock();
    id = rt->next_id++;
    if (!id || (id & (FLAT_DBLM_TX_HANDLE_BIT | FLAT_DBLM_CURSOR_HANDLE_BIT))) {
        rt->next_id = 1;
        id = rt->next_id++;
    }
    rt->entries[local_slot].id = id;
    rt->entries[local_slot].global_index = global_index;
    *out_id = id;
    return 0;
}

static int dblm_is_catalog_key(const void *key, size_t key_len) {
    static const char reserved[] = FLAT_DBLM_CATALOG_DBI_NAME;
    if (!key || memcmp(key, reserved, sizeof(reserved) - 1) != 0) return 0;
    /* LMDB stores named-DBI descriptors in the main DBI with a terminating NUL. */
    return key_len == sizeof(reserved) - 1 ||
           (key_len == sizeof(reserved) && ((const char *)key)[sizeof(reserved) - 1] == '\0');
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

int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        (!value && value_len) || dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    v.mv_size = value_len; v.mv_data = (void *)value;
    rc = mdb_put(txn, global->dbi, &k, &v, 0);
    if (rc != 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        goto fail;
    }
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    return 0;
fail:
    dblm_error(err, err_sz, "set", rc);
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
    MDB_val k;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_deleted) *out_deleted = 0;
    if (!out_deleted || dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    rc = mdb_del(txn, global->dbi, &k, NULL);
    if (rc == MDB_NOTFOUND) {
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    if (rc != 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        goto fail;
    }
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    *out_deleted = 1;
    return 0;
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
    if (!explicit_txn) mdb_txn_abort(txn);
    if (rc != 0) goto fail;
    /* LMDB stores each named-DBI descriptor as a reserved record in the main
     * DBI. Keep that implementation detail out of the public primary KV count. */
    *out_count = (uint64_t)stat.ms_entries;
    if (*out_count) (*out_count)--;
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
    MDB_txn *txn = NULL; MDB_val k; int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_dropped) *out_dropped = 0;
    if (!global || !out_dropped || !dblm_index_name_valid(name, name_len)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.name");
        return -1;
    }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "index.drop") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_del(txn, global->catalog_dbi, &k, NULL);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); return 0; }
    if (rc == 0) rc = mdb_txn_commit(txn); else mdb_txn_abort(txn);
    if (rc != 0) { dblm_error(err, err_sz, "index.drop", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
    *out_dropped = 1;
    return 0;
}

int flat_dblm_index_list(FlatDblmRuntime *rt, uint32_t id,
                         FlatDblmIndexDef *out, size_t capacity, size_t *out_count,
                         char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_cursor *cursor = NULL; MDB_val k, v; int rc;
    size_t count = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!global || !out || !out_count) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.list.args"); return -1; }
    rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
    if (rc == 0) rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        if (count >= capacity || k.mv_size == 0 || k.mv_size > FLAT_DBLM_INDEX_NAME_MAX ||
            v.mv_size < 3 || ((unsigned char *)v.mv_data)[0] != 1 ||
            ((unsigned char *)v.mv_data)[1] > 1 || v.mv_size - 2 > FLAT_DBLM_INDEX_PATH_MAX) {
            if (err && err_sz) snprintf(err, err_sz, count >= capacity ? "dblm.index.capacity" : "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; break;
        }
        memcpy(out[count].name, k.mv_data, k.mv_size); out[count].name[k.mv_size] = '\0';
        memcpy(out[count].path, (unsigned char *)v.mv_data + 2, v.mv_size - 2); out[count].path[v.mv_size - 2] = '\0';
        out[count].unique = ((unsigned char *)v.mv_data)[1] ? 1 : 0;
        if (!dblm_index_name_valid(out[count].name, k.mv_size) || !dblm_index_path_valid(out[count].path, v.mv_size - 2)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE;
            break;
        }
        count++;
        rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    if (rc != MDB_NOTFOUND) {
        if (rc != MDB_BAD_VALSIZE) { dblm_error(err, err_sz, "index.list", rc); if (out_lmdb_code) *out_lmdb_code = rc; }
        return -1;
    }
    *out_count = count;
    return 0;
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
