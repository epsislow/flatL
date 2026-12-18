#include "flat_dblm_runtime.h"
#include "flat_native_mod.h"

#include "lmdb.h"
#include "flat_number.h"
#include "flat_sync.h"
#include "flat_dblm_key_segments.h"
#include "flat_dblm_key_query.h"
#include "flat_dblm_numeric_key.h"
#include "flat_dblm_catalog_cache.h"
#include "flat_dblm_binary_json.h"
#include "flat_json_binary.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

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
#define FLAT_DBLM_META_DBI_NAME "__flat_dblm_meta_v1"
#define FLAT_DBLM_META_EPOCH_KEY "catalog_epoch"
#define FLAT_DBLM_META_GENERATION_KEY "catalog_generation"
#define FLAT_DBLM_META_VERSION_KEY "catalog_version"
#define FLAT_DBLM_META_JSON_FORMAT_KEY "json_format"
#define FLAT_DBLM_REBUILD_DBI_NAME "__flat_dblm_rebuild_meta_v1"
#define FLAT_DBLM_KEYTAG_SETTINGS_DBI_NAME "__flat_dblm_keytag_settings_v1"
#define FLAT_DBLM_KEYTAG_SETTINGS_KEY "config"
#define FLAT_DBLM_KEYTAG_SETTINGS_SIZE 8u
#define FLAT_DBLM_KEYTAG_POSTINGS_DBI_NAME "__flat_dblm_keytags_v1"
#define FLAT_DBLM_KEYTAG_HASH_DBI_NAME "__flat_dblm_keytag_hash_v1"
#define FLAT_DBLM_KEYTAG_RECORDS_DBI_NAME "__flat_dblm_keytag_records_v1"
#define FLAT_DBLM_NUMERIC_INDEX_DBI_NAME "__flat_dblm_numeric_keytags_v1"
#define FLAT_DBLM_NUMERIC_INDEX_STATE_KEY "numericIndexState"
#define FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY "numericIndexBackfill"
#define FLAT_DBLM_NUMERIC_BACKFILL_HEADER 25u
#define FLAT_DBLM_NUMERIC_BACKFILL_BUILDING 1u
#define FLAT_DBLM_NUMERIC_BACKFILL_READY 2u
#define FLAT_DBLM_NUMERIC_BACKFILL_PAUSED 3u
#define FLAT_DBLM_KEYTAG_NEXT_ID_KEY "nextTagId"
#define FLAT_DBLM_INDEX_DBI_PREFIX "__flat_dblm_idx_"
#define FLAT_DBLM_INDEX_DBI_PREFIX_LEN (sizeof(FLAT_DBLM_INDEX_DBI_PREFIX) - 1)

#define FLAT_DBLM_REBUILD_META_VERSION 2u
#define FLAT_DBLM_REBUILD_META_V1_HEADER 31u
#define FLAT_DBLM_REBUILD_META_HEADER 47u
#define DBLM_ERR_REBUILD_JOURNAL_LIMIT (-10001)
#define DBLM_ERR_INDEX_VALUE_TOO_LONG (-10002)
#define FLAT_DBLM_REBUILD_PHASE_SCAN 1u
#define FLAT_DBLM_REBUILD_PHASE_REPLAY 2u
#define FLAT_DBLM_REBUILD_PHASE_VALIDATE 3u
#define FLAT_DBLM_REBUILD_PHASE_PUBLISH 4u
#define FLAT_DBLM_REBUILD_LIFE_BUILDING 1u
#define FLAT_DBLM_REBUILD_LIFE_PAUSED 2u
#define FLAT_DBLM_REBUILD_SEQ_KEY "\0seq"


typedef struct FlatDblmGlobalEnv {
    MDB_env *env;
    MDB_dbi dbi;
    MDB_dbi catalog_dbi;
    MDB_dbi meta_dbi;
    MDB_dbi rebuild_dbi;
    MDB_dbi keytag_settings_dbi;
    MDB_dbi keytag_postings_dbi;
    MDB_dbi keytag_hash_dbi;
    MDB_dbi keytag_records_dbi;
    MDB_dbi numeric_index_dbi;
    unsigned key_tag_mode;
    unsigned numeric_key_index;
    unsigned json_format;
    unsigned numeric_index_state; /* 0 disabled, 1 build required/building, 2 ready */
    MDB_dbi index_dbis[FLAT_DBLM_MAX_INDEXES];
    char index_names[FLAT_DBLM_MAX_INDEXES][FLAT_DBLM_INDEX_NAME_MAX + 1];
    unsigned index_count;
    char path[FLAT_DBLM_PATH_MAX];
    unsigned refs;
    mdb_size_t map_size;
    uint64_t requested_map_size;
    uint64_t query_max_candidates;
    uint64_t query_max_bytes;
    uint64_t rebuild_journal_max_entries;
    uint64_t rebuild_journal_max_bytes;
    /* Process-local hint: indexes with rebuild meta in rebuild_dbi (excludes seq/orphans). */
    unsigned rebuild_journal_active;
    uint64_t catalog_lease_epoch;
    uint64_t catalog_lease_generation;
    FlatDblmCatalogCacheVersion *catalog_lease_version;
    /* Opt-in, process-local diagnostics. Updated under dblm_global_mutex. */
    int perf_diag_enabled;
    uint64_t diag_rebuild_meta_calls, diag_rebuild_meta_found, diag_rebuild_meta_missing;
    uint64_t diag_rebuild_meta_elapsed_ns;
    uint64_t diag_rebuild_journal_fast_skips;
    uint64_t diag_registry_lookups, diag_registry_entries_in_list, diag_registry_scan_ns;
    uint64_t diag_registry_batch_opens;
    uint64_t diag_catalog_loads, diag_catalog_cache_requests, diag_catalog_meta_reads;
    uint64_t diag_catalog_copy_bytes, diag_catalog_defs;
    uint64_t diag_catalog_meta_ns, diag_catalog_acquire_ns, diag_catalog_load_ns;
    uint64_t diag_catalog_direct_ns, diag_catalog_copy_ns;
    uint64_t diag_catalog_tx_snapshots, diag_catalog_direct_requests;
    uint64_t diag_indexcheck_calls, diag_indexcheck_primary_records, diag_indexcheck_postings;
    uint64_t diag_indexcheck_extracts, diag_indexcheck_elapsed_ns;
    uint64_t diag_indexcheck_get_both, diag_indexcheck_set, diag_indexcheck_next;
    int state; /* 0 empty, 1 opening, 2 ready, 3 closing */
    int writer_active;
    int dbi_publish_active;
    unsigned active_txns;
    FlatDblmThreadId writer_thread;
    uint64_t event_source_id;
    uint64_t resize_id;
    uint64_t resize_old_map_size;
    uint64_t resize_new_map_size;
    unsigned resize_mode;
    int resize_active;
    char resize_status[16];
    char resize_err_msg[128];
} FlatDblmGlobalEnv;

typedef struct FlatDblmDbiGeneration {
    uint64_t start_txnid;
    uint64_t end_txnid; /* exclusive; zero means current generation */
    unsigned txn_refs;
    unsigned cursor_refs;
    struct FlatDblmDbiGeneration *next;
} FlatDblmDbiGeneration;

typedef struct FlatDblmDbiRegistryEntry {
    int global_index;
    MDB_dbi dbi;
    int dbi_open;
    int unmanaged; /* discovered outside this process's catalog lifecycle */
    int keep_open; /* conservative fallback for a snapshot outside known generations */
    unsigned untracked_cursor_refs;
    char physical_name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    FlatDblmDbiGeneration *generations;
    struct FlatDblmDbiRegistryEntry *next;
} FlatDblmDbiRegistryEntry;

/* A DBI generation is visible to read transactions whose LMDB snapshot ID is
 * in [start_txnid, end_txnid). Retired handles are closed only after every
 * transaction and cursor that could see that generation has drained. */
static FlatDblmDbiRegistryEntry *flat_dblm_dbi_registry_env[FLAT_DBLM_GLOBAL_ENVS];

/* LMDB explicitly forbids opening the same environment more than once in one
 * process. Per-VM handles and transaction handles share this registry. */
static FlatDblmGlobalEnv flat_dblm_global_envs[FLAT_DBLM_GLOBAL_ENVS];
static FlatMutex flat_dblm_global_mutex = FLAT_MUTEX_INITIALIZER;
static FlatCond flat_dblm_global_cond = FLAT_COND_INITIALIZER;
static FlatDblmRuntime *flat_dblm_runtime_list;
static unsigned flat_dblm_native_active;
static int flat_dblm_force_active;
static uint64_t flat_dblm_next_event_source_id = 1;
static uint64_t flat_dblm_next_resize_id = 1;

static void dblm_lock(void) { (void)flat_mutex_lock(&flat_dblm_global_mutex); }
static void dblm_unlock(void) { (void)flat_mutex_unlock(&flat_dblm_global_mutex); }

static uint64_t dblm_perf_now_ns(void) {
#if defined(_WIN32)
    return (uint64_t)GetTickCount64() * UINT64_C(1000000);
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
#endif
}

int flat_dblm_native_enter(char *err, size_t err_sz) {
    dblm_lock();
    if (flat_dblm_force_active) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.force.started");
        return -1;
    }
    flat_dblm_native_active++;
    dblm_unlock();
    return 0;
}

void flat_dblm_native_leave(void) {
    dblm_lock();
    if (flat_dblm_native_active) flat_dblm_native_active--;
    (void)flat_cond_broadcast(&flat_dblm_global_cond);
    dblm_unlock();
}

static int dblm_force_gate_begin(char *err, size_t err_sz) {
    dblm_lock();
    if (flat_dblm_force_active) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force_busy");
        return -1;
    }
    flat_dblm_force_active = 1;
    while (flat_dblm_native_active != 0) {
        if (flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex) != 0) {
            flat_dblm_force_active = 0;
            (void)flat_cond_broadcast(&flat_dblm_global_cond);
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force_wait_failed");
            return -1;
        }
    }
    dblm_unlock();
    return 0;
}

static void dblm_force_gate_end(void) {
    dblm_lock();
    flat_dblm_force_active = 0;
    (void)flat_cond_broadcast(&flat_dblm_global_cond);
    dblm_unlock();
}

static void dblm_runtime_register(FlatDblmRuntime *rt) {
    if (!rt) return;
    dblm_lock();
    while (flat_dblm_force_active)
        (void)flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
    if (!rt->registry_registered) {
        rt->registry_next = flat_dblm_runtime_list;
        flat_dblm_runtime_list = rt;
        rt->registry_registered = 1;
    }
    dblm_unlock();
}

static void dblm_runtime_unregister(FlatDblmRuntime *rt) {
    FlatDblmRuntime **link;
    if (!rt) return;
    dblm_lock();
    while (flat_dblm_force_active)
        (void)flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
    for (link = &flat_dblm_runtime_list; *link; link = &(*link)->registry_next) {
        if (*link == rt) {
            *link = rt->registry_next;
            break;
        }
    }
    rt->registry_next = NULL;
    rt->registry_registered = 0;
    dblm_unlock();
}

static int dblm_invalidated_has(FlatDblmRuntime *rt, uint32_t id, unsigned kind) {
    FlatDblmInvalidatedHandle *item;
    for (item = rt ? rt->invalidated_handles : NULL; item; item = item->next)
        if (item->id == id && item->kind == kind) return 1;
    return 0;
}

static void dblm_invalidated_free(FlatDblmInvalidatedHandle *item) {
    while (item) {
        FlatDblmInvalidatedHandle *next = item->next;
        free(item);
        item = next;
    }
}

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

static FlatDblmGlobalEnv *dblm_global_at(int global_index);

static int dblm_global_index_of(FlatDblmGlobalEnv *global) {
    ptrdiff_t index;
    if (!global) return -1;
    index = global - flat_dblm_global_envs;
    return index >= 0 && index < FLAT_DBLM_GLOBAL_ENVS ? (int)index : -1;
}

static FlatDblmDbiRegistryEntry *dblm_dbi_registry_find_locked(int global_index,
                                                               const char *physical_name) {
    FlatDblmDbiRegistryEntry *entry;
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return NULL;
    for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = entry->next)
        if (strcmp(entry->physical_name, physical_name) == 0) return entry;
    return NULL;
}

static FlatDblmDbiGeneration *dblm_dbi_generation_for_txn_locked(
        FlatDblmDbiRegistryEntry *entry, uint64_t txnid) {
    FlatDblmDbiGeneration *generation;
    for (generation = entry ? entry->generations : NULL; generation; generation = generation->next)
        if (txnid >= generation->start_txnid &&
            (!generation->end_txnid || txnid < generation->end_txnid)) return generation;
    return NULL;
}

static int dblm_dbi_registry_add_locked(int global_index, const char *physical_name,
                                        MDB_dbi dbi, uint64_t start_txnid,
                                        FlatDblmDbiRegistryEntry **out_entry) {
    FlatDblmDbiRegistryEntry *entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    FlatDblmDbiGeneration *generation, **tail;
    if (!entry) {
        entry = (FlatDblmDbiRegistryEntry *)calloc(1, sizeof(*entry));
        if (!entry) return ENOMEM;
        entry->global_index = global_index;
        snprintf(entry->physical_name, sizeof(entry->physical_name), "%s", physical_name);
        entry->next = flat_dblm_dbi_registry_env[global_index];
        flat_dblm_dbi_registry_env[global_index] = entry;
    }
    if (dbi) { entry->dbi = dbi; entry->dbi_open = 1; }
    for (generation = entry->generations; generation; generation = generation->next)
        if (generation->start_txnid == start_txnid && !generation->end_txnid) {
            if (out_entry) *out_entry = entry;
            return 0;
        }
    generation = (FlatDblmDbiGeneration *)calloc(1, sizeof(*generation));
    if (!generation) { entry->unmanaged = 1; return ENOMEM; }
    generation->start_txnid = start_txnid;
    tail = &entry->generations;
    while (*tail) tail = &(*tail)->next;
    *tail = generation;
    if (out_entry) *out_entry = entry;
    return 0;
}

static int dblm_dbi_registry_register(FlatDblmGlobalEnv *global, const char *physical_name,
                                     MDB_dbi dbi, uint64_t start_txnid) {
    int global_index = dblm_global_index_of(global), rc;
    if (global_index < 0 || !physical_name || !physical_name[0]) return EINVAL;
    dblm_lock();
    rc = dblm_dbi_registry_add_locked(global_index, physical_name, dbi, start_txnid, NULL);
    dblm_unlock();
    return rc;
}

static int dblm_dbi_registry_retire_prepare(FlatDblmGlobalEnv *global,
                                           const char *physical_name, uint64_t end_txnid) {
    FlatDblmDbiRegistryEntry *entry;
    FlatDblmDbiGeneration *generation;
    int global_index = dblm_global_index_of(global), rc = 0;
    if (global_index < 0) return EINVAL;
    dblm_lock();
    entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    if (!entry) rc = MDB_NOTFOUND;
    else {
        for (generation = entry->generations; generation; generation = generation->next)
            if (!generation->end_txnid) break;
        if (!generation) rc = MDB_NOTFOUND;
        else generation->end_txnid = end_txnid;
    }
    dblm_unlock();
    return rc;
}

static void dblm_dbi_registry_retire_rollback(FlatDblmGlobalEnv *global,
                                             const char *physical_name, uint64_t end_txnid) {
    FlatDblmDbiRegistryEntry *entry;
    FlatDblmDbiGeneration *generation;
    int global_index = dblm_global_index_of(global);
    if (global_index < 0) return;
    dblm_lock();
    entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    for (generation = entry ? entry->generations : NULL; generation; generation = generation->next)
        if (generation->end_txnid == end_txnid) { generation->end_txnid = 0; break; }
    dblm_unlock();
}

static void dblm_dbi_registry_maybe_close_locked(FlatDblmDbiRegistryEntry *entry) {
    FlatDblmDbiGeneration *generation;
    int has_active = 0;
    if (!entry || !entry->dbi_open || entry->unmanaged || entry->keep_open) return;
    for (generation = entry->generations; generation; generation = generation->next) {
        if (!generation->end_txnid) has_active = 1;
        if (generation->txn_refs || generation->cursor_refs) return;
    }
    if (entry->untracked_cursor_refs) return;
    if (!has_active) {
        FlatDblmGlobalEnv *global = dblm_global_at(entry->global_index);
        if (global && global->env) mdb_dbi_close(global->env, entry->dbi);
        entry->dbi_open = 0;
        entry->dbi = 0;
    }
}

static void dblm_dbi_registry_retire_finish(FlatDblmGlobalEnv *global,
                                           const char *physical_name) {
    FlatDblmDbiRegistryEntry *entry;
    int global_index = dblm_global_index_of(global);
    if (global_index < 0) return;
    dblm_lock();
    entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    dblm_dbi_registry_maybe_close_locked(entry);
    dblm_unlock();
}

static void dblm_dbi_registry_txn_begin(int global_index, MDB_txn *txn) {
    FlatDblmDbiRegistryEntry *entry;
    uint64_t txnid = (uint64_t)mdb_txn_id(txn);
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return;
    dblm_lock();
    for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = entry->next) {
        FlatDblmDbiGeneration *generation;
        if (entry->unmanaged) continue;
        generation = dblm_dbi_generation_for_txn_locked(entry, txnid);
        if (generation) generation->txn_refs++;
    }
    dblm_unlock();
}

static void dblm_dbi_registry_txn_finish(int global_index, uint64_t txnid) {
    FlatDblmDbiRegistryEntry *entry;
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return;
    dblm_lock();
    for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = entry->next) {
        FlatDblmDbiGeneration *generation;
        if (entry->unmanaged) continue;
        generation = dblm_dbi_generation_for_txn_locked(entry, txnid);
        if (generation && generation->txn_refs) generation->txn_refs--;
        dblm_dbi_registry_maybe_close_locked(entry);
    }
    dblm_unlock();
}

static int dblm_index_dbi_open_locked(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                      int global_index, uint64_t txnid,
                                      const char *physical_name, unsigned flags,
                                      MDB_dbi *out_dbi) {
    FlatDblmDbiRegistryEntry *entry;
    int rc;
    (void)global;
    entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    if (entry && entry->dbi_open) {
        if (entry->unmanaged || dblm_dbi_generation_for_txn_locked(entry, txnid) || (flags & MDB_CREATE)) {
            *out_dbi = entry->dbi;
            return 0;
        }
        entry->keep_open = 1;
        *out_dbi = entry->dbi;
        return 0;
    }
    rc = mdb_dbi_open(txn, physical_name, flags, out_dbi);
    if (rc == 0) {
        if (!entry) {
            entry = (FlatDblmDbiRegistryEntry *)calloc(1, sizeof(*entry));
            if (!entry) return ENOMEM;
            entry->global_index = global_index;
            snprintf(entry->physical_name, sizeof(entry->physical_name), "%s", physical_name);
            entry->unmanaged = 1;
            entry->next = flat_dblm_dbi_registry_env[global_index];
            flat_dblm_dbi_registry_env[global_index] = entry;
        }
        if (!entry->unmanaged && !dblm_dbi_generation_for_txn_locked(entry, txnid) && !(flags & MDB_CREATE))
            entry->keep_open = 1;
        entry->dbi = *out_dbi;
        entry->dbi_open = 1;
    }
    return rc;
}

static int dblm_index_dbi_open(MDB_txn *txn, FlatDblmGlobalEnv *global,
                               const char *physical_name, unsigned flags, MDB_dbi *out_dbi) {
    int global_index = dblm_global_index_of(global), rc;
    uint64_t txnid = (uint64_t)mdb_txn_id(txn);
    if (global_index < 0 || !physical_name || !out_dbi) return EINVAL;
    dblm_lock();
    if (global->perf_diag_enabled) {
        FlatDblmDbiRegistryEntry *scan;
        uint64_t scanned = 0;
        uint64_t started = dblm_perf_now_ns();
        global->diag_registry_lookups++;
        for (scan = flat_dblm_dbi_registry_env[global_index]; scan; scan = scan->next) scanned++;
        {
            uint64_t ended = dblm_perf_now_ns();
            global->diag_registry_entries_in_list += scanned;
            if (ended >= started) global->diag_registry_scan_ns += ended - started;
        }
    }
    rc = dblm_index_dbi_open_locked(txn, global, global_index, txnid, physical_name, flags, out_dbi);
    dblm_unlock();
    return rc;
}

static int dblm_index_cursor_open(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                  MDB_dbi dbi, MDB_cursor **out_cursor) {
    FlatDblmDbiRegistryEntry *entry;
    FlatDblmDbiGeneration *generation;
    uint64_t txnid = (uint64_t)mdb_txn_id(txn);
    int global_index = dblm_global_index_of(global), rc;
    if (global_index < 0) return EINVAL;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS) {
        for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = entry->next)
            if (entry->dbi_open && entry->dbi == dbi) break;
    } else entry = NULL;
    generation = entry && !entry->unmanaged ? dblm_dbi_generation_for_txn_locked(entry, txnid) : NULL;
    if (entry) {
        if (generation) generation->cursor_refs++;
        else { entry->untracked_cursor_refs++; if (!entry->unmanaged) entry->keep_open = 1; }
    }
    rc = mdb_cursor_open(txn, dbi, out_cursor);
    if (rc != 0 && entry) {
        if (generation && generation->cursor_refs) generation->cursor_refs--;
        else if (entry->untracked_cursor_refs) entry->untracked_cursor_refs--;
    }
    dblm_unlock();
    return rc;
}

static void dblm_index_cursor_close(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                   MDB_dbi dbi, MDB_cursor *cursor) {
    FlatDblmDbiRegistryEntry *entry;
    FlatDblmDbiGeneration *generation;
    uint64_t txnid = (uint64_t)mdb_txn_id(txn);
    int global_index = dblm_global_index_of(global);
    if (!cursor) return;
    mdb_cursor_close(cursor);
    if (global_index < 0) return;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS) {
        for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = entry->next)
            if (entry->dbi_open && entry->dbi == dbi) break;
    } else entry = NULL;
    generation = entry && !entry->unmanaged ? dblm_dbi_generation_for_txn_locked(entry, txnid) : NULL;
    if (generation && generation->cursor_refs) generation->cursor_refs--;
    else if (entry && entry->untracked_cursor_refs) entry->untracked_cursor_refs--;
    dblm_dbi_registry_maybe_close_locked(entry);
    dblm_unlock();
}

static void dblm_dbi_registry_mark_closed(int global_index, const char *physical_name) {
    FlatDblmDbiRegistryEntry *entry;
    dblm_lock();
    entry = dblm_dbi_registry_find_locked(global_index, physical_name);
    if (entry) { entry->dbi_open = 0; entry->dbi = 0; }
    dblm_unlock();
}

static void dblm_dbi_registry_clear_global(int global_index, MDB_env *env) {
    FlatDblmDbiRegistryEntry *entry, *next;
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS) return;
    dblm_lock();
    for (entry = flat_dblm_dbi_registry_env[global_index]; entry; entry = next) {
        FlatDblmDbiGeneration *generation = entry->generations;
        next = entry->next;
        if (entry->dbi_open && env) mdb_dbi_close(env, entry->dbi);
        while (generation) {
            FlatDblmDbiGeneration *gnext = generation->next;
            free(generation); generation = gnext;
        }
        free(entry);
    }
    flat_dblm_dbi_registry_env[global_index] = NULL;
    dblm_unlock();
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


static void dblm_release_global_ref(int global_index);
static void dblm_catalog_lease_drop(FlatDblmGlobalEnv *global);

static int dblm_global_index_for_env_locked(MDB_env *env) {
    int i;
    for (i = 0; i < FLAT_DBLM_GLOBAL_ENVS; ++i) {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[i];
        if (g->env == env && g->state == 2) return i;
    }
    return -1;
}

static int dblm_dbi_publish_begin(FlatDblmGlobalEnv *global) {
    int global_index = dblm_global_index_of(global);
    if (global_index < 0) return EINVAL;
    dblm_lock();
    while (global->dbi_publish_active)
        (void)flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
    global->dbi_publish_active = 1;
    dblm_unlock();
    return 0;
}

static void dblm_dbi_publish_end(FlatDblmGlobalEnv *global) {
    if (!global) return;
    dblm_lock();
    global->dbi_publish_active = 0;
    (void)flat_cond_broadcast(&flat_dblm_global_cond);
    dblm_unlock();
}

/* Every transaction on a published environment is counted. Map remapping can
 * then close the begin-vs-resize race: new begins wait while a resize is in
 * progress, and a resize starts only when this count is zero. Transactions
 * opened during initial environment construction (registry state 1) are not
 * published and need no runtime coordination. */
static int dblm_tracked_txn_begin(MDB_env *env, MDB_txn *parent,
                                 unsigned flags, MDB_txn **out_txn) {
    int global_index, rc;
    dblm_lock();
    global_index = dblm_global_index_for_env_locked(env);
    if (global_index >= 0) {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        while (g->state == 2 && g->dbi_publish_active)
            (void)flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
        if (g->state != 2) {
            dblm_unlock();
            return MDB_BAD_TXN;
        }
        g->active_txns++;
        g->refs++;
    }
    dblm_unlock();
    rc = mdb_txn_begin(env, parent, flags, out_txn);
    if (rc == 0 && global_index >= 0 && (flags & MDB_RDONLY))
        dblm_dbi_registry_txn_begin(global_index, *out_txn);
    if (rc != 0 && global_index >= 0) {
        dblm_lock();
        if (flat_dblm_global_envs[global_index].active_txns)
            flat_dblm_global_envs[global_index].active_txns--;
        (void)flat_cond_broadcast(&flat_dblm_global_cond);
        dblm_unlock();
        dblm_release_global_ref(global_index);
    }
    return rc;
}

static int dblm_tracked_txn_finish(MDB_txn *txn, int commit) {
    MDB_env *env;
    unsigned txn_flags = 0;
    uint64_t txnid = 0;
    int global_index, rc;
    if (!txn) return EINVAL;
    env = mdb_txn_env(txn);
    txnid = (uint64_t)mdb_txn_id(txn);
    (void)mdb_txn_flags(txn, &txn_flags);
    dblm_lock();
    global_index = dblm_global_index_for_env_locked(env);
    dblm_unlock();
    rc = commit ? mdb_txn_commit(txn) : (mdb_txn_abort(txn), 0);
    if (global_index >= 0 && (txn_flags & MDB_RDONLY))
        dblm_dbi_registry_txn_finish(global_index, txnid);
    if (global_index >= 0) {
        dblm_lock();
        if (flat_dblm_global_envs[global_index].active_txns)
            flat_dblm_global_envs[global_index].active_txns--;
        (void)flat_cond_broadcast(&flat_dblm_global_cond);
        dblm_unlock();
        dblm_release_global_ref(global_index);
    }
    return rc;
}

static int dblm_tracked_txn_commit(MDB_txn *txn) {
    return dblm_tracked_txn_finish(txn, 1);
}

static void dblm_tracked_txn_abort(MDB_txn *txn) {
    (void)dblm_tracked_txn_finish(txn, 0);
}

#define mdb_txn_begin  dblm_tracked_txn_begin
#define mdb_txn_commit dblm_tracked_txn_commit
#define mdb_txn_abort  dblm_tracked_txn_abort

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

static int dblm_handle_index_cache(FlatDblmRuntime *rt, uint32_t id) {
    int slot = dblm_local_slot(rt, id);
    return slot >= 0 ? rt->entries[slot].index_cache != 0u : 1;
}

int flat_dblm_event_source_id(FlatDblmRuntime *rt, uint32_t id, uint64_t *out_source_id,
                              char *err, size_t err_sz) {
    int slot;
    FlatDblmGlobalEnv *g;
    if (!rt || !out_source_id || (slot = dblm_local_slot(rt, id)) < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.handle");
        return -1;
    }
    dblm_lock();
    g = dblm_global_at(rt->entries[slot].global_index);
    if (!g || !g->event_source_id) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.handle");
        return -1;
    }
    *out_source_id = g->event_source_id;
    dblm_unlock();
    return 0;
}

int flat_dblm_resize_begin(FlatDblmRuntime *rt, uint32_t id, unsigned mode,
                           uint64_t new_map_size, FlatDblmResizeState *out,
                           char *err, size_t err_sz) {
    int slot;
    FlatDblmGlobalEnv *g;
    if (!rt || !out || mode > 2 || !new_map_size ||
        (slot = dblm_local_slot(rt, id)) < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.args");
        return -1;
    }
    dblm_lock();
    g = dblm_global_at(rt->entries[slot].global_index);
    if (!g || g->state != 2 || !g->event_source_id) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.handle");
        return -1;
    }
    if (new_map_size < (uint64_t)g->map_size) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.not_larger");
        return -1;
    }
    if (new_map_size == (uint64_t)g->map_size) {
        memset(out, 0, sizeof *out);
        out->event_source_id = g->event_source_id;
        out->old_map_size = (uint64_t)g->map_size;
        out->new_map_size = new_map_size;
        snprintf(out->status, sizeof out->status, "idle");
        dblm_unlock();
        return 1;
    }
    if (g->resize_active) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.resize_busy");
        return -1;
    }
    if (flat_dblm_next_resize_id == 0 || flat_dblm_next_resize_id > UINT64_C(9007199254740991))
        flat_dblm_next_resize_id = 1;
    g->resize_id = flat_dblm_next_resize_id++;
    g->resize_active = 1;
    g->resize_mode = mode;
    g->resize_old_map_size = (uint64_t)g->map_size;
    g->resize_new_map_size = new_map_size;
    snprintf(g->resize_status, sizeof g->resize_status, "started");
    g->resize_err_msg[0] = '\0';
    memset(out, 0, sizeof *out);
    out->resize_id = g->resize_id;
    out->event_source_id = g->event_source_id;
    out->old_map_size = g->resize_old_map_size;
    out->new_map_size = g->resize_new_map_size;
    out->mode = mode;
    out->active = 1;
    snprintf(out->status, sizeof out->status, "started");
    dblm_unlock();
    return 0;
}

int flat_dblm_resize_finish(FlatDblmRuntime *rt, uint32_t id, uint64_t resize_id,
                            int success, const char *err_msg,
                            FlatDblmResizeState *out, char *err, size_t err_sz) {
    int slot;
    FlatDblmGlobalEnv *g;
    if (!rt || !out || !resize_id || (slot = dblm_local_slot(rt, id)) < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.handle");
        return -1;
    }
    dblm_lock();
    g = dblm_global_at(rt->entries[slot].global_index);
    if (!g || g->resize_id != resize_id || !g->resize_active) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.state");
        return -1;
    }
    g->resize_active = 0;
    snprintf(g->resize_status, sizeof g->resize_status, "%s", success ? "finished" : "error");
    snprintf(g->resize_err_msg, sizeof g->resize_err_msg, "%s", success ? "" : (err_msg ? err_msg : "dblm.mapGrow.failed"));
    memset(out, 0, sizeof *out);
    out->resize_id = g->resize_id;
    out->event_source_id = g->event_source_id;
    out->old_map_size = g->resize_old_map_size;
    out->new_map_size = g->resize_new_map_size;
    out->mode = g->resize_mode;
    snprintf(out->status, sizeof out->status, "%s", g->resize_status);
    snprintf(out->err_msg, sizeof out->err_msg, "%s", g->resize_err_msg);
    out->active = 0;
    (void)flat_cond_broadcast(&flat_dblm_global_cond);
    dblm_unlock();
    return 0;
}

int flat_dblm_resize_state(FlatDblmRuntime *rt, uint32_t id,
                           FlatDblmResizeState *out, char *err, size_t err_sz) {
    int slot;
    FlatDblmGlobalEnv *g;
    if (!rt || !out || (slot = dblm_local_slot(rt, id)) < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.handle");
        return -1;
    }
    memset(out, 0, sizeof *out);
    dblm_lock();
    g = dblm_global_at(rt->entries[slot].global_index);
    if (!g || g->state != 2) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.resize.handle");
        return -1;
    }
    out->resize_id = g->resize_id;
    out->event_source_id = g->event_source_id;
    out->old_map_size = g->resize_old_map_size;
    out->new_map_size = g->resize_new_map_size;
    out->mode = g->resize_mode;
    out->active = g->resize_active;
    snprintf(out->status, sizeof out->status, "%s", g->resize_status[0] ? g->resize_status : "idle");
    snprintf(out->err_msg, sizeof out->err_msg, "%s", g->resize_err_msg);
    dblm_unlock();
    return 0;
}

int flat_dblm_query_limits(FlatDblmRuntime *rt, uint32_t id,
                           size_t *out_max_candidates, size_t *out_max_bytes) {
    FlatDblmGlobalEnv *g = NULL;
    int slot;
    if (!rt || !out_max_candidates || !out_max_bytes) return -1;
    slot = dblm_local_slot(rt, id);
    if (slot >= 0) g = dblm_global_at(rt->entries[slot].global_index);
    else {
        slot = dblm_tx_slot(rt, id);
        if (slot >= 0) g = dblm_global_at(rt->transactions[slot].global_index);
    }
    if (!g || !g->query_max_candidates || !g->query_max_bytes ||
        g->query_max_candidates > SIZE_MAX || g->query_max_bytes > SIZE_MAX) return -1;
    *out_max_candidates = (size_t)g->query_max_candidates;
    *out_max_bytes = (size_t)g->query_max_bytes;
    return 0;
}

int flat_dblm_json_format(FlatDblmRuntime *rt, uint32_t id, unsigned *out_format) {
    FlatDblmGlobalEnv *g = NULL;
    int slot;
    if (!rt || !out_format) return -1;
    dblm_lock();
    if (id & FLAT_DBLM_TX_HANDLE_BIT) {
        slot = dblm_tx_slot(rt, id);
        if (slot >= 0) g = dblm_global_at(rt->transactions[slot].global_index);
    } else {
        slot = dblm_local_slot(rt, id);
        if (slot >= 0) g = dblm_global_at(rt->entries[slot].global_index);
    }
    if (!g) {
        dblm_unlock();
        return -1;
    }
    *out_format = g->json_format;
    dblm_unlock();
    return 0;
}

/* A transaction owns an extra environment reference, so closing the DB handle
 * cannot invalidate an active transaction. */
static void dblm_release_global_ref(int global_index) {
    MDB_env *env = NULL;
    MDB_dbi dbi = 0, catalog_dbi = 0, rebuild_dbi = 0, keytag_settings_dbi = 0;
    MDB_dbi keytag_postings_dbi = 0, keytag_hash_dbi = 0, keytag_records_dbi = 0, numeric_index_dbi = 0;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 2 &&
        flat_dblm_global_envs[global_index].refs) {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        if (--g->refs == 0) {
            g->state = 3; /* Keep the path reserved until LMDB has fully closed. */
            env = g->env; dbi = g->dbi; catalog_dbi = g->catalog_dbi; rebuild_dbi = g->rebuild_dbi;
            keytag_settings_dbi = g->keytag_settings_dbi;
            keytag_postings_dbi = g->keytag_postings_dbi;
            keytag_hash_dbi = g->keytag_hash_dbi;
            keytag_records_dbi = g->keytag_records_dbi;
            numeric_index_dbi = g->numeric_index_dbi;
        }
    }
    dblm_unlock();
    if (!env) return;
    if (flat_dblm_global_envs[global_index].perf_diag_enabled) {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        {
            uint64_t cache_hit_ns = 0, cache_miss_ns = 0, cache_hits = 0, cache_misses = 0;
            flat_dblm_catalog_cache_diag_take(&cache_hit_ns, &cache_miss_ns, &cache_hits,
                                              &cache_misses);
            fprintf(stderr,
                "DBLM-PERF-DIAG|path=%s|rebuild_meta_calls=%llu|found=%llu|missing=%llu|rebuild_meta_ns=%llu"
                "|registry_lookups=%llu|registry_entries_in_list=%llu|registry_scan_ns=%llu|registry_batch_opens=%llu"
                "|catalog_loads=%llu|catalog_cache_requests=%llu|catalog_meta_reads=%llu|catalog_defs=%llu|catalog_copy_bytes=%llu"
                "|catalog_meta_ns=%llu|catalog_acquire_ns=%llu|catalog_load_ns=%llu|catalog_direct_ns=%llu|catalog_copy_ns=%llu"
                "|catalog_tx_snapshots=%llu|catalog_direct_requests=%llu"
                "|catalog_registry_hit_ns=%llu|catalog_registry_miss_ns=%llu|catalog_cache_hits=%llu|catalog_cache_misses=%llu"
                "|rebuild_journal_fast_skips=%llu"
            "|indexcheck_calls=%llu|indexcheck_primary_records=%llu|indexcheck_postings=%llu|indexcheck_extracts=%llu|indexcheck_ns=%llu|indexcheck_get_both=%llu|indexcheck_set=%llu|indexcheck_next=%llu\n",
                g->path,
                (unsigned long long)g->diag_rebuild_meta_calls,
                (unsigned long long)g->diag_rebuild_meta_found,
                (unsigned long long)g->diag_rebuild_meta_missing,
                (unsigned long long)g->diag_rebuild_meta_elapsed_ns,
                (unsigned long long)g->diag_registry_lookups,
                (unsigned long long)g->diag_registry_entries_in_list,
                (unsigned long long)g->diag_registry_scan_ns,
                (unsigned long long)g->diag_registry_batch_opens,
                (unsigned long long)g->diag_catalog_loads,
                (unsigned long long)g->diag_catalog_cache_requests,
                (unsigned long long)g->diag_catalog_meta_reads,
                (unsigned long long)g->diag_catalog_defs,
                (unsigned long long)g->diag_catalog_copy_bytes,
                (unsigned long long)g->diag_catalog_meta_ns,
                (unsigned long long)g->diag_catalog_acquire_ns,
                (unsigned long long)g->diag_catalog_load_ns,
                (unsigned long long)g->diag_catalog_direct_ns,
                (unsigned long long)g->diag_catalog_copy_ns,
                (unsigned long long)g->diag_catalog_tx_snapshots,
                (unsigned long long)g->diag_catalog_direct_requests,
                (unsigned long long)cache_hit_ns,
                (unsigned long long)cache_miss_ns,
                (unsigned long long)cache_hits,
                (unsigned long long)cache_misses,
                (unsigned long long)g->diag_rebuild_journal_fast_skips,
                (unsigned long long)g->diag_indexcheck_calls,
                (unsigned long long)g->diag_indexcheck_primary_records,
                (unsigned long long)g->diag_indexcheck_postings,
                (unsigned long long)g->diag_indexcheck_extracts,
                (unsigned long long)g->diag_indexcheck_elapsed_ns,
                (unsigned long long)g->diag_indexcheck_get_both,
                (unsigned long long)g->diag_indexcheck_set,
                (unsigned long long)g->diag_indexcheck_next);
        }
    }
    /* The decoded catalog cache is process-local and independent of LMDB DBI
     * handles. Remove this environment identity before its slot can be reused. */
    dblm_catalog_lease_drop(&flat_dblm_global_envs[global_index]);
    (void)flat_dblm_catalog_cache_clear(flat_dblm_global_envs[global_index].path);
    dblm_dbi_registry_clear_global(global_index, env);
    if (numeric_index_dbi) mdb_dbi_close(env, numeric_index_dbi);
    mdb_dbi_close(env, keytag_records_dbi);
    mdb_dbi_close(env, keytag_hash_dbi);
    mdb_dbi_close(env, keytag_postings_dbi);
    mdb_dbi_close(env, keytag_settings_dbi);
    mdb_dbi_close(env, rebuild_dbi);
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
        if (err && err_sz) snprintf(err, err_sz, "%s",
            dblm_invalidated_has(rt, id, 1) ? "dblm.resize.force.started" : "dblm.tx.handle");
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

int flat_dblm_reset_begin(FlatDblmRuntime *rt, uint32_t id,
                          char *err, size_t err_sz) {
    int slot = dblm_local_slot(rt, id);
    int global_index;
    int ok = 0;
    if (slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid"); return -1; }
    global_index = rt->entries[slot].global_index;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 2 &&
        flat_dblm_global_envs[global_index].refs == 1 &&
        !flat_dblm_global_envs[global_index].writer_active) {
        /* Reserve this path: concurrent opens wait until reset completes. */
        flat_dblm_global_envs[global_index].state = 4;
        ok = 1;
    }
    dblm_unlock();
    if (!ok) { if (err && err_sz) snprintf(err, err_sz, "dblm.reset.busy"); return -1; }
    return 0;
}

void flat_dblm_reset_end(FlatDblmRuntime *rt, uint32_t id) {
    int slot = dblm_local_slot(rt, id);
    int global_index;
    if (slot < 0) return;
    global_index = rt->entries[slot].global_index;
    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 4) {
        flat_dblm_global_envs[global_index].state = 2;
        (void)flat_cond_broadcast(&flat_dblm_global_cond);
    }
    dblm_unlock();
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
static int dblm_index_catalog_decode(const MDB_val *value, const void *name, size_t name_len, FlatDblmIndexDef *out);
static int dblm_rebuild_meta_key_is_reserved(const void *key, size_t key_len);
static uint64_t dblm_u64_decode(const unsigned char *p);
static void dblm_u64_encode(unsigned char *p, uint64_t value);
static int dblm_catalog_meta_open_init(MDB_txn *txn, MDB_dbi meta_dbi);
static int dblm_catalog_meta_get(MDB_txn *txn, MDB_dbi meta_dbi, const char *key_name, uint64_t *out);
static int dblm_catalog_meta_put(MDB_txn *txn, MDB_dbi meta_dbi, const char *key_name, uint64_t value);
static int dblm_catalog_generation_bump(MDB_txn *txn, MDB_dbi meta_dbi);
static int dblm_catalog_epoch_advance(MDB_txn *txn, MDB_dbi meta_dbi);
static int dblm_validate_key(MDB_env *env, const void *key, size_t key_len, MDB_val *out, char *err, size_t err_sz);

static FlatDblmCursor *dblm_cursor_for(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                      char *err, size_t err_sz) {
    int slot = dblm_cursor_slot(rt, id);
    FlatDblmCursor *cur;
    if (slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "%s",
            dblm_invalidated_has(rt, id, 2) ? "dblm.resize.force.started" : "dblm.cursor.handle");
        return NULL;
    }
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
    dblm_runtime_unregister(rt);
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
    dblm_invalidated_free(rt->invalidated_handles);
    memset(rt, 0, sizeof *rt);
}

static int dblm_is_catalog_key(const void *key, size_t key_len);

int flat_dblm_open_ex_cache_format(FlatDblmRuntime *rt, const char *path, uint64_t requested_map_size,
                            uint64_t query_max_candidates, uint64_t query_max_bytes,
                            uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                            unsigned key_tag_mode, unsigned numeric_key_index, unsigned index_cache, unsigned json_format,
                            uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code) {
    char canonical[FLAT_DBLM_PATH_MAX];
    int local_slot = -1, global_index = -1, free_global, i, rc = 0, reserved = 0;
    uint32_t id;
    MDB_env *env = NULL;
    MDB_txn *txn = NULL;
    MDB_envinfo env_info;
    const char *open_error = NULL;
    char open_error_buf[128] = {0};
    MDB_dbi dbi = 0, catalog_dbi = 0, meta_dbi = 0, rebuild_dbi = 0, keytag_settings_dbi = 0;
    MDB_dbi keytag_postings_dbi = 0, keytag_hash_dbi = 0, keytag_records_dbi = 0, numeric_index_dbi = 0, opened_index_dbis[FLAT_DBLM_MAX_INDEXES];
    char opened_index_names[FLAT_DBLM_MAX_INDEXES][FLAT_DBLM_INDEX_NAME_MAX + 1];
    char opened_index_physical_names[FLAT_DBLM_MAX_INDEXES][FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    char keep_dbis[FLAT_DBLM_MAX_INDEXES * 4][FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    size_t keep_dbi_count = 0;
    unsigned opened_index_count = 0, numeric_state = 0, rebuild_journal_active = 0;
    unsigned stored_json_format = 0;
    int data_file_existed = 0;
    char data_file_path[FLAT_DBLM_PATH_MAX + 16];
    struct stat data_file_stat;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !path || !path[0] || !out_id || requested_map_size > (uint64_t)SIZE_MAX ||
        !query_max_candidates || query_max_candidates > UINT32_MAX ||
        !query_max_bytes || query_max_bytes > (uint64_t)SIZE_MAX || key_tag_mode > 1u || numeric_key_index > 1u || index_cache > 1u || json_format > 2u || (numeric_key_index && !key_tag_mode) ||
        strcmp(path, ":memory:") == 0 || strcmp(path, "-") == 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }
    for (i = 0; i < FLAT_DBLM_MAX_HANDLES; ++i)
        if (!rt->entries[i].id) { local_slot = i; break; }
    if (local_slot < 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.open.capacity"); return -1; }
#if defined(__EMSCRIPTEN__)
    {
        char resolved_path[FLAT_DBLM_PATH_MAX];
        const char *open_path = path;
        if (flat_dblm_resolve_open_path(path, resolved_path, sizeof resolved_path) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
            return -1;
        }
        open_path = resolved_path;
        if (flat_dblm_wasm_register_relative_open_path(path) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.project-path.limit");
            return -1;
        }
        if (dblm_ensure_directory(open_path) != 0 || dblm_canonical_path(open_path, canonical, sizeof canonical) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
            return -1;
        }
    }
#else
    if (dblm_ensure_directory(path) != 0 || dblm_canonical_path(path, canonical, sizeof canonical) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.open.path");
        return -1;
    }
#endif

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
                    if (g->query_max_candidates != query_max_candidates ||
                        g->query_max_bytes != query_max_bytes ||
                        g->rebuild_journal_max_entries != rebuild_journal_max_entries ||
                        g->rebuild_journal_max_bytes != rebuild_journal_max_bytes ||
                        g->key_tag_mode != key_tag_mode || g->numeric_key_index != numeric_key_index || g->json_format != json_format) {
                        int journal_mismatch =
                            g->rebuild_journal_max_entries != rebuild_journal_max_entries ||
                            g->rebuild_journal_max_bytes != rebuild_journal_max_bytes;
                        int keytag_mismatch = g->key_tag_mode != key_tag_mode;
                        int numeric_mismatch = g->numeric_key_index != numeric_key_index;
                        int json_format_mismatch = g->json_format != json_format;
                        dblm_unlock();
                        if (err && err_sz) snprintf(err, err_sz, "%s",
                            json_format_mismatch ? "dblm.open.json_format_mismatch" :
                            (numeric_mismatch ? "dblm.open.numeric_key_index_busy" :
                            (keytag_mismatch ? "dblm.open.key_tag_mode_busy" :
                            (journal_mismatch ? "dblm.open.rebuild_journal_limits_busy" : "dblm.open.query_limits_busy"))));
                        return -1;
                    }
                    if (requested_map_size) {
                        if (requested_map_size == g->requested_map_size ||
                            requested_map_size == (uint64_t)g->map_size) {
                            /* The requested capacity is already active. */
                        } else if (requested_map_size < (uint64_t)g->map_size) {
                            dblm_unlock();
                            if (err && err_sz) snprintf(err, err_sz, "dblm.open.map_size");
                            return -1;
                        } else {
                            dblm_unlock();
                            if (err && err_sz) snprintf(err, err_sz, "dblm.open.map_size_busy");
                            return -1;
                        }
                    }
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

    if (snprintf(data_file_path, sizeof data_file_path, "%s/data.mdb", canonical) > 0 &&
        stat(data_file_path, &data_file_stat) == 0 && data_file_stat.st_size > 0)
        data_file_existed = 1;

    rc = mdb_env_create(&env);
    if (rc == 0) rc = mdb_env_set_maxreaders(env, 256);
    if (rc == 0) rc = mdb_env_set_maxdbs(env, 256);
    /* MDB_NOTLS ties reader slots to read-transaction objects, not OS threads.
     * DBLM still enforces task/thread ownership for normal use, but force may
     * need to close an idle read snapshot owned by another VM worker. */
    if (rc == 0) rc = mdb_env_open(env, canonical, MDB_NOTLS, 0664);
    if (rc == 0 && requested_map_size) {
        rc = mdb_env_info(env, &env_info);
        if (rc == 0 && requested_map_size < (uint64_t)env_info.me_mapsize) {
            open_error = "dblm.open.map_size";
            rc = EINVAL;
        } else if (rc == 0 && requested_map_size > (uint64_t)env_info.me_mapsize) {
            rc = mdb_env_set_mapsize(env, (mdb_size_t)requested_map_size);
        }
    }
    if (rc == 0) rc = mdb_env_info(env, &env_info);
    if (rc == 0) rc = mdb_txn_begin(env, NULL, 0, &txn);
    if (rc == 0) rc = mdb_dbi_open(txn, NULL, 0, &dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_CATALOG_DBI_NAME, MDB_CREATE, &catalog_dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_META_DBI_NAME, MDB_CREATE, &meta_dbi);
    if (rc == 0) {
        uint64_t stored = 0;
        int frc = dblm_catalog_meta_get(txn, meta_dbi, FLAT_DBLM_META_JSON_FORMAT_KEY, &stored);
        if (frc == 0) {
            if (stored > 2u) { open_error = "dblm.open.json_format_corrupt"; rc = MDB_BAD_VALSIZE; }
            else {
                stored_json_format = (unsigned)stored;
                if (stored_json_format != json_format) {
                    open_error = "dblm.open.json_format_mismatch"; rc = EINVAL;
                }
            }
        } else if (frc == MDB_NOTFOUND) {
            /* An existing environment without the marker is legacy format 0.
             * Only a genuinely new LMDB data file may choose a nonzero format. */
            stored_json_format = 0;
            if (data_file_existed && json_format != 0u) {
                open_error = "dblm.open.json_format_mismatch"; rc = EINVAL;
            } else if (!data_file_existed) {
                stored_json_format = json_format;
                rc = dblm_catalog_meta_put(txn, meta_dbi, FLAT_DBLM_META_JSON_FORMAT_KEY, stored_json_format);
            } else {
                rc = dblm_catalog_meta_put(txn, meta_dbi, FLAT_DBLM_META_JSON_FORMAT_KEY, 0);
            }
        } else rc = frc;
    }
    if (rc == 0) {
        rc = dblm_catalog_meta_open_init(txn, meta_dbi);
        if (rc != 0) { open_error = "dblm.open.catalog_meta_corrupt"; }
    }
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_REBUILD_DBI_NAME, MDB_CREATE, &rebuild_dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_SETTINGS_DBI_NAME, MDB_CREATE, &keytag_settings_dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_POSTINGS_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &keytag_postings_dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_HASH_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &keytag_hash_dbi);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_RECORDS_DBI_NAME, MDB_CREATE, &keytag_records_dbi);
    if (rc == 0 && numeric_key_index) rc = mdb_dbi_open(txn, FLAT_DBLM_NUMERIC_INDEX_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &numeric_index_dbi);
    if (rc == 0) {
        MDB_val sk, sv, state_key, state_value;
        unsigned char numeric_state_byte = 1;
        unsigned char config[FLAT_DBLM_KEYTAG_SETTINGS_SIZE] = {'F','K','T','3',0,3,0,0};
        unsigned stored_mode = 0, stored_numeric = 0, settings_version = 0;
        int settings_found = 0;
        sk.mv_data = (void *)FLAT_DBLM_KEYTAG_SETTINGS_KEY;
        sk.mv_size = sizeof(FLAT_DBLM_KEYTAG_SETTINGS_KEY) - 1;
        rc = mdb_get(txn, keytag_settings_dbi, &sk, &sv);
        if (rc == 0) {
            if (sv.mv_size != sizeof config || ((const unsigned char *)sv.mv_data)[4] != 0 ||
                ((const unsigned char *)sv.mv_data)[6] > 1) {
                open_error = "dblm.open.key_tag_settings_corrupt"; rc = MDB_BAD_VALSIZE;
            } else if (memcmp(sv.mv_data, "FKT1", 4) == 0 && ((const unsigned char *)sv.mv_data)[5] == 1 && ((const unsigned char *)sv.mv_data)[7] == 0) {
                stored_mode = ((const unsigned char *)sv.mv_data)[6]; settings_version = 1; settings_found = 1;
            } else if (memcmp(sv.mv_data, "FKT2", 4) == 0 && ((const unsigned char *)sv.mv_data)[5] == 2 && ((const unsigned char *)sv.mv_data)[7] == 0) {
                stored_mode = ((const unsigned char *)sv.mv_data)[6]; settings_version = 2; settings_found = 1;
            } else if (memcmp(sv.mv_data, "FKT3", 4) == 0 && ((const unsigned char *)sv.mv_data)[5] == 3 && ((const unsigned char *)sv.mv_data)[7] <= 1) {
                stored_mode = ((const unsigned char *)sv.mv_data)[6]; stored_numeric = ((const unsigned char *)sv.mv_data)[7]; settings_version = 3; settings_found = 1;
            } else { open_error = "dblm.open.key_tag_settings_corrupt"; rc = MDB_BAD_VALSIZE; }
        } else if (rc == MDB_NOTFOUND) rc = 0;
        if (rc == 0 && stored_mode == 1u && key_tag_mode != 1u) { open_error = "dblm.open.key_tag_mode_mismatch"; rc = EINVAL; }
        if (rc == 0 && stored_numeric == 1u && numeric_key_index != 1u) { open_error = "dblm.open.numeric_key_index_mismatch"; rc = EINVAL; }
        if (rc == 0 && stored_mode != key_tag_mode && key_tag_mode == 1u) {
            MDB_cursor *kc = NULL; MDB_val kk, kv;
            rc = mdb_cursor_open(txn, dbi, &kc);
            if (rc == 0) rc = mdb_cursor_get(kc, &kk, &kv, MDB_FIRST);
            while (rc == 0) {
                FlatDblmKeySegments parsed; char key_error[128];
                if (!dblm_is_catalog_key(kk.mv_data, kk.mv_size) && flat_dblm_key_segments_parse((const char *)kk.mv_data, kk.mv_size, &parsed, key_error, sizeof key_error) != 0) {
                    snprintf(open_error_buf, sizeof open_error_buf, "%s", key_error); open_error = open_error_buf; rc = MDB_BAD_VALSIZE; break;
                }
                if (!dblm_is_catalog_key(kk.mv_data, kk.mv_size)) flat_dblm_key_segments_destroy(&parsed);
                rc = mdb_cursor_get(kc, &kk, &kv, MDB_NEXT);
            }
            if (kc) mdb_cursor_close(kc);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
        state_key.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_STATE_KEY;
        state_key.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_STATE_KEY) - 1;
        if (rc == 0 && numeric_key_index) {
            rc = mdb_get(txn, keytag_settings_dbi, &state_key, &state_value);
            if (rc == MDB_NOTFOUND) {
                /* Never publish READY merely because the DBI exists. The
                 * explicit numericIndexBuild operation will populate it. */
                numeric_state = 1u;
                state_value.mv_data = &numeric_state_byte; state_value.mv_size = 1;
                rc = mdb_put(txn, keytag_settings_dbi, &state_key, &state_value, 0);
            } else if (rc == 0 && state_value.mv_size == 1 && (*(const unsigned char *)state_value.mv_data == 1 || *(const unsigned char *)state_value.mv_data == 2)) {
                numeric_state = *(const unsigned char *)state_value.mv_data;
            } else if (rc == 0) { open_error = "dblm.open.numeric_index_state_corrupt"; rc = MDB_BAD_VALSIZE; }
        } else if (rc == 0) {
            numeric_state = 0;
        }
        if (rc == 0 && (!settings_found || settings_version != 3u || stored_mode != key_tag_mode || stored_numeric != numeric_key_index)) {
            config[6] = (unsigned char)key_tag_mode; config[7] = (unsigned char)numeric_key_index;
            sv.mv_data = config; sv.mv_size = sizeof config;
            rc = mdb_put(txn, keytag_settings_dbi, &sk, &sv, 0);
        }
        if (rc == 0 && !numeric_key_index) {
            rc = mdb_del(txn, keytag_settings_dbi, &state_key, NULL);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
    }
    if (rc == 0) {
        MDB_cursor *ic = NULL; MDB_val ik, iv;
        rc = mdb_cursor_open(txn, catalog_dbi, &ic);
        if (rc == 0) rc = mdb_cursor_get(ic, &ik, &iv, MDB_FIRST);
        while (rc == 0) {
            if (ik.mv_size == 0 || ik.mv_size > FLAT_DBLM_INDEX_NAME_MAX ||
                opened_index_count >= FLAT_DBLM_MAX_INDEXES) { rc = MDB_BAD_VALSIZE; break; }
            {
                FlatDblmIndexDef def; MDB_dbi idbi;
                if (dblm_index_catalog_decode(&iv, ik.mv_data, ik.mv_size, &def) != 0) { rc = MDB_BAD_VALSIZE; break; }
                if (def.ready) {
                    rc = mdb_dbi_open(txn, def.physical_name, 0, &idbi);
                    if (rc != 0) break;
                    snprintf(opened_index_names[opened_index_count], sizeof(opened_index_names[opened_index_count]), "%s", def.name);
                    snprintf(opened_index_physical_names[opened_index_count], sizeof(opened_index_physical_names[opened_index_count]), "%s", def.physical_name);
                    opened_index_dbis[opened_index_count++] = idbi;
                    if (keep_dbi_count < FLAT_DBLM_MAX_INDEXES * 4)
                        snprintf(keep_dbis[keep_dbi_count++], sizeof(keep_dbis[0]), "%s", def.physical_name);
                }
            }
            if (rc == 0) rc = mdb_cursor_get(ic, &ik, &iv, MDB_NEXT);
        }
        if (ic) mdb_cursor_close(ic);
        if (rc == MDB_NOTFOUND) rc = 0;
    }
    /* A process opening an environment with persisted rebuild metadata is
     * recovering an interrupted operation. Preserve all work, but mark it
     * PAUSED until the application explicitly calls indexRebuildStart(). */
    if (rc == 0) {
        MDB_cursor *rcur = NULL; MDB_val rk, rv;
        rc = mdb_cursor_open(txn, rebuild_dbi, &rcur);
        if (rc == 0) rc = mdb_cursor_get(rcur, &rk, &rv, MDB_FIRST);
        while (rc == 0) {
            if (!dblm_rebuild_meta_key_is_reserved(rk.mv_data, rk.mv_size)) {
                rebuild_journal_active++;
                unsigned char *copy;
                uint64_t generation;
                char shadow_name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
                char source_name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
                char delta_name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
                if (rv.mv_size < FLAT_DBLM_REBUILD_META_HEADER ||
                    ((unsigned char *)rv.mv_data)[0] != FLAT_DBLM_REBUILD_META_VERSION) { rc = MDB_BAD_VALSIZE; break; }
                generation = dblm_u64_decode((const unsigned char *)rv.mv_data + 3);
                snprintf(shadow_name, sizeof(shadow_name), FLAT_DBLM_INDEX_DBI_PREFIX "s%016llx", (unsigned long long)generation);
                snprintf(source_name, sizeof(source_name), FLAT_DBLM_INDEX_DBI_PREFIX "v%016llx", (unsigned long long)generation);
                snprintf(delta_name, sizeof(delta_name), FLAT_DBLM_INDEX_DBI_PREFIX "d%016llx", (unsigned long long)generation);
                if (keep_dbi_count + 3 > FLAT_DBLM_MAX_INDEXES * 4) { rc = MDB_BAD_VALSIZE; break; }
                snprintf(keep_dbis[keep_dbi_count++], sizeof(keep_dbis[0]), "%s", shadow_name);
                snprintf(keep_dbis[keep_dbi_count++], sizeof(keep_dbis[0]), "%s", source_name);
                snprintf(keep_dbis[keep_dbi_count++], sizeof(keep_dbis[0]), "%s", delta_name);
                copy = (unsigned char *)malloc(rv.mv_size);
                if (!copy) { rc = ENOMEM; break; }
                memcpy(copy, rv.mv_data, rv.mv_size); copy[2] = FLAT_DBLM_REBUILD_LIFE_PAUSED;
                rv.mv_data = copy;
                rc = mdb_cursor_put(rcur, &rk, &rv, MDB_CURRENT);
                free(copy);
                if (rc != 0) break;
            }
            rc = mdb_cursor_get(rcur, &rk, &rv, MDB_NEXT);
        }
        if (rcur) mdb_cursor_close(rcur);
        if (rc == MDB_NOTFOUND) rc = 0;
    }
    /* Remove abandoned internal index generations after a fresh process open.
     * No LMDB reader from the previous process can still hold these DBIs. */
    if (rc == 0) {
        MDB_cursor *oc = NULL; MDB_val ok, ov;
        char (*orphans)[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1] = NULL;
        size_t orphan_count = 0, orphan_capacity = 0, oi;
        rc = mdb_cursor_open(txn, dbi, &oc);
        if (rc == 0) rc = mdb_cursor_get(oc, &ok, &ov, MDB_FIRST);
        while (rc == 0) {
            if (ok.mv_size > FLAT_DBLM_INDEX_DBI_PREFIX_LEN &&
                ok.mv_size <= FLAT_DBLM_INDEX_DBI_NAME_MAX &&
                memcmp(ok.mv_data, FLAT_DBLM_INDEX_DBI_PREFIX, FLAT_DBLM_INDEX_DBI_PREFIX_LEN) == 0) {
                char candidate[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1]; int keep = 0;
                memcpy(candidate, ok.mv_data, ok.mv_size); candidate[ok.mv_size] = '\0';
                for (oi = 0; oi < keep_dbi_count; ++oi)
                    if (strcmp(candidate, keep_dbis[oi]) == 0) { keep = 1; break; }
                if (!keep) {
                    if (orphan_count == orphan_capacity) {
                        size_t next_capacity = orphan_capacity ? orphan_capacity * 2 : 8;
                        char (*next)[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1] =
                            (char (*)[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1])realloc(orphans, next_capacity * sizeof(*orphans));
                        if (!next) { rc = ENOMEM; break; }
                        orphans = next; orphan_capacity = next_capacity;
                    }
                    snprintf(orphans[orphan_count++], sizeof(orphans[0]), "%s", candidate);
                }
            }
            rc = mdb_cursor_get(oc, &ok, &ov, MDB_NEXT);
        }
        if (oc) mdb_cursor_close(oc);
        if (rc == MDB_NOTFOUND) rc = 0;
        for (oi = 0; rc == 0 && oi < orphan_count; ++oi) {
            MDB_dbi orphan_dbi;
            rc = mdb_dbi_open(txn, orphans[oi], 0, &orphan_dbi);
            if (rc == 0) rc = mdb_drop(txn, orphan_dbi, 1);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
        free(orphans);
        if (rc == 0) {
            MDB_val orphan_key; orphan_key.mv_data = (void *)"\0orphans"; orphan_key.mv_size = 8;
            rc = mdb_del(txn, rebuild_dbi, &orphan_key, NULL);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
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
        if (open_error) {
            if (err && err_sz) snprintf(err, err_sz, "%s", open_error);
            if (out_lmdb_code) *out_lmdb_code = 0;
        } else {
            dblm_error(err, err_sz, "open", rc);
            if (out_lmdb_code) *out_lmdb_code = rc;
        }
        return -1;
    }
    /* Register persisted READY index DBIs before publishing the shared
     * environment. Tracked transactions cannot start until state becomes READY. */
    for (i = 0; i < (int)opened_index_count; ++i) {
        int rrc = dblm_dbi_registry_register(&flat_dblm_global_envs[global_index],
                opened_index_physical_names[i], opened_index_dbis[i], 0);
        if (rrc != 0) {
            dblm_dbi_registry_clear_global(global_index, env);
            if (env) mdb_env_close(env);
            dblm_lock();
            if (flat_dblm_global_envs[global_index].state == 1)
                memset(&flat_dblm_global_envs[global_index], 0, sizeof flat_dblm_global_envs[global_index]);
            (void)flat_cond_broadcast(&flat_dblm_global_cond);
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.open.dbi_registry_memory");
            if (out_lmdb_code) *out_lmdb_code = rrc;
            return -1;
        }
    }
    dblm_lock();
    {
        FlatDblmGlobalEnv *g = &flat_dblm_global_envs[global_index];
        g->env = env; g->dbi = dbi; g->catalog_dbi = catalog_dbi; g->meta_dbi = meta_dbi; g->rebuild_dbi = rebuild_dbi;
        g->keytag_settings_dbi = keytag_settings_dbi;
        g->keytag_postings_dbi = keytag_postings_dbi;
        g->keytag_hash_dbi = keytag_hash_dbi;
        g->keytag_records_dbi = keytag_records_dbi;
        g->numeric_index_dbi = numeric_index_dbi;
        g->key_tag_mode = key_tag_mode;
        g->numeric_key_index = numeric_key_index;
        g->json_format = stored_json_format;
        g->numeric_index_state = numeric_state;
        g->index_count = opened_index_count;
        for (i = 0; i < (int)opened_index_count; ++i) {
            g->index_dbis[i] = opened_index_dbis[i];
            snprintf(g->index_names[i], sizeof(g->index_names[i]), "%s", opened_index_names[i]);
        }
        g->map_size = env_info.me_mapsize;
        g->requested_map_size = requested_map_size;
        g->query_max_candidates = query_max_candidates;
        g->query_max_bytes = query_max_bytes;
        g->rebuild_journal_max_entries = rebuild_journal_max_entries;
        g->rebuild_journal_max_bytes = rebuild_journal_max_bytes;
        g->rebuild_journal_active = rebuild_journal_active;
        g->refs = 1; g->state = 2;
        g->perf_diag_enabled = getenv("FLAT_DBLM_PERF_DIAG") &&
            strcmp(getenv("FLAT_DBLM_PERF_DIAG"), "1") == 0;
        if (flat_dblm_next_event_source_id == 0 || flat_dblm_next_event_source_id > UINT64_C(9007199254740991))
            flat_dblm_next_event_source_id = 1;
        g->event_source_id = flat_dblm_next_event_source_id++;
        g->resize_status[0] = '\0';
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
    rt->entries[local_slot].index_cache = index_cache;
    *out_id = id;
    dblm_runtime_register(rt);
    return 0;
}

int flat_dblm_open_ex_cache(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                            uint64_t query_max_candidates, uint64_t query_max_bytes,
                            uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                            unsigned key_tag_mode, unsigned numeric_key_index, unsigned index_cache,
                            uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code) {
    return flat_dblm_open_ex_cache_format(rt, path, map_size, query_max_candidates, query_max_bytes,
        rebuild_journal_max_entries, rebuild_journal_max_bytes, key_tag_mode, numeric_key_index,
        index_cache, 0u, out_id, err, err_sz, out_lmdb_code);
}

int flat_dblm_open_ex(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                      uint64_t query_max_candidates, uint64_t query_max_bytes,
                      uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                      unsigned key_tag_mode, unsigned numeric_key_index, uint32_t *out_id, char *err, size_t err_sz,
                      int *out_lmdb_code) {
    return flat_dblm_open_ex_cache_format(rt, path, map_size, query_max_candidates, query_max_bytes,
        rebuild_journal_max_entries, rebuild_journal_max_bytes, key_tag_mode, numeric_key_index,
        1u, 0u, out_id, err, err_sz, out_lmdb_code);
}

int flat_dblm_open(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                   uint64_t query_max_candidates, uint64_t query_max_bytes,
                   uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                   uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code) {
    return flat_dblm_open_ex(rt, path, map_size, query_max_candidates, query_max_bytes,
                             rebuild_journal_max_entries, rebuild_journal_max_bytes, 0u, 0u,
                             out_id, err, err_sz, out_lmdb_code);
}

static int dblm_is_catalog_key(const void *key, size_t key_len) {
    static const char reserved[] = FLAT_DBLM_CATALOG_DBI_NAME;
    static const char meta_reserved[] = FLAT_DBLM_META_DBI_NAME;
    static const char rebuild_reserved[] = FLAT_DBLM_REBUILD_DBI_NAME;
    static const char keytag_reserved[] = FLAT_DBLM_KEYTAG_SETTINGS_DBI_NAME;
    static const char keytag_postings_reserved[] = FLAT_DBLM_KEYTAG_POSTINGS_DBI_NAME;
    static const char keytag_hash_reserved[] = FLAT_DBLM_KEYTAG_HASH_DBI_NAME;
    static const char keytag_records_reserved[] = FLAT_DBLM_KEYTAG_RECORDS_DBI_NAME;
    static const char numeric_index_reserved[] = FLAT_DBLM_NUMERIC_INDEX_DBI_NAME;
    const char *s = (const char *)key;
    if (!key) return 0;
    if ((key_len == sizeof(reserved) - 1 ||
         (key_len == sizeof(reserved) && s[sizeof(reserved) - 1] == '\0')) &&
        memcmp(key, reserved, sizeof(reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(meta_reserved) - 1 ||
         (key_len == sizeof(meta_reserved) && s[sizeof(meta_reserved) - 1] == '\0')) &&
        memcmp(key, meta_reserved, sizeof(meta_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(rebuild_reserved) - 1 ||
         (key_len == sizeof(rebuild_reserved) && s[sizeof(rebuild_reserved) - 1] == '\0')) &&
        memcmp(key, rebuild_reserved, sizeof(rebuild_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(keytag_reserved) - 1 ||
         (key_len == sizeof(keytag_reserved) && s[sizeof(keytag_reserved) - 1] == '\0')) &&
        memcmp(key, keytag_reserved, sizeof(keytag_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(keytag_postings_reserved) - 1 ||
         (key_len == sizeof(keytag_postings_reserved) && s[sizeof(keytag_postings_reserved) - 1] == '\0')) &&
        memcmp(key, keytag_postings_reserved, sizeof(keytag_postings_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(keytag_hash_reserved) - 1 ||
         (key_len == sizeof(keytag_hash_reserved) && s[sizeof(keytag_hash_reserved) - 1] == '\0')) &&
        memcmp(key, keytag_hash_reserved, sizeof(keytag_hash_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(numeric_index_reserved) - 1 || (key_len == sizeof(numeric_index_reserved) && s[sizeof(numeric_index_reserved) - 1] == '\0')) && memcmp(key, numeric_index_reserved, sizeof(numeric_index_reserved) - 1) == 0) return 1;
    if ((key_len == sizeof(keytag_records_reserved) - 1 ||
         (key_len == sizeof(keytag_records_reserved) && s[sizeof(keytag_records_reserved) - 1] == '\0')) &&
        memcmp(key, keytag_records_reserved, sizeof(keytag_records_reserved) - 1) == 0) return 1;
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

static void dblm_keytag_u64_encode(uint64_t value, unsigned char out[8]) {
    unsigned i;
    for (i = 0; i < 8; ++i) out[7 - i] = (unsigned char)(value >> (i * 8));
}

static uint64_t dblm_keytag_u64_decode(const unsigned char in[8]) {
    uint64_t value = 0;
    unsigned i;
    for (i = 0; i < 8; ++i) value = (value << 8) | in[i];
    return value;
}

/* The dictionary uses a fixed-size 128-bit hash as its DUPSORT key, while
 * the full canonical tag lives in a normal DBI value. Hash collisions are
 * resolved by comparing the complete canonical bytes, never by trusting the
 * hash as an identity. */
static void dblm_keytag_hash(const unsigned char *data, size_t len, unsigned char out[16]) {
    uint64_t a = UINT64_C(14695981039346656037);
    uint64_t b = UINT64_C(7809847782465536322);
    size_t i;
    for (i = 0; i < len; ++i) {
        a ^= data[i]; a *= UINT64_C(1099511628211);
        b ^= (unsigned char)(data[i] + (unsigned char)i);
        b *= UINT64_C(14029467366897019727);
        b ^= b >> 29;
    }
    dblm_keytag_u64_encode(a, out);
    dblm_keytag_u64_encode(b, out + 8);
}

static int dblm_keytag_encode(const FlatDblmKeyTag *tag,
                              unsigned char **out_data, size_t *out_len) {
    size_t field_len, payload_len, total;
    unsigned char *data;
    if (!tag || !tag->field || !out_data || !out_len) return EINVAL;
    field_len = strlen(tag->field);
    if (tag->kind == FLAT_DBLM_TAG_BOOL) payload_len = 1;
    else if (tag->kind == FLAT_DBLM_TAG_INT) payload_len = 8;
    else if (tag->kind == FLAT_DBLM_TAG_STRING) {
        if (!tag->string_value) return EINVAL;
        payload_len = strlen(tag->string_value);
    } else return EINVAL;
    if (field_len > SIZE_MAX - 2 || payload_len > SIZE_MAX - 2 - field_len) return ENOMEM;
    total = 1 + field_len + 1 + payload_len;
    data = (unsigned char *)malloc(total ? total : 1);
    if (!data) return ENOMEM;
    data[0] = (unsigned char)tag->kind;
    memcpy(data + 1, tag->field, field_len);
    data[1 + field_len] = 0;
    if (tag->kind == FLAT_DBLM_TAG_BOOL) data[2 + field_len] = 1;
    else if (tag->kind == FLAT_DBLM_TAG_INT) {
        dblm_keytag_u64_encode((uint64_t)tag->integer_value, data + 2 + field_len);
    } else if (payload_len) memcpy(data + 2 + field_len, tag->string_value, payload_len);
    *out_data = data; *out_len = total;
    return 0;
}

static int dblm_keytag_find_id(MDB_txn *txn, FlatDblmGlobalEnv *global,
                               const unsigned char *canonical, size_t canonical_len,
                               const unsigned char hash[16], uint64_t *out_id,
                               int *out_found) {
    MDB_cursor *cursor = NULL;
    MDB_val hk, hv, rk, rv;
    int rc;
    *out_found = 0; *out_id = 0;
    rc = mdb_cursor_open(txn, global->keytag_hash_dbi, &cursor);
    if (rc != 0) return rc;
    hk.mv_data = (void *)hash; hk.mv_size = 16;
    rc = mdb_cursor_get(cursor, &hk, &hv, MDB_SET);
    while (rc == 0) {
        unsigned char id_bytes[8];
        uint64_t id;
        if (hv.mv_size != sizeof id_bytes) { rc = MDB_BAD_VALSIZE; break; }
        memcpy(id_bytes, hv.mv_data, sizeof id_bytes);
        id = dblm_keytag_u64_decode(id_bytes);
        rk.mv_data = id_bytes; rk.mv_size = sizeof id_bytes;
        rc = mdb_get(txn, global->keytag_records_dbi, &rk, &rv);
        if (rc != 0) break;
        if (rv.mv_size == canonical_len &&
            memcmp(rv.mv_data, canonical, canonical_len) == 0) {
            *out_found = 1; *out_id = id; rc = 0; break;
        }
        rc = mdb_cursor_get(cursor, &hk, &hv, MDB_NEXT_DUP);
    }
    if (rc == MDB_NOTFOUND) rc = 0;
    mdb_cursor_close(cursor);
    return rc;
}

static int dblm_keytag_get_or_create_id(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                       const unsigned char *canonical, size_t canonical_len,
                                       uint64_t *out_id) {
    unsigned char hash[16], id_bytes[8], next_bytes[8];
    MDB_val key, value;
    uint64_t id = 0, next_id;
    int found = 0, rc;
    dblm_keytag_hash(canonical, canonical_len, hash);
    rc = dblm_keytag_find_id(txn, global, canonical, canonical_len, hash, &id, &found);
    if (rc != 0) return rc;
    if (found) { *out_id = id; return 0; }
    key.mv_data = (void *)FLAT_DBLM_KEYTAG_NEXT_ID_KEY;
    key.mv_size = sizeof(FLAT_DBLM_KEYTAG_NEXT_ID_KEY) - 1;
    rc = mdb_get(txn, global->keytag_settings_dbi, &key, &value);
    if (rc == MDB_NOTFOUND) next_id = 1;
    else if (rc == 0 && value.mv_size == sizeof next_bytes)
        next_id = dblm_keytag_u64_decode((const unsigned char *)value.mv_data);
    else return rc == 0 ? MDB_BAD_VALSIZE : rc;
    if (!next_id || next_id == UINT64_MAX) return MDB_BAD_VALSIZE;
    id = next_id;
    dblm_keytag_u64_encode(id + 1, next_bytes);
    value.mv_data = next_bytes; value.mv_size = sizeof next_bytes;
    rc = mdb_put(txn, global->keytag_settings_dbi, &key, &value, 0);
    if (rc != 0) return rc;
    dblm_keytag_u64_encode(id, id_bytes);
    key.mv_data = id_bytes; key.mv_size = sizeof id_bytes;
    value.mv_data = (void *)canonical; value.mv_size = canonical_len;
    rc = mdb_put(txn, global->keytag_records_dbi, &key, &value, MDB_NOOVERWRITE);
    if (rc != 0) return rc;
    key.mv_data = hash; key.mv_size = sizeof hash;
    value.mv_data = id_bytes; value.mv_size = sizeof id_bytes;
    rc = mdb_put(txn, global->keytag_hash_dbi, &key, &value, MDB_NODUPDATA);
    if (rc != 0) return rc;
    *out_id = id;
    return 0;
}

static int dblm_keytag_backfill_ready_txn(MDB_txn *txn,
                                           FlatDblmGlobalEnv *global,
                                           int *out_ready);

static int dblm_numeric_index_update_segments(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                              const void *primary_key, size_t primary_len,
                                              const FlatDblmKeySegments *segments,
                                              int remove_postings) {
    size_t i;
    if (!global || !global->numeric_key_index || !segments || segments->opted_out || !segments->count)
        return 0;
    for (i = 0; i < segments->count; ++i) {
        const FlatDblmKeyTag *tag = &segments->tags[i];
        size_t field_len, key_len;
        unsigned char encoded[8];
        unsigned char *key_buf;
        MDB_val key, value;
        int rc;
        if (tag->kind != FLAT_DBLM_TAG_INT) continue;
        field_len = strlen(tag->field);
        if (field_len > SIZE_MAX - 9u) return MDB_BAD_VALSIZE;
        key_len = field_len + 1u + sizeof encoded;
        key_buf = (unsigned char *)malloc(key_len);
        if (!key_buf) return ENOMEM;
        memcpy(key_buf, tag->field, field_len);
        key_buf[field_len] = 0;
        flat_dblm_numeric_key_encode(tag->integer_value, encoded);
        memcpy(key_buf + field_len + 1u, encoded, sizeof encoded);
        key.mv_data = key_buf; key.mv_size = key_len;
        value.mv_data = (void *)primary_key; value.mv_size = primary_len;
        if (remove_postings) {
            rc = mdb_del(txn, global->numeric_index_dbi, &key, &value);
            if (rc == MDB_NOTFOUND) rc = 0;
        } else {
            rc = mdb_put(txn, global->numeric_index_dbi, &key, &value, MDB_NODUPDATA);
            if (rc == MDB_KEYEXIST) rc = 0;
        }
        free(key_buf);
        if (rc != 0) return rc;
    }
    return 0;
}

static int dblm_numeric_index_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                            const void *primary_key, size_t primary_len,
                                            int remove_postings) {
    FlatDblmKeySegments segments;
    int rc;
    if (!global || !global->numeric_key_index) return 0;
    if (flat_dblm_key_segments_parse((const char *)primary_key, primary_len,
                                     &segments, NULL, 0) != 0) return MDB_BAD_VALSIZE;
    rc = dblm_numeric_index_update_segments(txn, global, primary_key, primary_len,
                                            &segments, remove_postings);
    flat_dblm_key_segments_destroy(&segments);
    return rc;
}

static int dblm_keytag_update_segments(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                       const void *primary_key, size_t primary_len,
                                       const FlatDblmKeySegments *segments,
                                       int remove_postings) {
    size_t i;
    int rc = 0;
    if (!global || global->key_tag_mode != 1u || !segments ||
        segments->opted_out || !segments->count) return 0;
    for (i = 0; i < segments->count; ++i) {
        unsigned char *canonical = NULL, id_bytes[8];
        size_t canonical_len = 0;
        uint64_t id = 0;
        int found = 0;
        MDB_val posting_key, posting_value;
        rc = dblm_keytag_encode(&segments->tags[i], &canonical, &canonical_len);
        if (rc != 0) { rc = rc == ENOMEM ? ENOMEM : MDB_BAD_VALSIZE; break; }
        if (remove_postings) {
            unsigned char hash[16];
            dblm_keytag_hash(canonical, canonical_len, hash);
            rc = dblm_keytag_find_id(txn, global, canonical, canonical_len, hash, &id, &found);
            if (rc == 0 && found) {
                dblm_keytag_u64_encode(id, id_bytes);
                posting_key.mv_data = id_bytes; posting_key.mv_size = sizeof id_bytes;
                posting_value.mv_data = (void *)primary_key; posting_value.mv_size = primary_len;
                rc = mdb_del(txn, global->keytag_postings_dbi, &posting_key, &posting_value);
                if (rc == MDB_NOTFOUND) rc = 0;
            }
        } else {
            rc = dblm_keytag_get_or_create_id(txn, global, canonical, canonical_len, &id);
            if (rc == 0) {
                dblm_keytag_u64_encode(id, id_bytes);
                posting_key.mv_data = id_bytes; posting_key.mv_size = sizeof id_bytes;
                posting_value.mv_data = (void *)primary_key; posting_value.mv_size = primary_len;
                rc = mdb_put(txn, global->keytag_postings_dbi, &posting_key, &posting_value, MDB_NODUPDATA);
                if (rc == MDB_KEYEXIST) rc = 0;
            }
        }
        free(canonical);
        if (rc != 0) break;
    }
    if (rc == 0) rc = dblm_numeric_index_update_segments(txn, global, primary_key, primary_len,
                                                         segments, remove_postings);
    return rc;
}

static int dblm_keytag_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                     const void *primary_key, size_t primary_len,
                                     int remove_postings) {
    FlatDblmKeySegments segments;
    int rc;
    if (!global || global->key_tag_mode != 1u) return 0;
    if (flat_dblm_key_segments_parse((const char *)primary_key, primary_len,
                                     &segments, NULL, 0) != 0)
        return MDB_BAD_VALSIZE;
    rc = dblm_keytag_update_segments(txn, global, primary_key, primary_len,
                                     &segments, remove_postings);
    flat_dblm_key_segments_destroy(&segments);
    return rc;
}

typedef struct DblmJsonDocument {
    FlatStringPool *pool;
    FlatCollectionPool *coll;
    FlatValue value;
    int valid;
} DblmJsonDocument;

static int dblm_json_document_init(DblmJsonDocument *doc, const void *json, size_t json_len);
static int dblm_json_document_init_strict(DblmJsonDocument *doc, const void *json, size_t json_len);
static void dblm_json_document_destroy(DblmJsonDocument *doc);

static int dblm_index_update_record_ex(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                      FlatDblmTransaction *tx_owner, int use_global_cache,
                                      const void *primary_key, size_t primary_len,
                                      MDB_val *old_record, int *old_lookup_done,
                                      int *old_found,
                                      const void *new_value, size_t new_len,
                                      const void *new_storage_value, size_t new_storage_len,
                                      const DblmJsonDocument *new_doc_input);
static int dblm_index_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                   FlatDblmTransaction *tx_owner, int use_global_cache,
                                   const void *primary_key, size_t primary_len,
                                   const void *old_value, size_t old_len,
                                   const void *new_value, size_t new_len);

int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v, old;
    int explicit_txn = 0, rc, have_old = 0, old_lookup_done = 0, have_key_segments = 0;
    int keytags_ready = 0;
    DblmJsonDocument new_doc;
    int new_doc_ready = 0;
    uint8_t *binary_value = NULL;
    const void *stored_value = value;
    size_t stored_value_len = value_len;
    FlatDblmKeySegments key_segments;
    FlatDblmTransaction *tx_owner = NULL;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (global->json_format == 2u) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.set.json_format_unsupported");
        return -1;
    }
    /* '*' is reserved for DBLM query/selector syntax and may never be stored
     * as part of a primary key. Keep this check write-only so legacy records
     * can still be read or deleted during a later migration if necessary. */
    if (key && key_len && memchr(key, '*', key_len) != NULL) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.wildcard_reserved");
        return -1;
    }
    if ((!value && value_len) ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    memset(&key_segments, 0, sizeof(key_segments));
    memset(&new_doc, 0, sizeof(new_doc));
    if (global->key_tag_mode == 1u) {
        if (flat_dblm_key_segments_parse((const char *)key, key_len,
                                         &key_segments, err, err_sz) != 0)
            return -1;
        have_key_segments = 1;
    }
    if (explicit_txn) {
        tx_owner = dblm_transaction_for(rt, id, task_id, err, err_sz);
        if (!tx_owner) { if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments); return -1; }
    }
    if (global->json_format == 1u) {
        if (dblm_json_document_init_strict(&new_doc, value, value_len) != 0 || !new_doc.valid) {
            dblm_json_document_destroy(&new_doc);
            if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
            if (err && err_sz) snprintf(err, err_sz, "dblm.set.invalid_json");
            return -1;
        }
        new_doc_ready = 1;
        if (flat_dblm_bjson_encode(&new_doc.value, new_doc.pool, new_doc.coll,
                                   &binary_value, &stored_value_len) != 0) {
            dblm_json_document_destroy(&new_doc);
            if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
            if (err && err_sz) snprintf(err, err_sz, "dblm.set.binary_encode");
            return -1;
        }
        stored_value = binary_value;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    /* Key Tags need to know whether this is an overwrite because their
     * postings are derived from the immutable primary key. Without Key Tags,
     * the secondary-index updater performs the old-value lookup only when at
     * least one READY index actually needs maintenance. */
    if (global->key_tag_mode == 1u) {
        rc = mdb_get(txn, global->dbi, &k, &old);
        old_lookup_done = 1;
        if (rc == 0) have_old = 1;
        else if (rc != MDB_NOTFOUND) goto fail_txn;
    }
    if (have_old && have_key_segments) {
        rc = dblm_keytag_backfill_ready_txn(txn, global, &keytags_ready);
        if (rc != 0) goto fail_txn;
    }
    rc = dblm_index_update_record_ex(txn, global, tx_owner,
                                     !explicit_txn && dblm_handle_index_cache(rt, id), key, key_len,
                                     &old, &old_lookup_done, &have_old,
                                     value, value_len,
                                     global->json_format == 1u ? stored_value : NULL,
                                     global->json_format == 1u ? stored_value_len : 0,
                                     new_doc_ready ? &new_doc : NULL);
    if (rc != 0) goto fail_txn;
    /* Key Tags are derived from the immutable primary key, not the JSON value.
     * Once backfill is READY, every existing key has its postings and an
     * overwrite must not repeat dictionary/hash lookups. While backfill is
     * absent or in progress, keep updating so a cursor that already passed
     * this key cannot leave it without postings. */
    if ((!have_old || !keytags_ready ||
         (global->numeric_key_index && global->numeric_index_state != 2u)) && have_key_segments) {
        rc = dblm_keytag_update_segments(txn, global, key, key_len,
                                         &key_segments, 0);
        if (rc != 0) goto fail_txn;
    }
    v.mv_size = stored_value_len; v.mv_data = (void *)stored_value;
    rc = mdb_put(txn, global->dbi, &k, &v, 0);
    if (rc != 0) goto fail_txn;
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
    free(binary_value);
    if (new_doc_ready) dblm_json_document_destroy(&new_doc);
    return 0;
fail_txn:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
fail:
    if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
    free(binary_value);
    if (new_doc_ready) dblm_json_document_destroy(&new_doc);
    if (rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT) { if (err && err_sz) snprintf(err, err_sz, "dblm.rebuild.journal_limit"); }
    else if (rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long"); }
    else dblm_error(err, err_sz, "set", rc);
    if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
    if (out_lmdb_code) *out_lmdb_code = (rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT || rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) ? 0 : rc;
    return -1;
}

int flat_dblm_set_flj1(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       const void *key, size_t key_len,
                       const void *journal_value, size_t journal_len,
                       const void *flj1, size_t flj1_len,
                       const FlatValue *tree_root, FlatStringPool *tree_pool,
                       FlatCollectionPool *tree_coll,
                       char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v, old;
    int explicit_txn = 0, rc, have_old = 0, old_lookup_done = 0, have_key_segments = 0;
    int keytags_ready = 0;
    DblmJsonDocument index_doc;
    int index_doc_ready = 0;
    const void *stored_value = flj1;
    size_t stored_value_len = flj1_len;
    FlatDblmKeySegments key_segments;
    FlatDblmTransaction *tx_owner = NULL;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (global->json_format != 1u) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.set_flj1.json_format");
        return -1;
    }
    if (key && key_len && memchr(key, '*', key_len) != NULL) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.key.wildcard_reserved");
        return -1;
    }
    if ((!flj1 && flj1_len) || flj1_len == 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    memset(&key_segments, 0, sizeof(key_segments));
    memset(&index_doc, 0, sizeof(index_doc));
    if (global->key_tag_mode == 1u) {
        if (flat_dblm_key_segments_parse((const char *)key, key_len,
                                         &key_segments, err, err_sz) != 0)
            return -1;
        have_key_segments = 1;
    }
    if (explicit_txn) {
        tx_owner = dblm_transaction_for(rt, id, task_id, err, err_sz);
        if (!tx_owner) { if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments); return -1; }
    }
    if (tree_root && tree_pool && tree_coll) {
        index_doc.pool = tree_pool;
        index_doc.coll = tree_coll;
        index_doc.value = *tree_root;
        index_doc.valid = 1;
        index_doc_ready = 1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }
    if (global->key_tag_mode == 1u) {
        rc = mdb_get(txn, global->dbi, &k, &old);
        old_lookup_done = 1;
        if (rc == 0) have_old = 1;
        else if (rc != MDB_NOTFOUND) goto fail_txn;
    }
    if (have_old && have_key_segments) {
        rc = dblm_keytag_backfill_ready_txn(txn, global, &keytags_ready);
        if (rc != 0) goto fail_txn;
    }
    rc = dblm_index_update_record_ex(txn, global, tx_owner,
                                     !explicit_txn && dblm_handle_index_cache(rt, id), key, key_len,
                                     &old, &old_lookup_done, &have_old,
                                     journal_value, journal_len,
                                     stored_value, stored_value_len,
                                     index_doc_ready ? &index_doc : NULL);
    if (rc != 0) goto fail_txn;
    if ((!have_old || !keytags_ready ||
         (global->numeric_key_index && global->numeric_index_state != 2u)) && have_key_segments) {
        rc = dblm_keytag_update_segments(txn, global, key, key_len,
                                         &key_segments, 0);
        if (rc != 0) goto fail_txn;
    }
    v.mv_size = stored_value_len; v.mv_data = (void *)stored_value;
    rc = mdb_put(txn, global->dbi, &k, &v, 0);
    if (rc != 0) goto fail_txn;
    if (!explicit_txn) {
        rc = mdb_txn_commit(txn);
        if (rc != 0) goto fail;
    }
    if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
    return 0;
fail_txn:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
fail:
    if (have_key_segments) flat_dblm_key_segments_destroy(&key_segments);
    if (rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT) { if (err && err_sz) snprintf(err, err_sz, "dblm.rebuild.journal_limit"); }
    else if (rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long"); }
    else dblm_error(err, err_sz, "set_flj1", rc);
    if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
    if (out_lmdb_code) *out_lmdb_code = (rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT || rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) ? 0 : rc;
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

static int dblm_get_profile_noop_callback(const void *value, size_t value_len, void *user) {
    (void)value;
    (void)value_len;
    (void)user;
    return 0;
}

int flat_dblm_get_view(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       const void *key, size_t key_len,
                       FlatDblmValueViewCallback callback, void *user,
                       int *out_found, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_val k, v;
    int explicit_txn = 0, rc;
    int profile = 0;
    const char *profile_env = getenv("FLAT_DBLM_GET_PROFILE");
    uint64_t p0 = 0, p1 = 0, p2 = 0, p3 = 0, p5 = 0, p6 = 0, p7 = 0;
    if (profile_env && profile_env[0] && profile_env[0] != '0') {
        profile = 1;
        p0 = dblm_perf_now_ns();
    }
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_found) *out_found = 0;
    if (!callback || !out_found ||
        dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0 ||
        dblm_validate_key(global ? global->env : NULL, key, key_len, &k, err, err_sz) != 0)
        return -1;
    if (profile) p1 = dblm_perf_now_ns();
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    if (profile) p2 = dblm_perf_now_ns();
    rc = mdb_get(txn, global->dbi, &k, &v);
    if (profile) p3 = dblm_perf_now_ns();
    if (rc == MDB_NOTFOUND) {
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    if (rc != 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        goto fail;
    }
    /* Diagnostic control: same indirect-call boundary, but no serialization.
     * It runs only with profiling enabled and its time is reported separately. */
    if (profile) {
        volatile FlatDblmValueViewCallback control_callback = dblm_get_profile_noop_callback;
        (void)control_callback(v.mv_data, v.mv_size, NULL);
        p5 = dblm_perf_now_ns();
    }
    /* Do not let the LMDB-backed pointer escape this callback. */
    if (callback(v.mv_data, v.mv_size, user) != 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        if (err && err_sz) snprintf(err, err_sz, "dblm.get.view_callback");
        return -1;
    }
    if (profile) p6 = dblm_perf_now_ns();
    *out_found = 1;
    if (!explicit_txn) mdb_txn_abort(txn);
    if (profile) {
        p7 = dblm_perf_now_ns();
        fprintf(stderr, "DBLM-GET-PROFILE|layer=runtime|format=1|explicit_txn=%d|resolve_validate_ns=%llu|txn_begin_ns=%llu|mdb_get_ns=%llu|callback_control_ns=%llu|callback_ns=%llu|txn_end_ns=%llu\n",
            explicit_txn,
            (unsigned long long)(p1 - p0),
            (unsigned long long)(p2 - p1),
            (unsigned long long)(p3 - p2),
            (unsigned long long)(p5 - p3),
            (unsigned long long)(p6 - p5),
            (unsigned long long)(p7 - p6));
    }
    return 0;
fail:
    dblm_error(err, err_sz, "get_view", rc);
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
    rc = dblm_index_update_record(txn, global, tx_owner,
                                  !explicit_txn && dblm_handle_index_cache(rt, id),
                                  key, key_len, old.mv_data, old.mv_size, NULL, 0);
    if (rc != 0) goto fail_txn;
    rc = dblm_keytag_update_record(txn, global, key, key_len, 1);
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
    if (rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT) { if (err && err_sz) snprintf(err, err_sz, "dblm.rebuild.journal_limit"); }
    else dblm_error(err, err_sz, "del", rc);
    if (out_lmdb_code) *out_lmdb_code = rc == DBLM_ERR_REBUILD_JOURNAL_LIMIT ? 0 : rc;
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

int flat_dblm_storage_stats(FlatDblmRuntime *rt, uint32_t id,
                            FlatDblmStorageStats *out,
                            char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_envinfo info;
    MDB_stat env_stat;
    struct stat file_stat;
    char data_path[FLAT_DBLM_PATH_MAX + 16];
    uint64_t pages;
    int rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !out) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.storageStats.handle");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    rc = mdb_env_info(global->env, &info);
    if (rc == 0) rc = mdb_env_stat(global->env, &env_stat);
    if (rc == 0) {
        int n = snprintf(data_path, sizeof data_path, "%s/%s", global->path, "data.mdb");
        if (n < 0 || (size_t)n >= sizeof data_path || stat(data_path, &file_stat) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.storageStats.file");
            return -1;
        }
    }
    if (rc != 0) {
        dblm_error(err, err_sz, "storageStats", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    out->map_size = (uint64_t)info.me_mapsize;
    out->data_file_bytes = file_stat.st_size < 0 ? 0 : (uint64_t)file_stat.st_size;
    out->page_size = (uint64_t)env_stat.ms_psize;
    out->last_page = (uint64_t)info.me_last_pgno;
    out->last_txn_id = (uint64_t)info.me_last_txnid;
    out->max_readers = (uint64_t)info.me_maxreaders;
    out->num_readers = (uint64_t)info.me_numreaders;
    out->main_branch_pages = (uint64_t)env_stat.ms_branch_pages;
    out->main_leaf_pages = (uint64_t)env_stat.ms_leaf_pages;
    out->main_overflow_pages = (uint64_t)env_stat.ms_overflow_pages;
    out->main_entries = (uint64_t)env_stat.ms_entries;
    pages = out->last_page == UINT64_MAX ? UINT64_MAX : out->last_page + 1;
    if (out->page_size && pages > UINT64_MAX / out->page_size)
        out->used_bytes = UINT64_MAX;
    else
        out->used_bytes = pages * out->page_size;
    out->free_map_bytes = out->map_size > out->used_bytes ?
                          out->map_size - out->used_bytes : 0;
    return 0;
}


int flat_dblm_keytag_stats(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           FlatDblmKeyTagStats *out,
                           char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *records = NULL, *postings = NULL;
    MDB_stat stat;
    MDB_val key, value, primary, primary_value;
    int explicit_txn = 0, rc = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!out || dblm_resolve(rt, id, task_id, 0, &global, &txn,
                             &explicit_txn, err, err_sz) != 0) return -1;
    if (global->key_tag_mode != 1u) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagStats.mode_disabled");
        return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    out->key_tag_mode = global->key_tag_mode;
    rc = mdb_stat(txn, global->keytag_records_dbi, &stat);
    if (rc != 0) goto fail;
    out->tag_records = (uint64_t)stat.ms_entries;
    rc = mdb_stat(txn, global->keytag_hash_dbi, &stat);
    if (rc != 0) goto fail;
    out->hash_entries = (uint64_t)stat.ms_entries;
    rc = mdb_stat(txn, global->keytag_postings_dbi, &stat);
    if (rc != 0) goto fail;
    out->posting_entries = (uint64_t)stat.ms_entries;

    /* Count dictionary records with no posting list. This is diagnostic only;
     * it does not mutate or repair the persistent dictionary. */
    rc = mdb_cursor_open(txn, global->keytag_records_dbi, &records);
    if (rc != 0) goto fail;
    rc = mdb_cursor_open(txn, global->keytag_postings_dbi, &postings);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(records, &key, &value, MDB_FIRST);
    while (rc == 0) {
        MDB_val posting_key, posting_value;
        posting_key.mv_data = key.mv_data;
        posting_key.mv_size = key.mv_size;
        {
            int prc = mdb_cursor_get(postings, &posting_key, &posting_value, MDB_SET);
            if (prc == MDB_NOTFOUND) out->tags_without_postings++;
            else if (prc != 0) { rc = prc; goto fail; }
        }
        rc = mdb_cursor_get(records, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;

    /* Count postings whose primary key no longer exists. */
    rc = mdb_cursor_get(postings, &key, &value, MDB_FIRST);
    while (rc == 0) {
        primary.mv_data = value.mv_data;
        primary.mv_size = value.mv_size;
        {
            int prc = mdb_get(txn, global->dbi, &primary, &primary_value);
            if (prc == MDB_NOTFOUND) out->orphan_postings++;
            else if (prc != 0) { rc = prc; goto fail; }
        }
        rc = mdb_cursor_get(postings, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(records); records = NULL;
    mdb_cursor_close(postings); postings = NULL;
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    if (records) mdb_cursor_close(records);
    if (postings) mdb_cursor_close(postings);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "keyTagStats", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_keytag_prune(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           FlatDblmKeyTagPruneResult *out,
                           char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *postings = NULL, *records = NULL, *hashes = NULL;
    MDB_val key, value, lookup_key, lookup_value, primary, primary_value;
    int explicit_txn = 0, rc = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!out || dblm_resolve(rt, id, task_id, 1, &global, &txn,
                             &explicit_txn, err, err_sz) != 0) return -1;
    if (!global || global->key_tag_mode != 1u) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagPrune.mode_disabled");
        return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, 0, &txn);
        if (rc != 0) goto fail;
    }

    /* First remove postings whose primary record or dictionary record no
     * longer exists. All checks and deletes share one write snapshot. */
    rc = mdb_cursor_open(txn, global->keytag_postings_dbi, &postings);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(postings, &key, &value, MDB_FIRST);
    while (rc == 0) {
        int missing_primary, missing_tag;
        if (key.mv_size != 8) { rc = MDB_BAD_VALSIZE; goto fail; }
        lookup_key = key;
        missing_tag = mdb_get(txn, global->keytag_records_dbi, &lookup_key, &lookup_value);
        if (missing_tag != 0 && missing_tag != MDB_NOTFOUND) { rc = missing_tag; goto fail; }
        primary = value;
        missing_primary = mdb_get(txn, global->dbi, &primary, &primary_value);
        if (missing_primary != 0 && missing_primary != MDB_NOTFOUND) { rc = missing_primary; goto fail; }
        if (missing_tag == MDB_NOTFOUND || missing_primary == MDB_NOTFOUND) {
            rc = mdb_cursor_del(postings, 0);
            if (rc != 0) goto fail;
            out->orphan_postings_removed++;
        }
        rc = mdb_cursor_get(postings, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(postings); postings = NULL;

    /* Dictionary records without any remaining posting are no longer useful.
     * Remove their exact hash->ID pair before deleting the canonical record. */
    rc = mdb_cursor_open(txn, global->keytag_records_dbi, &records);
    if (rc != 0) goto fail;
    rc = mdb_cursor_open(txn, global->keytag_postings_dbi, &postings);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(records, &key, &value, MDB_FIRST);
    while (rc == 0) {
        unsigned char hash[16], id_bytes[8];
        int prc;
        if (key.mv_size != sizeof id_bytes) { rc = MDB_BAD_VALSIZE; goto fail; }
        memcpy(id_bytes, key.mv_data, sizeof id_bytes);
        lookup_key.mv_data = id_bytes;
        lookup_key.mv_size = sizeof id_bytes;
        prc = mdb_cursor_get(postings, &lookup_key, &lookup_value, MDB_SET);
        if (prc == MDB_NOTFOUND) {
            MDB_val hash_key, hash_value;
            dblm_keytag_hash((const unsigned char *)value.mv_data, value.mv_size, hash);
            hash_key.mv_data = hash; hash_key.mv_size = sizeof hash;
            hash_value.mv_data = id_bytes; hash_value.mv_size = sizeof id_bytes;
            prc = mdb_del(txn, global->keytag_hash_dbi, &hash_key, &hash_value);
            if (prc == 0) out->hash_entries_removed++;
            else if (prc != MDB_NOTFOUND) { rc = prc; goto fail; }
            rc = mdb_cursor_del(records, 0);
            if (rc != 0) goto fail;
            out->dictionary_records_removed++;
        } else if (prc != 0) {
            rc = prc; goto fail;
        }
        rc = mdb_cursor_get(records, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(postings); postings = NULL;
    mdb_cursor_close(records); records = NULL;

    /* Sweep stale hash entries as a final consistency pass. A hash entry is
     * valid only when its ID exists and the canonical bytes hash back to the
     * exact 128-bit key. */
    rc = mdb_cursor_open(txn, global->keytag_hash_dbi, &hashes);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(hashes, &key, &value, MDB_FIRST);
    while (rc == 0) {
        unsigned char expected_hash[16];
        int rrc;
        if (key.mv_size != sizeof expected_hash || value.mv_size != 8) {
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        lookup_key = value;
        rrc = mdb_get(txn, global->keytag_records_dbi, &lookup_key, &lookup_value);
        if (rrc != 0 && rrc != MDB_NOTFOUND) { rc = rrc; goto fail; }
        if (rrc == MDB_NOTFOUND) {
            rc = mdb_cursor_del(hashes, 0);
            if (rc != 0) goto fail;
            out->hash_entries_removed++;
        } else {
            dblm_keytag_hash((const unsigned char *)lookup_value.mv_data,
                             lookup_value.mv_size, expected_hash);
            if (memcmp(expected_hash, key.mv_data, sizeof expected_hash) != 0) {
                rc = mdb_cursor_del(hashes, 0);
                if (rc != 0) goto fail;
                out->hash_entries_removed++;
            }
        }
        rc = mdb_cursor_get(hashes, &key, &value, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(hashes); hashes = NULL;

    if (!explicit_txn) {
        rc = mdb_txn_commit(txn); txn = NULL;
        if (rc != 0) goto fail;
    }
    return 0;
fail:
    if (postings) mdb_cursor_close(postings);
    if (records) mdb_cursor_close(records);
    if (hashes) mdb_cursor_close(hashes);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (out_lmdb_code) *out_lmdb_code = rc;
    dblm_error(err, err_sz, "keyTagPrune", rc);
    return -1;
}

static int dblm_force_prepare_tombstones(FlatDblmRuntime *rt, int global_index,
                                         FlatDblmInvalidatedHandle **out_pending) {
    FlatDblmInvalidatedHandle *pending = NULL;
    unsigned i;
    for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i) {
        FlatDblmCursor *cur = &rt->cursors[i];
        if (cur->id && cur->global_index == global_index) {
            FlatDblmInvalidatedHandle *item = (FlatDblmInvalidatedHandle *)malloc(sizeof *item);
            if (!item) { dblm_invalidated_free(pending); return -1; }
            item->id = cur->id; item->kind = 2; item->next = pending; pending = item;
        }
    }
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) {
        FlatDblmTransaction *tx = &rt->transactions[i];
        if (tx->id && tx->global_index == global_index) {
            FlatDblmInvalidatedHandle *item = (FlatDblmInvalidatedHandle *)malloc(sizeof *item);
            if (!item) { dblm_invalidated_free(pending); return -1; }
            item->id = tx->id; item->kind = 1; item->next = pending; pending = item;
        }
    }
    *out_pending = pending;
    return 0;
}

static int dblm_force_abort_env_transactions(int global_index, char *err, size_t err_sz) {
    FlatDblmRuntime *rt;
    FlatDblmInvalidatedHandle **pending = NULL;
    size_t runtime_count = 0, runtime_index = 0;
    unsigned i;
    unsigned known_txns = 0;
    int rc = -1;

    /* The force gate freezes DBLM native calls and runtime destruction. Verify
     * that every tracked transaction belongs to a registered runtime before
     * changing anything; otherwise fail without partially aborting the set. */
    dblm_lock();
    for (rt = flat_dblm_runtime_list; rt; rt = rt->registry_next) {
        runtime_count++;
        for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) {
            FlatDblmTransaction *tx = &rt->transactions[i];
            if (tx->id && tx->txn && tx->global_index == global_index) {
                known_txns++;
                /* LMDB write transactions remain thread-affine even with
                 * MDB_NOTLS. Never abort one from a foreign OS thread. */
                if (!tx->readonly && !dblm_same_thread(tx->owner_thread, dblm_current_thread())) {
                    dblm_unlock();
                    if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.thread_busy");
                    return -1;
                }
            }
        }
        for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i)
            if (rt->cursors[i].id && rt->cursors[i].owns_txn && rt->cursors[i].txn &&
                rt->cursors[i].global_index == global_index) known_txns++;
    }
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS ||
        flat_dblm_global_envs[global_index].state != 2 ||
        flat_dblm_global_envs[global_index].active_txns != known_txns) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.busy");
        return -1;
    }
    dblm_unlock();
    if (runtime_count) {
        pending = (FlatDblmInvalidatedHandle **)calloc(runtime_count, sizeof *pending);
        if (!pending) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.memory");
            return -1;
        }
    }
    for (rt = flat_dblm_runtime_list; rt; rt = rt->registry_next) {
        if (dblm_force_prepare_tombstones(rt, global_index, &pending[runtime_index]) != 0) {
            for (i = 0; i < runtime_count; ++i) dblm_invalidated_free(pending[i]);
            free(pending);
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.memory");
            return -1;
        }
        runtime_index++;
    }

    runtime_index = 0;
    for (rt = flat_dblm_runtime_list; rt; rt = rt->registry_next) {
        FlatDblmInvalidatedHandle *items = pending[runtime_index++];
        if (items) {
            FlatDblmInvalidatedHandle *tail = items;
            while (tail->next) tail = tail->next;
            tail->next = rt->invalidated_handles;
            rt->invalidated_handles = items;
        }
        /* Close cursors first: explicit cursors detach from their transaction,
         * while DB-owned cursors also abort their private read transaction. */
        for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i) {
            FlatDblmCursor *cur = &rt->cursors[i];
            if (cur->id && cur->global_index == global_index)
                dblm_cursor_clear(rt, (int)i);
        }
        for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) {
            FlatDblmTransaction *tx = &rt->transactions[i];
            if (tx->id && tx->global_index == global_index) {
                int slot = (int)i;
                if (tx->txn) mdb_txn_abort((MDB_txn *)tx->txn);
                tx->txn = NULL;
                dblm_tx_clear(rt, slot);
            }
        }
    }
    free(pending);

    dblm_lock();
    if (global_index >= 0 && global_index < FLAT_DBLM_GLOBAL_ENVS &&
        flat_dblm_global_envs[global_index].state == 2 &&
        flat_dblm_global_envs[global_index].active_txns == 0) rc = 0;
    dblm_unlock();
    if (rc != 0 && err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.busy");
    return rc;
}

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
static uint64_t dblm_monotonic_ms(void) {
#if defined(_WIN32)
    return (uint64_t)GetTickCount64();
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * UINT64_C(1000) + (uint64_t)now.tv_nsec / UINT64_C(1000000);
#endif
}
#endif

static int dblm_task_owns_active_txn(FlatDblmRuntime *rt, int global_index,
                                     uint64_t task_id) {
    unsigned i;
    if (!rt) return 0;
    for (i = 0; i < FLAT_DBLM_MAX_TRANSACTIONS; ++i) {
        FlatDblmTransaction *tx = &rt->transactions[i];
        if (tx->id && tx->txn && tx->global_index == global_index &&
            tx->owner_task_id == task_id &&
            dblm_same_thread(tx->owner_thread, dblm_current_thread())) return 1;
    }
    for (i = 0; i < FLAT_DBLM_MAX_CURSORS; ++i) {
        FlatDblmCursor *cur = &rt->cursors[i];
        if (cur->id && cur->txn && cur->global_index == global_index &&
            cur->owner_task_id == task_id &&
            dblm_same_thread(cur->owner_thread, dblm_current_thread())) return 1;
    }
    return 0;
}

static int dblm_map_grow_impl(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                              uint64_t new_map_size, unsigned mode, uint32_t timeout_ms,
                              char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_envinfo info;
    int slot, global_index, rc;
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    uint64_t started_ms = 0;
    int wait_rc;
#endif
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !new_map_size || new_map_size > (uint64_t)SIZE_MAX ||
        (uint64_t)(mdb_size_t)new_map_size != new_map_size || mode > 2 ||
        (mode != 2 && timeout_ms != 0)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.args");
        return -1;
    }
    slot = dblm_local_slot(rt, id);
    if (slot < 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.handle");
        return -1;
    }
    global_index = rt->entries[slot].global_index;

    dblm_lock();
    if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS ||
        flat_dblm_global_envs[global_index].state != 2 ||
        flat_dblm_global_envs[global_index].env != global->env) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.handle");
        return -1;
    }
    if (new_map_size < (uint64_t)flat_dblm_global_envs[global_index].map_size) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.not_larger");
        return -1;
    }
    if (new_map_size == (uint64_t)flat_dblm_global_envs[global_index].map_size) {
        dblm_unlock();
        return 0;
    }

    if (mode == 1) {
        dblm_unlock();
        if (dblm_force_gate_begin(err, err_sz) != 0) return -1;
        if (dblm_force_abort_env_transactions(global_index, err, err_sz) != 0) {
            dblm_force_gate_end();
            return -1;
        }
        dblm_lock();
        if (global_index < 0 || global_index >= FLAT_DBLM_GLOBAL_ENVS ||
            flat_dblm_global_envs[global_index].state != 2 ||
            flat_dblm_global_envs[global_index].env != global->env ||
            flat_dblm_global_envs[global_index].active_txns != 0) {
            dblm_unlock();
            dblm_force_gate_end();
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.force.busy");
            return -1;
        }
        rc = mdb_env_set_mapsize(global->env, (mdb_size_t)new_map_size);
        if (rc == 0) rc = mdb_env_info(global->env, &info);
        if (rc == 0) flat_dblm_global_envs[global_index].map_size = info.me_mapsize;
        dblm_unlock();
        dblm_force_gate_end();
        if (rc != 0) {
            dblm_error(err, err_sz, "mapGrow", rc);
            if (out_lmdb_code) *out_lmdb_code = rc;
            return -1;
        }
        return 0;
    }

    if (flat_dblm_global_envs[global_index].active_txns != 0) {
        if (mode == 0) {
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.busy");
            return -1;
        }
        if (dblm_task_owns_active_txn(rt, global_index, task_id)) {
            dblm_unlock();
            if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.self_busy");
            return -1;
        }
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.wait.unsupported");
        return -1;
#else
        if (timeout_ms) started_ms = dblm_monotonic_ms();
        while (flat_dblm_global_envs[global_index].active_txns != 0) {
            if (timeout_ms) {
                uint64_t now = dblm_monotonic_ms();
                uint64_t elapsed = now >= started_ms ? now - started_ms : 0;
                uint64_t remaining;
                if (elapsed >= timeout_ms) {
                    dblm_unlock();
                    if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.timeout");
                    return -1;
                }
                remaining = (uint64_t)timeout_ms - elapsed;
                wait_rc = flat_cond_timedwait(&flat_dblm_global_cond,
                                              &flat_dblm_global_mutex,
                                              (uint32_t)remaining);
                if (wait_rc == 1 &&
                    flat_dblm_global_envs[global_index].active_txns != 0) {
                    dblm_unlock();
                    if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.timeout");
                    return -1;
                }
            } else {
                wait_rc = flat_cond_wait(&flat_dblm_global_cond, &flat_dblm_global_mutex);
            }
            if (wait_rc != 0) {
                dblm_unlock();
                if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.wait.failed");
                return -1;
            }
            if (flat_dblm_global_envs[global_index].state != 2 ||
                flat_dblm_global_envs[global_index].env != global->env) {
                dblm_unlock();
                if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.handle");
                return -1;
            }
        }
#endif
    }

    /* The registry mutex remains held from the zero-active check through the
     * remap. A new transaction begin cannot race into this critical window. */
    if (new_map_size < (uint64_t)flat_dblm_global_envs[global_index].map_size) {
        dblm_unlock();
        if (err && err_sz) snprintf(err, err_sz, "dblm.mapGrow.not_larger");
        return -1;
    }
    if (new_map_size == (uint64_t)flat_dblm_global_envs[global_index].map_size) {
        dblm_unlock();
        return 0;
    }
    rc = mdb_env_set_mapsize(global->env, (mdb_size_t)new_map_size);
    if (rc == 0) rc = mdb_env_info(global->env, &info);
    if (rc == 0)
        flat_dblm_global_envs[global_index].map_size = info.me_mapsize;
    dblm_unlock();
    if (rc != 0) {
        dblm_error(err, err_sz, "mapGrow", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
        return -1;
    }
    return 0;
}

int flat_dblm_map_grow(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       uint64_t new_map_size, unsigned mode, uint32_t timeout_ms,
                       char *err, size_t err_sz, int *out_lmdb_code) {
    int rc;
    if (mode == 1)
        return dblm_map_grow_impl(rt, id, task_id, new_map_size, mode, timeout_ms,
                                  err, err_sz, out_lmdb_code);
    if (flat_dblm_native_enter(err, err_sz) != 0) return -1;
    rc = dblm_map_grow_impl(rt, id, task_id, new_map_size, mode, timeout_ms,
                            err, err_sz, out_lmdb_code);
    flat_dblm_native_leave();
    return rc;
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
        uint64_t internal = 7 + (global->numeric_key_index ? 1u : 0u); /* catalog, metadata, rebuild, settings, three Key Tags DBIs, optional numeric DBI */
        unsigned catalog_entries = 0;
        MDB_stat rebuild_stat;
        MDB_val special_key, special_value;
        uint64_t rebuild_count = 0, orphan_count = 0;
        rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
        if (rc == 0) rc = mdb_cursor_get(cursor, &name, &defv, MDB_FIRST);
        while (rc == 0) {
            FlatDblmIndexDef parsed;
            if (++catalog_entries > FLAT_DBLM_MAX_INDEXES ||
                dblm_index_catalog_decode(&defv, name.mv_data, name.mv_size, &parsed) != 0) {
                rc = MDB_BAD_VALSIZE; break;
            }
            if (parsed.ready) internal++;
            rc = mdb_cursor_get(cursor, &name, &defv, MDB_NEXT);
        }
        if (cursor) mdb_cursor_close(cursor);
        if (rc == MDB_NOTFOUND) rc = 0;
        if (rc != 0) { if (!explicit_txn) mdb_txn_abort(txn); goto fail; }
        rc = mdb_stat(txn, global->rebuild_dbi, &rebuild_stat);
        if (rc != 0) { if (!explicit_txn) mdb_txn_abort(txn); goto fail; }
        rebuild_count = rebuild_stat.ms_entries;
        special_key.mv_data = (void *)FLAT_DBLM_REBUILD_SEQ_KEY; special_key.mv_size = sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1;
        if (mdb_get(txn, global->rebuild_dbi, &special_key, &special_value) == 0 && rebuild_count) rebuild_count--;
        special_key.mv_data = (void *)"\0orphans"; special_key.mv_size = 8;
        if (mdb_get(txn, global->rebuild_dbi, &special_key, &special_value) == 0 && special_value.mv_size == 8) {
            orphan_count = dblm_u64_decode((const unsigned char *)special_value.mv_data);
            if (rebuild_count) rebuild_count--;
        }
        internal += rebuild_count * 3 + orphan_count;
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
    if (!path || !len || len > FLAT_DBLM_INDEX_PATH_MAX) return 0;
    if (len == 1 && path[0] == '$') return 1;
    if (path[0] == '.' || path[len-1] == '.') return 0;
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

/* Stage946 Key Tags backfill metadata lives beside the persistent Key Tags
 * settings.  The scan cursor and posting writes commit in one LMDB transaction.
 * Since Stage945 already maintains postings on every live set/delete, no delta
 * journal is needed: backfill is an idempotent repair pass over legacy keys. */
#define FLAT_DBLM_KEYTAG_BACKFILL_KEY "backfill"
#define FLAT_DBLM_KEYTAG_BACKFILL_HEADER 25u
#define FLAT_DBLM_KEYTAG_BACKFILL_BUILDING 1u
#define FLAT_DBLM_KEYTAG_BACKFILL_READY 2u
#define FLAT_DBLM_KEYTAG_BACKFILL_PAUSED 3u

typedef struct DblmKeyTagBackfillMeta {
    unsigned state;
    uint64_t processed;
    uint64_t total;
    const unsigned char *cursor;
    uint32_t cursor_len;
} DblmKeyTagBackfillMeta;

static void dblm_keytag_be32(unsigned char *p, uint32_t v) {
    p[0]=(unsigned char)(v>>24); p[1]=(unsigned char)(v>>16);
    p[2]=(unsigned char)(v>>8); p[3]=(unsigned char)v;
}
static uint32_t dblm_keytag_read_be32(const unsigned char *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static int dblm_keytag_backfill_get(MDB_txn *txn, FlatDblmGlobalEnv *g,
                                    DblmKeyTagBackfillMeta *m, int *found) {
    MDB_val k,v; const unsigned char *p; int rc;
    k.mv_data=(void *)FLAT_DBLM_KEYTAG_BACKFILL_KEY;
    k.mv_size=sizeof(FLAT_DBLM_KEYTAG_BACKFILL_KEY)-1;
    rc=mdb_get(txn,g->keytag_settings_dbi,&k,&v);
    if(rc==MDB_NOTFOUND){*found=0;memset(m,0,sizeof(*m));return 0;}
    if(rc!=0)return rc;
    p=(const unsigned char *)v.mv_data;
    if(v.mv_size<FLAT_DBLM_KEYTAG_BACKFILL_HEADER || memcmp(p,"KTB1",4)!=0 ||
       (p[4]!=FLAT_DBLM_KEYTAG_BACKFILL_BUILDING && p[4]!=FLAT_DBLM_KEYTAG_BACKFILL_READY &&
        p[4]!=FLAT_DBLM_KEYTAG_BACKFILL_PAUSED)) return MDB_BAD_VALSIZE;
    m->state=p[4]; m->processed=dblm_keytag_u64_decode(p+5);
    m->total=dblm_keytag_u64_decode(p+13); m->cursor_len=dblm_keytag_read_be32(p+21);
    if(m->cursor_len!=v.mv_size-FLAT_DBLM_KEYTAG_BACKFILL_HEADER)return MDB_BAD_VALSIZE;
    m->cursor=p+FLAT_DBLM_KEYTAG_BACKFILL_HEADER; *found=1; return 0;
}
static int dblm_keytag_backfill_ready_txn(MDB_txn *txn,
                                           FlatDblmGlobalEnv *global,
                                           int *out_ready) {
    DblmKeyTagBackfillMeta meta;
    int found = 0, rc;
    if (out_ready) *out_ready = 0;
    if (!txn || !global || !out_ready) return EINVAL;
    rc = dblm_keytag_backfill_get(txn, global, &meta, &found);
    if (rc != 0) return rc;
    *out_ready = found && meta.state == FLAT_DBLM_KEYTAG_BACKFILL_READY;
    return 0;
}

static int dblm_keytag_backfill_put(MDB_txn *txn, FlatDblmGlobalEnv *g,
                                    const DblmKeyTagBackfillMeta *m) {
    unsigned char *p; size_t n=FLAT_DBLM_KEYTAG_BACKFILL_HEADER+(size_t)m->cursor_len;
    MDB_val k,v; int rc;
    if(m->cursor_len && !m->cursor)return EINVAL;
    p=(unsigned char *)malloc(n); if(!p)return ENOMEM;
    memcpy(p,"KTB1",4);p[4]=(unsigned char)m->state;
    dblm_keytag_u64_encode(m->processed,p+5);dblm_keytag_u64_encode(m->total,p+13);
    dblm_keytag_be32(p+21,m->cursor_len);
    if(m->cursor_len)memcpy(p+FLAT_DBLM_KEYTAG_BACKFILL_HEADER,m->cursor,m->cursor_len);
    k.mv_data=(void *)FLAT_DBLM_KEYTAG_BACKFILL_KEY;k.mv_size=sizeof(FLAT_DBLM_KEYTAG_BACKFILL_KEY)-1;
    v.mv_data=p;v.mv_size=n;rc=mdb_put(txn,g->keytag_settings_dbi,&k,&v,0);free(p);return rc;
}

int flat_dblm_keytag_rebuild_start(FlatDblmRuntime *rt,uint32_t id,char *err,size_t err_sz,int *out_code){
    FlatDblmGlobalEnv *g=dblm_global_for(rt,id);MDB_txn *txn=NULL;MDB_stat st;
    DblmKeyTagBackfillMeta m;int rc,found=0;
    if(out_code)*out_code=0;
    if(!g||g->key_tag_mode!=1u){if(err&&err_sz)snprintf(err,err_sz,"dblm.keyTagRebuild.mode");return -1;}
    if(dblm_index_schema_begin(g,&txn,err,err_sz,out_code,"keyTagRebuildStart")!=0)return -1;
    rc=dblm_keytag_backfill_get(txn,g,&m,&found);
    if(rc==0 && found && m.state==FLAT_DBLM_KEYTAG_BACKFILL_READY){mdb_txn_abort(txn);return 0;}
    if(rc==0 && !found){rc=mdb_stat(txn,g->dbi,&st);if(rc==0){memset(&m,0,sizeof(m));m.state=FLAT_DBLM_KEYTAG_BACKFILL_BUILDING;m.total=(uint64_t)st.ms_entries;}}
    else if(rc==0)m.state=FLAT_DBLM_KEYTAG_BACKFILL_BUILDING;
    if(rc==0)rc=dblm_keytag_backfill_put(txn,g,&m);
    if(rc==0)rc=mdb_txn_commit(txn);else mdb_txn_abort(txn);
    if(rc!=0){dblm_error(err,err_sz,"keyTagRebuildStart",rc);if(out_code)*out_code=rc;return -1;}return 0;
}

int flat_dblm_keytag_rebuild_step(FlatDblmRuntime *rt,uint32_t id,uint32_t batch,
                                  FlatDblmIndexRebuildStatus *out,char *err,size_t err_sz,int *out_code){
    FlatDblmGlobalEnv *g=dblm_global_for(rt,id);MDB_txn *txn=NULL;MDB_cursor *cur=NULL;
    MDB_val k,v;DblmKeyTagBackfillMeta m;int rc,found=0,done=0;uint32_t n=0;
    unsigned char *last=NULL;size_t last_len=0;
    if (out_code) *out_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if(!g||!out||g->key_tag_mode!=1u||batch==0||batch>1000000){if(err&&err_sz)snprintf(err,err_sz,"dblm.keyTagRebuildStep.args");return -1;}
    if(dblm_index_schema_begin(g,&txn,err,err_sz,out_code,"keyTagRebuildStep")!=0)return -1;
    rc=dblm_keytag_backfill_get(txn,g,&m,&found);
    if(rc!=0)goto fail;
    if(!found){rc=MDB_NOTFOUND;goto fail;}
    if(m.state==FLAT_DBLM_KEYTAG_BACKFILL_PAUSED){rc=EINVAL;goto fail;}
    if(m.state==FLAT_DBLM_KEYTAG_BACKFILL_READY){done=1;goto commit_status;}
    rc=mdb_cursor_open(txn,g->dbi,&cur);if(rc!=0)goto fail;
    if(m.cursor_len){k.mv_data=(void *)m.cursor;k.mv_size=m.cursor_len;rc=mdb_cursor_get(cur,&k,&v,MDB_SET_RANGE);
        if(rc==0 && k.mv_size==m.cursor_len && memcmp(k.mv_data,m.cursor,m.cursor_len)==0)rc=mdb_cursor_get(cur,&k,&v,MDB_NEXT);
    }else rc=mdb_cursor_get(cur,&k,&v,MDB_FIRST);
    while(rc==0 && n<batch){
        free(last);last=(unsigned char *)malloc(k.mv_size?k.mv_size:1);if(!last){rc=ENOMEM;break;}
        if (k.mv_size) memcpy(last, k.mv_data, k.mv_size);
        last_len = k.mv_size;
        if(!dblm_is_catalog_key(k.mv_data,k.mv_size)){
            rc=dblm_keytag_update_record(txn,g,k.mv_data,k.mv_size,0);if(rc!=0)break;
            m.processed++;
        }
        n++;rc=mdb_cursor_get(cur,&k,&v,MDB_NEXT);
    }
    if(cur){mdb_cursor_close(cur);cur=NULL;}
    if(rc==MDB_NOTFOUND){rc=0;done=1;m.state=FLAT_DBLM_KEYTAG_BACKFILL_READY;free(last);last=NULL;last_len=0;m.cursor=NULL;m.cursor_len=0;}
    else if(rc==0){m.cursor=last;m.cursor_len=(uint32_t)last_len;}
    if(rc!=0)goto fail;
    if(done){m.state=FLAT_DBLM_KEYTAG_BACKFILL_READY;}
    rc=dblm_keytag_backfill_put(txn,g,&m);if(rc!=0)goto fail;
commit_status:
    rc=mdb_txn_commit(txn);txn=NULL;if(rc!=0)goto fail;
    out->state=done?FLAT_DBLM_REBUILD_READY:FLAT_DBLM_REBUILD_BUILDING;
    out->processed=m.processed;out->total=m.total;out->progress=done?100u:(m.total?(unsigned)((m.processed*100u)/m.total):0u);
    if (!done && out->progress > 99) out->progress = 99;
    out->rebuilding = !done;
    out->done = done;
    free(last);
    return 0;
fail:
    free(last);if(cur)mdb_cursor_close(cur);if(txn)mdb_txn_abort(txn);
    dblm_error(err,err_sz,"keyTagRebuildStep",rc);if(out_code)*out_code=rc;return -1;
}

int flat_dblm_keytag_rebuild_status(FlatDblmRuntime *rt,uint32_t id,FlatDblmIndexRebuildStatus *out,char *err,size_t err_sz,int *out_code){
    FlatDblmGlobalEnv *g=dblm_global_for(rt,id);MDB_txn *txn=NULL;DblmKeyTagBackfillMeta m;int rc,found=0;
    if (out_code) *out_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if(!g||!out||g->key_tag_mode!=1u){if(err&&err_sz)snprintf(err,err_sz,"dblm.keyTagRebuildStatus.args");return -1;}
    rc=mdb_txn_begin(g->env,NULL,MDB_RDONLY,&txn);if(rc!=0)goto fail;
    rc=dblm_keytag_backfill_get(txn,g,&m,&found);if(rc!=0)goto fail;
    if(!found){out->state=FLAT_DBLM_REBUILD_NOT_FOUND;}
    else{out->state=m.state==FLAT_DBLM_KEYTAG_BACKFILL_READY?FLAT_DBLM_REBUILD_READY:(m.state==FLAT_DBLM_KEYTAG_BACKFILL_PAUSED?FLAT_DBLM_REBUILD_PAUSED:FLAT_DBLM_REBUILD_BUILDING);
        out->processed=m.processed;out->total=m.total;out->done=m.state==FLAT_DBLM_KEYTAG_BACKFILL_READY;out->rebuilding=!out->done;
        out->progress=out->done?100u:(m.total?(unsigned)((m.processed*100u)/m.total):0u);if(!out->done&&out->progress>99)out->progress=99;}
    mdb_txn_abort(txn);return 0;
fail:if(txn)mdb_txn_abort(txn);dblm_error(err,err_sz,"keyTagRebuildStatus",rc);if(out_code)*out_code=rc;return -1;
}

static int dblm_numeric_backfill_get(MDB_txn *txn, FlatDblmGlobalEnv *g,
                                     DblmKeyTagBackfillMeta *m, int *found) {
    MDB_val k, v; const unsigned char *p; int rc;
    k.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY;
    k.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY) - 1;
    rc = mdb_get(txn, g->keytag_settings_dbi, &k, &v);
    if (rc == MDB_NOTFOUND) { *found = 0; memset(m, 0, sizeof(*m)); return 0; }
    if (rc != 0) return rc;
    p = (const unsigned char *)v.mv_data;
    if (v.mv_size < FLAT_DBLM_NUMERIC_BACKFILL_HEADER || memcmp(p, "NIB1", 4) != 0 ||
        (p[4] != FLAT_DBLM_NUMERIC_BACKFILL_BUILDING &&
         p[4] != FLAT_DBLM_NUMERIC_BACKFILL_READY &&
         p[4] != FLAT_DBLM_NUMERIC_BACKFILL_PAUSED)) return MDB_BAD_VALSIZE;
    m->state = p[4]; m->processed = dblm_keytag_u64_decode(p + 5);
    m->total = dblm_keytag_u64_decode(p + 13); m->cursor_len = dblm_keytag_read_be32(p + 21);
    if (m->cursor_len != v.mv_size - FLAT_DBLM_NUMERIC_BACKFILL_HEADER) return MDB_BAD_VALSIZE;
    m->cursor = p + FLAT_DBLM_NUMERIC_BACKFILL_HEADER; *found = 1; return 0;
}

static int dblm_numeric_backfill_put(MDB_txn *txn, FlatDblmGlobalEnv *g,
                                     const DblmKeyTagBackfillMeta *m) {
    unsigned char *p; size_t n = FLAT_DBLM_NUMERIC_BACKFILL_HEADER + (size_t)m->cursor_len;
    MDB_val k, v; int rc;
    if (m->cursor_len && !m->cursor) return EINVAL;
    p = (unsigned char *)malloc(n); if (!p) return ENOMEM;
    memcpy(p, "NIB1", 4); p[4] = (unsigned char)m->state;
    dblm_keytag_u64_encode(m->processed, p + 5); dblm_keytag_u64_encode(m->total, p + 13);
    dblm_keytag_be32(p + 21, m->cursor_len);
    if (m->cursor_len) memcpy(p + FLAT_DBLM_NUMERIC_BACKFILL_HEADER, m->cursor, m->cursor_len);
    k.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY;
    k.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY) - 1;
    v.mv_data = p; v.mv_size = n; rc = mdb_put(txn, g->keytag_settings_dbi, &k, &v, 0);
    free(p); return rc;
}

int flat_dblm_numeric_index_build(FlatDblmRuntime *rt, uint32_t id,
                                  char *err, size_t err_sz, int *out_code) {
    FlatDblmGlobalEnv *g = dblm_global_for(rt, id); MDB_txn *txn = NULL; MDB_stat st;
    DblmKeyTagBackfillMeta m; int rc, found = 0;
    if (out_code) *out_code = 0;
    if (!g || !g->numeric_key_index) { if (err && err_sz) snprintf(err, err_sz, "dblm.numericIndexBuild.disabled"); return -1; }
    if (dblm_index_schema_begin(g, &txn, err, err_sz, out_code, "numericIndexBuild") != 0) return -1;
    rc = dblm_numeric_backfill_get(txn, g, &m, &found);
    if (rc == 0 && found && m.state == FLAT_DBLM_NUMERIC_BACKFILL_READY) { mdb_txn_abort(txn); return 0; }
    if (rc == 0 && !found) {
        rc = mdb_stat(txn, g->dbi, &st);
        if (rc == 0) { memset(&m, 0, sizeof(m)); m.state = FLAT_DBLM_NUMERIC_BACKFILL_BUILDING; m.total = (uint64_t)st.ms_entries; }
    } else if (rc == 0) m.state = FLAT_DBLM_NUMERIC_BACKFILL_BUILDING;
    if (rc == 0) rc = dblm_numeric_backfill_put(txn, g, &m);
    if (rc == 0) rc = mdb_txn_commit(txn); else mdb_txn_abort(txn);
    if (rc != 0) { dblm_error(err, err_sz, "numericIndexBuild", rc); if (out_code) *out_code = rc; return -1; }
    return 0;
}

int flat_dblm_numeric_index_build_step(FlatDblmRuntime *rt, uint32_t id, uint32_t batch,
                                       FlatDblmIndexRebuildStatus *out,
                                       char *err, size_t err_sz, int *out_code) {
    FlatDblmGlobalEnv *g = dblm_global_for(rt, id); MDB_txn *txn = NULL; MDB_cursor *cur = NULL;
    MDB_val k, v, state_key, state_value; DblmKeyTagBackfillMeta m;
    int rc, found = 0, done = 0; uint32_t n = 0; unsigned char *last = NULL; size_t last_len = 0;
    unsigned char ready_byte = 2;
    if (out_code) *out_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!g || !g->numeric_key_index || !out || batch == 0 || batch > 1000000) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.numericIndexBuildStep.args");
        return -1;
    }
    if (dblm_index_schema_begin(g, &txn, err, err_sz, out_code, "numericIndexBuildStep") != 0) return -1;
    rc = dblm_numeric_backfill_get(txn, g, &m, &found);
    if (rc != 0) goto fail;
    if (!found) { rc = MDB_NOTFOUND; goto fail; }
    if (m.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED) { rc = EINVAL; goto fail; }
    if (m.state == FLAT_DBLM_NUMERIC_BACKFILL_READY) { done = 1; goto commit_status; }
    rc = mdb_cursor_open(txn, g->dbi, &cur); if (rc != 0) goto fail;
    if (m.cursor_len) {
        k.mv_data = (void *)m.cursor; k.mv_size = m.cursor_len;
        rc = mdb_cursor_get(cur, &k, &v, MDB_SET_RANGE);
        if (rc == 0 && k.mv_size == m.cursor_len && memcmp(k.mv_data, m.cursor, m.cursor_len) == 0)
            rc = mdb_cursor_get(cur, &k, &v, MDB_NEXT);
    } else rc = mdb_cursor_get(cur, &k, &v, MDB_FIRST);
    while (rc == 0 && n < batch) {
        free(last); last = (unsigned char *)malloc(k.mv_size ? k.mv_size : 1);
        if (!last) { rc = ENOMEM; break; }
        if (k.mv_size) memcpy(last, k.mv_data, k.mv_size);
        last_len = k.mv_size;
        if (!dblm_is_catalog_key(k.mv_data, k.mv_size)) {
            rc = dblm_numeric_index_update_record(txn, g, k.mv_data, k.mv_size, 0);
            if (rc != 0) break;
            m.processed++;
        }
        n++; rc = mdb_cursor_get(cur, &k, &v, MDB_NEXT);
    }
    if (cur) { mdb_cursor_close(cur); cur = NULL; }
    if (rc == MDB_NOTFOUND) {
        rc = 0; done = 1; m.state = FLAT_DBLM_NUMERIC_BACKFILL_READY;
        free(last); last = NULL; last_len = 0; m.cursor = NULL; m.cursor_len = 0;
    } else if (rc == 0) { m.cursor = last; m.cursor_len = (uint32_t)last_len; }
    if (rc != 0) goto fail;
    if (done) {
        m.state = FLAT_DBLM_NUMERIC_BACKFILL_READY;
        state_key.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_STATE_KEY;
        state_key.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_STATE_KEY) - 1;
        state_value.mv_data = &ready_byte; state_value.mv_size = 1;
        rc = mdb_put(txn, g->keytag_settings_dbi, &state_key, &state_value, 0);
        if (rc != 0) goto fail;
    }
    rc = dblm_numeric_backfill_put(txn, g, &m); if (rc != 0) goto fail;
commit_status:
    rc = mdb_txn_commit(txn); txn = NULL; if (rc != 0) goto fail;
    if (done) { dblm_lock(); g->numeric_index_state = 2u; dblm_unlock(); }
    out->state = done ? FLAT_DBLM_REBUILD_READY : FLAT_DBLM_REBUILD_BUILDING;
    out->processed = m.processed; out->total = m.total;
    out->progress = done ? 100u : (m.total ? (unsigned)((m.processed * 100u) / m.total) : 0u);
    if (!done && out->progress > 99) out->progress = 99;
    out->rebuilding = !done; out->done = done; free(last); return 0;
fail:
    free(last); if (cur) mdb_cursor_close(cur); if (txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "numericIndexBuildStep", rc); if (out_code) *out_code = rc; return -1;
}

int flat_dblm_numeric_index_build_status(FlatDblmRuntime *rt, uint32_t id,
                                         FlatDblmIndexRebuildStatus *out,
                                         char *err, size_t err_sz, int *out_code) {
    FlatDblmGlobalEnv *g = dblm_global_for(rt, id); MDB_txn *txn = NULL;
    DblmKeyTagBackfillMeta m; int rc, found = 0;
    if (out_code) *out_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!g || !g->numeric_key_index || !out) { if (err && err_sz) snprintf(err, err_sz, "dblm.numericIndexBuildStatus.args"); return -1; }
    rc = mdb_txn_begin(g->env, NULL, MDB_RDONLY, &txn); if (rc != 0) goto fail;
    rc = dblm_numeric_backfill_get(txn, g, &m, &found); if (rc != 0) goto fail;
    if (!found) out->state = FLAT_DBLM_REBUILD_NOT_FOUND;
    else {
        out->state = m.state == FLAT_DBLM_NUMERIC_BACKFILL_READY ? FLAT_DBLM_REBUILD_READY :
            (m.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED ? FLAT_DBLM_REBUILD_PAUSED : FLAT_DBLM_REBUILD_BUILDING);
        out->processed = m.processed; out->total = m.total;
        out->done = m.state == FLAT_DBLM_NUMERIC_BACKFILL_READY; out->rebuilding = !out->done;
        out->progress = out->done ? 100u : (m.total ? (unsigned)((m.processed * 100u) / m.total) : 0u);
        if (!out->done && out->progress > 99) out->progress = 99;
    }
    mdb_txn_abort(txn); return 0;
fail:
    if (txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "numericIndexBuildStatus", rc);
    if (out_code) *out_code = rc;
    return -1;
}

/* Exact positive atoms have one canonical representation and can resolve
 * directly through the collision-checked hash dictionary. Range/exists atoms
 * still need dictionary enumeration because they can match many tag IDs. */
static int dblm_keytag_atom_exact_tag(const char *field, int kind, int compare,
        int64_t integer_value, const char *string_value, FlatDblmKeyTag *tag) {
    if (!field || !field[0] || !tag) return 0;
    memset(tag, 0, sizeof(*tag));
    tag->field = (char *)field;
    if (kind == 1) {
        tag->kind = FLAT_DBLM_TAG_BOOL;
        tag->boolean_value = 1;
        return 1;
    }
    if (kind == 2 && compare == 0) {
        tag->kind = FLAT_DBLM_TAG_INT;
        tag->integer_value = integer_value;
        return 1;
    }
    if (kind == 3 && compare == 0 && string_value) {
        tag->kind = FLAT_DBLM_TAG_STRING;
        tag->string_value = (char *)string_value;
        return 1;
    }
    return 0;
}

static int dblm_keytag_atom_find_exact_id(MDB_txn *txn, FlatDblmGlobalEnv *global,
        const char *field, int kind, int compare, int64_t integer_value,
        const char *string_value, uint64_t *out_id, int *out_found) {
    FlatDblmKeyTag tag;
    unsigned char *canonical = NULL, hash[16];
    size_t canonical_len = 0;
    int rc;
    *out_id = 0;
    *out_found = 0;
    if (!dblm_keytag_atom_exact_tag(field, kind, compare, integer_value,
                                   string_value, &tag)) return 0;
    rc = dblm_keytag_encode(&tag, &canonical, &canonical_len);
    if (rc != 0) return rc;
    dblm_keytag_hash(canonical, canonical_len, hash);
    rc = dblm_keytag_find_id(txn, global, canonical, canonical_len, hash,
                             out_id, out_found);
    free(canonical);
    return rc == 0 ? 1 : rc;
}

static int dblm_keytag_atom_exact_id(MDB_txn *txn, FlatDblmGlobalEnv *global,
        const FlatDblmKeyTagAtom *atom, uint64_t *out_id, int *out_found) {
    return dblm_keytag_atom_find_exact_id(txn, global, atom->field, atom->kind,
            atom->compare, atom->integer_value, atom->string_value,
            out_id, out_found);
}


static int dblm_keytag_atom_match(const unsigned char *p, size_t n,
                                  const char *field, int kind, int compare,
                                  int64_t integer_value, int64_t integer_upper,
                                  const char *string_value) {
    size_t field_len, stored_field_len, off;
    unsigned tag_kind;
    if (!p || n < 3 || !field) return 0;
    field_len = strlen(field);
    tag_kind = p[0];
    for (off = 1; off < n && p[off] != 0; ++off) {}
    if (off >= n) return 0;
    stored_field_len = off - 1;
    if (stored_field_len != field_len || memcmp(p + 1, field, field_len) != 0)
        return 0;
    if (kind == 0) return 1; /* field exists, irrespective of tag type */
    if (kind == 1) return tag_kind == 0 && n == off + 2 && p[off + 1] == 1;
    if (kind == 2) {
        uint64_t raw = 0;
        int64_t value;
        unsigned i;
        if (tag_kind != 1 || n != off + 9) return 0;
        for (i = 0; i < 8; ++i) raw = (raw << 8) | p[off + 1 + i];
        value = (int64_t)raw;
        switch (compare) {
        case 0: return value == integer_value;
        case 2: return value > integer_value;
        case 3: return value >= integer_value;
        case 4: return value < integer_value;
        case 5: return value <= integer_value;
        case 6: return value >= integer_value && value <= integer_upper;
        default: return 0;
        }
    }
    if (kind == 3) {
        size_t value_len;
        if (tag_kind != 2 || !string_value) return 0;
        value_len = strlen(string_value);
        return n == off + 1 + value_len &&
               (!value_len || memcmp(p + off + 1, string_value, value_len) == 0);
    }
    return 0;
}

int flat_dblm_keytag_is_ready(FlatDblmRuntime *rt, uint32_t tx_id,
                              uint64_t task_id, int *out_ready,
                              char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL;
    MDB_txn *txn = NULL;
    int explicit_txn = 0, rc = 0, found = 0;
    DblmKeyTagBackfillMeta meta;
    if (out_ready) *out_ready = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !out_ready) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTag.ready.args");
        return -1;
    }
    if (dblm_resolve(rt, tx_id, task_id, 0, &g, &txn, &explicit_txn,
                     err, err_sz) != 0 || !explicit_txn || !txn) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.keyTag.ready.transaction_required");
        return -1;
    }
    if (!g || g->key_tag_mode != 1u) return 0;
    rc = dblm_keytag_backfill_get(txn, g, &meta, &found);
    if (rc != 0) {
        if (out_lmdb_code) *out_lmdb_code = rc;
        dblm_error(err, err_sz, "keyTagReady", rc);
        return -1;
    }
    *out_ready = found && meta.state == FLAT_DBLM_KEYTAG_BACKFILL_READY;
    return 0;
}

/* Read numeric-index availability from the caller's LMDB snapshot without
 * opening a second transaction. This is used by explainAnalyze when another
 * safe Key Tags cursor plan is selected and the numeric range cursor is not. */
int flat_dblm_numeric_keytag_index_state(FlatDblmRuntime *rt, uint32_t tx_id,
        uint64_t task_id, int *out_index_state, char *err, size_t err_sz,
        int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL;
    MDB_txn *txn = NULL;
    DblmKeyTagBackfillMeta meta;
    int explicit_txn = 0, rc = 0, found = 0;
    if (out_index_state) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !out_index_state) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.numericKeyTag.state.args");
        return -1;
    }
    if (dblm_resolve(rt, tx_id, task_id, 0, &g, &txn, &explicit_txn,
            err, err_sz) != 0 || !explicit_txn || !txn) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.numericKeyTag.state.transaction_required");
        return -1;
    }
    if (!g || !g->numeric_key_index) {
        *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_DISABLED;
        return 0;
    }
    rc = dblm_numeric_backfill_get(txn, g, &meta, &found);
    if (rc != 0) goto fail;
    if (!found) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
    else if (meta.state == FLAT_DBLM_NUMERIC_BACKFILL_READY)
        *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_READY;
    else if (meta.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED)
        *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_PAUSED;
    else *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_BUILDING;
    return 0;
fail:
    if (out_lmdb_code) *out_lmdb_code = rc;
    dblm_error(err, err_sz, "numericKeyTagState", rc);
    return -1;
}

/* Ordered numeric Key Tags range lookup. The composite DBI key is
 * field NUL ordered-int64; LMDB's bytewise ordering gives signed numeric
 * ordering. The caller's transaction supplies the READY snapshot. */
int flat_dblm_numeric_keytag_lookup_range(FlatDblmRuntime *rt, uint32_t tx_id,
        uint64_t task_id, const char *field, int compare, int64_t lower, int64_t upper,
        FlatDblmIndexLookupCallback callback, void *user, uint64_t *out_count,
        int *out_index_state, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    DblmKeyTagBackfillMeta meta;
    unsigned char seek[FLAT_DBLM_KEY_TAG_FIELD_MAX + 9u];
    size_t field_len, key_len;
    int explicit_txn = 0, rc = 0, found = 0, stop = 0;
    uint64_t count = 0;
    unsigned char bound[8], min_encoded[8], upper_encoded[8];
    if (out_count) *out_count = 0;
    if (out_index_state) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !field || !field[0] || !callback || !out_count ||
        (compare != 2 && compare != 3 && compare != 4 && compare != 5 && compare != 6) ||
        (compare == 6 && lower > upper)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.numericKeyTag.lookup.args");
        return -1;
    }
    if (dblm_resolve(rt, tx_id, task_id, 0, &g, &txn, &explicit_txn,
                     err, err_sz) != 0 || !explicit_txn || !txn) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.numericKeyTag.lookup.transaction_required");
        return -1;
    }
    if (!g || !g->numeric_key_index) {
        if (out_index_state) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_DISABLED;
        return 1;
    }
    rc = dblm_numeric_backfill_get(txn, g, &meta, &found);
    if (rc != 0) goto fail;
    if (!found) {
        if (out_index_state) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
        return 1;
    }
    if (meta.state != FLAT_DBLM_NUMERIC_BACKFILL_READY) {
        if (out_index_state) *out_index_state = meta.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED
            ? FLAT_DBLM_NUMERIC_LOOKUP_PAUSED : FLAT_DBLM_NUMERIC_LOOKUP_BUILDING;
        return 1;
    }
    if (out_index_state) *out_index_state = FLAT_DBLM_NUMERIC_LOOKUP_READY;
    field_len = strlen(field);
    /* Stored Key Tags fields are bounded to 255 bytes. A longer query
     * identifier cannot match any stored field and needs no cursor work. */
    if (field_len > FLAT_DBLM_KEY_TAG_FIELD_MAX) return 0;
    key_len = field_len + 9u;
    memcpy(seek, field, field_len); seek[field_len] = 0;
    flat_dblm_numeric_key_encode(INT64_MIN, min_encoded);
    flat_dblm_numeric_key_encode(lower, bound);
    if (compare == 6) flat_dblm_numeric_key_encode(upper, upper_encoded);
    if (compare == 4 || compare == 5)
        memcpy(seek + field_len + 1u, min_encoded, 8);
    else
        memcpy(seek + field_len + 1u, bound, 8);
    rc = mdb_cursor_open(txn, g->numeric_index_dbi, &cursor);
    if (rc != 0) goto fail;
    key.mv_data = seek; key.mv_size = key_len;
    rc = mdb_cursor_get(cursor, &key, &value, MDB_SET_RANGE);
    if (rc == MDB_NOTFOUND) { rc = 0; stop = 1; }
    /* Strict lower-bound scans skip every duplicate at the bound. */
    if (rc == 0 && compare == 2 && key.mv_size == key_len &&
        memcmp(key.mv_data, seek, key_len) == 0) {
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT_NODUP);
        if (rc == MDB_NOTFOUND) { rc = 0; stop = 1; }
    }
    while (rc == 0 && !stop) {
        int cmp;
        if (key.mv_size != key_len ||
            memcmp(key.mv_data, field, field_len) != 0 ||
            ((const unsigned char *)key.mv_data)[field_len] != 0)
            break;
        if (compare == 4 || compare == 5) {
            cmp = memcmp((const unsigned char *)key.mv_data + field_len + 1u,
                         bound, 8);
            if (compare == 4 && cmp >= 0) break;
            if (compare == 5 && cmp > 0) break;
        } else if (compare == 6 &&
                   memcmp((const unsigned char *)key.mv_data + field_len + 1u,
                          upper_encoded, 8) > 0) break;
        {
            int cb = callback(value.mv_data, value.mv_size, NULL, 0, user);
            if (cb < 0) { rc = MDB_BAD_VALSIZE; break; }
            if (cb > 0) { stop = 1; break; }
            count++;
        }
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
        if (rc == MDB_NOTFOUND) { rc = 0; stop = 1; }
    }
    if (rc != 0) goto fail;
    mdb_cursor_close(cursor);
    *out_count = count;
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    if (out_lmdb_code) *out_lmdb_code = rc;
    dblm_error(err, err_sz, "numericKeyTagLookup", rc);
    return -1;
}

int flat_dblm_keytag_lookup_atom(FlatDblmRuntime *rt, uint32_t tx_id,
                                 uint64_t task_id, const char *field,
                                 int kind, int compare, int64_t integer_value,
                                 int64_t integer_upper, const char *string_value,
                                 FlatDblmIndexLookupCallback callback, void *user,
                                 uint64_t *out_count, char *err, size_t err_sz,
                                 int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *records = NULL, *postings = NULL;
    MDB_val k, v, pk, pv;
    int explicit_txn = 0, rc = 0, found = 0, stop = 0;
    DblmKeyTagBackfillMeta meta;
    uint64_t count = 0;
    if (out_count) *out_count = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !field || !field[0] || !callback || !out_count ||
        kind < 0 || kind > 3) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTag.lookup.args");
        return -1;
    }
    if (dblm_resolve(rt, tx_id, task_id, 0, &g, &txn, &explicit_txn,
                     err, err_sz) != 0 || !explicit_txn || !txn) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.keyTag.lookup.transaction_required");
        return -1;
    }
    if (!g || g->key_tag_mode != 1u) return 1;
    rc = dblm_keytag_backfill_get(txn, g, &meta, &found);
    if (rc != 0) goto fail;
    if (!found || meta.state != FLAT_DBLM_KEYTAG_BACKFILL_READY) return 1;

    /* Equality atoms have one canonical dictionary key. Resolve them through
     * the collision-checked hash table and read only that tag's posting list;
     * range/existence atoms continue to enumerate the dictionary. */
    {
        uint64_t exact_id = 0;
        int exact_found = 0;
        int exact_rc = dblm_keytag_atom_find_exact_id(txn, g, field, kind,
                compare, integer_value, string_value, &exact_id, &exact_found);
        if (exact_rc == 1) {
            unsigned char id_bytes[8];
            if (!exact_found) return 0;
            dblm_keytag_u64_encode(exact_id, id_bytes);
            rc = mdb_cursor_open(txn, g->keytag_postings_dbi, &postings);
            if (rc != 0) goto fail;
            pk.mv_data = id_bytes; pk.mv_size = sizeof(id_bytes);
            rc = mdb_cursor_get(postings, &pk, &pv, MDB_SET);
            while (rc == 0) {
                int cb = callback(pv.mv_data, pv.mv_size, NULL, 0, user);
                if (cb != 0) {
                    if (cb < 0) rc = MDB_BAD_VALSIZE;
                    else { rc = 0; stop = 1; }
                    break;
                }
                count++;
                rc = mdb_cursor_get(postings, &pk, &pv, MDB_NEXT_DUP);
            }
            if (rc == MDB_NOTFOUND) rc = 0;
            mdb_cursor_close(postings); postings = NULL;
            if (rc != 0) goto fail;
            *out_count = count;
            return 0;
        }
        if (exact_rc != 0) { rc = exact_rc; goto fail; }
    }

    rc = mdb_cursor_open(txn, g->keytag_records_dbi, &records);
    if (rc != 0) goto fail;
    rc = mdb_cursor_open(txn, g->keytag_postings_dbi, &postings);
    if (rc != 0) goto fail;
    rc = mdb_cursor_get(records, &k, &v, MDB_FIRST);
    while (rc == 0) {
        unsigned char id_bytes[8];
        if (k.mv_size != sizeof id_bytes) { rc = MDB_BAD_VALSIZE; break; }
        if (dblm_keytag_atom_match((const unsigned char *)v.mv_data, v.mv_size,
                field, kind, compare, integer_value, integer_upper, string_value)) {
            memcpy(id_bytes, k.mv_data, sizeof id_bytes);
            pk.mv_data = id_bytes; pk.mv_size = sizeof id_bytes;
            rc = mdb_cursor_get(postings, &pk, &pv, MDB_SET);
            while (rc == 0) {
                int cb = callback(pv.mv_data, pv.mv_size, NULL, 0, user);
                if (cb != 0) {
                    if (cb < 0) rc = MDB_BAD_VALSIZE;
                    else { rc = 0; stop = 1; }
                    break;
                }
                count++;
                rc = mdb_cursor_get(postings, &pk, &pv, MDB_NEXT_DUP);
            }
            if (rc == MDB_NOTFOUND) rc = 0;
            if (stop || rc != 0) break;
        }
        rc = mdb_cursor_get(records, &k, &v, MDB_NEXT);
    }
    if (rc == MDB_NOTFOUND) rc = 0;
    mdb_cursor_close(postings); postings = NULL;
    mdb_cursor_close(records); records = NULL;
    if (rc != 0) goto fail;
    *out_count = count;
    return 0;
fail:
    if (postings) mdb_cursor_close(postings);
    if (records) mdb_cursor_close(records);
    if (out_lmdb_code) *out_lmdb_code = rc;
    dblm_error(err, err_sz, "keyTagLookup", rc);
    return -1;
}

static int dblm_index_dbi_name(const char *name, char *out, size_t out_sz) {
    int n = snprintf(out, out_sz, "%s%s", FLAT_DBLM_INDEX_DBI_PREFIX, name);
    return n > 0 && (size_t)n < out_sz ? 0 : -1;
}

static int dblm_index_catalog_decode(const MDB_val *value, const void *name, size_t name_len,
                                     FlatDblmIndexDef *out) {
    const unsigned char *p;
    size_t off, path_len, physical_len;
    if (!value || !name || !out || name_len == 0 || name_len > FLAT_DBLM_INDEX_NAME_MAX || value->mv_size < 3)
        return -1;
    p = (const unsigned char *)value->mv_data;
    memset(out, 0, sizeof(*out));
    memcpy(out->name, name, name_len); out->name[name_len] = '\0';
    if (p[0] == 1 || p[0] == 2) {
        if (p[1] > 1 || (p[0] == 2 && p[2] > 1)) return -1;
        off = p[0] == 2 ? 3 : 2;
        if (value->mv_size < off) return -1;
        path_len = value->mv_size - off;
        if (path_len > FLAT_DBLM_INDEX_PATH_MAX) return -1;
        memcpy(out->path, p + off, path_len); out->path[path_len] = '\0';
        out->unique = p[1] != 0;
        out->ready = p[0] == 2 && p[2] != 0;
        if (dblm_index_dbi_name(out->name, out->physical_name, sizeof(out->physical_name)) != 0) return -1;
    } else if (p[0] == 3) {
        if (value->mv_size < 6 || p[1] > 1 || p[2] > 1) return -1;
        path_len = (size_t)p[3] | ((size_t)p[4] << 8);
        off = 5;
        if (!path_len || path_len > FLAT_DBLM_INDEX_PATH_MAX || value->mv_size < off + path_len + 1) return -1;
        memcpy(out->path, p + off, path_len); out->path[path_len] = '\0';
        physical_len = value->mv_size - off - path_len;
        if (physical_len == 0 || physical_len > FLAT_DBLM_INDEX_DBI_NAME_MAX) return -1;
        memcpy(out->physical_name, p + off + path_len, physical_len); out->physical_name[physical_len] = '\0';
        out->unique = p[1] != 0; out->ready = p[2] != 0;
        if (strncmp(out->physical_name, FLAT_DBLM_INDEX_DBI_PREFIX, FLAT_DBLM_INDEX_DBI_PREFIX_LEN) != 0) return -1;
    } else return -1;
    if (!dblm_index_name_valid(out->name, name_len) || !dblm_index_path_valid(out->path, strlen(out->path))) return -1;
    return 0;
}

typedef struct DblmRebuildMeta {
    unsigned phase;
    unsigned life;
    uint64_t generation;
    uint64_t processed;
    uint64_t total;
    uint64_t journal_entries;
    uint64_t journal_bytes;
    int journal_stats_valid;
    const unsigned char *cursor;
    uint32_t cursor_len;
} DblmRebuildMeta;

static void dblm_u64_encode(unsigned char *p, uint64_t value) {
    unsigned i; for (i = 0; i < 8; ++i) p[i] = (unsigned char)(value >> (i * 8));
}
static uint64_t dblm_u64_decode(const unsigned char *p) {
    uint64_t value = 0; int i; for (i = 7; i >= 0; --i) value = (value << 8) | p[i]; return value;
}

/* Persistent catalog identity is deliberately kept in its own metadata DBI,
 * not mixed into the index-definition catalog: ordinary catalog scans and
 * legacy index-name decoding therefore remain unchanged. Values use the
 * existing fixed-width little-endian uint64 encoding. */
static int dblm_catalog_meta_get(MDB_txn *txn, MDB_dbi meta_dbi,
                                 const char *key_name, uint64_t *out) {
    MDB_val key, value;
    int rc;
    key.mv_data = (void *)key_name; key.mv_size = strlen(key_name);
    rc = mdb_get(txn, meta_dbi, &key, &value);
    if (rc != 0) return rc;
    if (value.mv_size != 8) return MDB_BAD_VALSIZE;
    *out = dblm_u64_decode((const unsigned char *)value.mv_data);
    return 0;
}

static int dblm_catalog_meta_put(MDB_txn *txn, MDB_dbi meta_dbi,
                                 const char *key_name, uint64_t value) {
    MDB_val key, data; unsigned char encoded[8];
    dblm_u64_encode(encoded, value);
    key.mv_data = (void *)key_name; key.mv_size = strlen(key_name);
    data.mv_data = encoded; data.mv_size = sizeof(encoded);
    return mdb_put(txn, meta_dbi, &key, &data, 0);
}

static int dblm_catalog_identity_get(MDB_txn *txn, MDB_dbi meta_dbi,
                                     uint64_t *epoch, uint64_t *generation) {
    MDB_val key, value;
    int rc;
    key.mv_data = (void *)FLAT_DBLM_META_VERSION_KEY;
    key.mv_size = strlen(FLAT_DBLM_META_VERSION_KEY);
    rc = mdb_get(txn, meta_dbi, &key, &value);
    if (rc == 0) {
        const unsigned char *p;
        if (value.mv_size != 16) return MDB_BAD_VALSIZE;
        p = (const unsigned char *)value.mv_data;
        *epoch = dblm_u64_decode(p);
        *generation = dblm_u64_decode(p + 8);
        if (*epoch == 0) return MDB_BAD_VALSIZE;
        return 0;
    }
    if (rc != MDB_NOTFOUND) return rc;
    rc = dblm_catalog_meta_get(txn, meta_dbi, FLAT_DBLM_META_EPOCH_KEY, epoch);
    if (rc != 0) return rc;
    rc = dblm_catalog_meta_get(txn, meta_dbi, FLAT_DBLM_META_GENERATION_KEY, generation);
    return rc;
}

static int dblm_catalog_identity_put(MDB_txn *txn, MDB_dbi meta_dbi,
                                     uint64_t epoch, uint64_t generation) {
    unsigned char version[16];
    MDB_val key, data;
    int rc;
    dblm_u64_encode(version, epoch);
    dblm_u64_encode(version + 8, generation);
    key.mv_data = (void *)FLAT_DBLM_META_VERSION_KEY;
    key.mv_size = strlen(FLAT_DBLM_META_VERSION_KEY);
    data.mv_data = version; data.mv_size = sizeof(version);
    rc = mdb_put(txn, meta_dbi, &key, &data, 0);
    if (rc != 0) return rc;
    rc = dblm_catalog_meta_put(txn, meta_dbi, FLAT_DBLM_META_EPOCH_KEY, epoch);
    if (rc == 0) rc = dblm_catalog_meta_put(txn, meta_dbi, FLAT_DBLM_META_GENERATION_KEY, generation);
    return rc;
}

/* The lease fields live in FlatDblmGlobalEnv and are shared by every
 * handle/thread using the same LMDB environment. The caller must hold
 * dblm_lock() while reading or changing them. */
static void dblm_catalog_lease_drop_locked(FlatDblmGlobalEnv *global) {
    FlatDblmCatalogCacheVersion *version;
    if (!global || !global->catalog_lease_version) return;
    version = global->catalog_lease_version;
    global->catalog_lease_version = NULL;
    global->catalog_lease_epoch = 0;
    global->catalog_lease_generation = 0;
    flat_dblm_catalog_cache_release(version);
}

static void dblm_catalog_lease_drop(FlatDblmGlobalEnv *global) {
    if (!global) return;
    dblm_lock();
    dblm_catalog_lease_drop_locked(global);
    dblm_unlock();
}

static int dblm_catalog_meta_open_init(MDB_txn *txn, MDB_dbi meta_dbi) {
    uint64_t epoch = 0, generation = 0;
    int erc = dblm_catalog_meta_get(txn, meta_dbi, FLAT_DBLM_META_EPOCH_KEY, &epoch);
    int grc = dblm_catalog_meta_get(txn, meta_dbi, FLAT_DBLM_META_GENERATION_KEY, &generation);
    if (erc == MDB_NOTFOUND && grc == MDB_NOTFOUND) {
        return dblm_catalog_identity_put(txn, meta_dbi, 1, 0);
    }
    if (erc != 0 || grc != 0) return (erc == MDB_BAD_VALSIZE || grc == MDB_BAD_VALSIZE) ? MDB_BAD_VALSIZE : MDB_CORRUPTED;
    if (epoch == 0) return MDB_BAD_VALSIZE;
    return dblm_catalog_identity_put(txn, meta_dbi, epoch, generation);
}

static int dblm_catalog_generation_bump(MDB_txn *txn, MDB_dbi meta_dbi) {
    uint64_t epoch = 0, generation = 0;
    int rc = dblm_catalog_identity_get(txn, meta_dbi, &epoch, &generation);
    if (rc != 0) return rc;
    if (generation == UINT64_MAX) return MDB_MAP_FULL;
    return dblm_catalog_identity_put(txn, meta_dbi, epoch, generation + 1);
}

static int dblm_catalog_epoch_advance(MDB_txn *txn, MDB_dbi meta_dbi) {
    uint64_t epoch = 0, generation = 0;
    int rc = dblm_catalog_identity_get(txn, meta_dbi, &epoch, &generation);
    if (rc != 0) return rc;
    if (epoch == UINT64_MAX) return MDB_MAP_FULL;
    return dblm_catalog_identity_put(txn, meta_dbi, epoch + 1, 0);
}
static void dblm_u32_encode(unsigned char *p, uint32_t value) {
    p[0] = (unsigned char)value; p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16); p[3] = (unsigned char)(value >> 24);
}
static uint32_t dblm_u32_decode(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int dblm_rebuild_meta_decode(const MDB_val *value, DblmRebuildMeta *meta) {
    const unsigned char *p; size_t header;
    if (!value || !meta || value->mv_size < FLAT_DBLM_REBUILD_META_V1_HEADER) return -1;
    p = (const unsigned char *)value->mv_data;
    if ((p[0] != 1u && p[0] != FLAT_DBLM_REBUILD_META_VERSION) ||
        p[1] < FLAT_DBLM_REBUILD_PHASE_SCAN || p[1] > FLAT_DBLM_REBUILD_PHASE_PUBLISH ||
        (p[2] != FLAT_DBLM_REBUILD_LIFE_BUILDING && p[2] != FLAT_DBLM_REBUILD_LIFE_PAUSED)) return -1;
    header = p[0] == 1u ? FLAT_DBLM_REBUILD_META_V1_HEADER : FLAT_DBLM_REBUILD_META_HEADER;
    if (value->mv_size < header) return -1;
    meta->phase = p[1]; meta->life = p[2];
    meta->generation = dblm_u64_decode(p + 3);
    meta->processed = dblm_u64_decode(p + 11);
    meta->total = dblm_u64_decode(p + 19);
    if (p[0] == 1u) {
        meta->journal_entries = 0; meta->journal_bytes = 0; meta->journal_stats_valid = 0;
        meta->cursor_len = dblm_u32_decode(p + 27);
    } else {
        meta->journal_entries = dblm_u64_decode(p + 27);
        meta->journal_bytes = dblm_u64_decode(p + 35);
        meta->journal_stats_valid = 1;
        meta->cursor_len = dblm_u32_decode(p + 43);
    }
    if (meta->cursor_len != value->mv_size - header) return -1;
    meta->cursor = p + header;
    return meta->generation ? 0 : -1;
}
static unsigned char *dblm_rebuild_meta_encode(const DblmRebuildMeta *meta, size_t *out_len) {
    unsigned char *p; size_t n;
    if (!meta || !out_len || meta->cursor_len > UINT32_MAX ||
        (meta->cursor_len && !meta->cursor)) return NULL;
    n = FLAT_DBLM_REBUILD_META_HEADER + meta->cursor_len;
    p = (unsigned char *)malloc(n);
    if (!p) return NULL;
    p[0] = FLAT_DBLM_REBUILD_META_VERSION; p[1] = (unsigned char)meta->phase;
    p[2] = (unsigned char)meta->life;
    dblm_u64_encode(p + 3, meta->generation);
    dblm_u64_encode(p + 11, meta->processed);
    dblm_u64_encode(p + 19, meta->total);
    dblm_u64_encode(p + 27, meta->journal_entries);
    dblm_u64_encode(p + 35, meta->journal_bytes);
    dblm_u32_encode(p + 43, meta->cursor_len);
    if (meta->cursor_len) memcpy(p + FLAT_DBLM_REBUILD_META_HEADER, meta->cursor, meta->cursor_len);
    *out_len = n; return p;
}
static void dblm_rebuild_db_names(uint64_t generation, char *shadow, char *source, char *delta) {
    snprintf(shadow, FLAT_DBLM_INDEX_DBI_NAME_MAX + 1, FLAT_DBLM_INDEX_DBI_PREFIX "s%016llx", (unsigned long long)generation);
    snprintf(source, FLAT_DBLM_INDEX_DBI_NAME_MAX + 1, FLAT_DBLM_INDEX_DBI_PREFIX "v%016llx", (unsigned long long)generation);
    snprintf(delta, FLAT_DBLM_INDEX_DBI_NAME_MAX + 1, FLAT_DBLM_INDEX_DBI_PREFIX "d%016llx", (unsigned long long)generation);
}
static int dblm_rebuild_meta_get(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                 const char *name, size_t name_len,
                                 DblmRebuildMeta *meta, int *found) {
    MDB_val k, v; int rc;
    uint64_t started = global && global->perf_diag_enabled ? dblm_perf_now_ns() : 0;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->rebuild_dbi, &k, &v);
    if (global && global->perf_diag_enabled) {
        uint64_t ended = dblm_perf_now_ns();
        dblm_lock();
        global->diag_rebuild_meta_calls++;
        if (rc == MDB_NOTFOUND) global->diag_rebuild_meta_missing++;
        else if (rc == 0) global->diag_rebuild_meta_found++;
        if (ended >= started) global->diag_rebuild_meta_elapsed_ns += ended - started;
        dblm_unlock();
    }
    if (rc == MDB_NOTFOUND) { if (found) *found = 0; return 0; }
    if (rc != 0) return rc;
    if (dblm_rebuild_meta_decode(&v, meta) != 0) return MDB_BAD_VALSIZE;
    if (found) *found = 1;
    return 0;
}
static int dblm_rebuild_meta_put(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                 const char *name, size_t name_len,
                                 const DblmRebuildMeta *meta) {
    MDB_val k, v; unsigned char *record; size_t record_len;
    record = dblm_rebuild_meta_encode(meta, &record_len);
    if (!record) return ENOMEM;
    k.mv_data = (void *)name; k.mv_size = name_len;
    v.mv_data = record; v.mv_size = record_len;
    { int rc = mdb_put(txn, global->rebuild_dbi, &k, &v, 0); free(record); return rc; }
}
static int dblm_rebuild_open_dbs(MDB_txn *txn, const DblmRebuildMeta *meta,
                                 MDB_dbi *shadow, MDB_dbi *source, MDB_dbi *delta) {
    char sn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], vn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], dn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    int rc;
    dblm_rebuild_db_names(meta->generation, sn, vn, dn);
    rc = mdb_dbi_open(txn, sn, 0, shadow);
    if (rc == 0) rc = mdb_dbi_open(txn, vn, 0, source);
    if (rc == 0) rc = mdb_dbi_open(txn, dn, 0, delta);
    return rc;
}
/* Exact logical delta-journal footprint in the selected LMDB snapshot.
 * Bytes count encoded primary-key bytes plus encoded journal-value bytes;
 * this deliberately excludes LMDB page/branch/overflow-page overhead. */
static int dblm_rebuild_journal_stats(MDB_txn *txn, MDB_dbi delta,
                                      uint64_t *out_entries, uint64_t *out_bytes) {
    MDB_cursor *cursor = NULL; MDB_val k, v;
    uint64_t entries = 0, bytes = 0;
    int rc;
    if (!out_entries || !out_bytes) return EINVAL;
    rc = mdb_cursor_open(txn, delta, &cursor);
    if (rc != 0) return rc;
    rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        uint64_t item_bytes = (uint64_t)k.mv_size + (uint64_t)v.mv_size;
        if (entries == UINT64_MAX || UINT64_MAX - bytes < item_bytes) {
            rc = MDB_BAD_VALSIZE;
            break;
        }
        entries++;
        bytes += item_bytes;
        rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    mdb_cursor_close(cursor);
    if (rc != MDB_NOTFOUND && rc != 0) return rc;
    *out_entries = entries;
    *out_bytes = bytes;
    return 0;
}

static int dblm_rebuild_journal_ensure_stats(MDB_txn *txn, MDB_dbi delta,
                                               DblmRebuildMeta *meta) {
    int rc;
    if (meta->journal_stats_valid) return 0;
    rc = dblm_rebuild_journal_stats(txn, delta, &meta->journal_entries, &meta->journal_bytes);
    if (rc == 0) meta->journal_stats_valid = 1;
    return rc;
}

static int dblm_rebuild_meta_key_is_reserved(const void *key, size_t key_len) {
    return (key_len == sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1 &&
            memcmp(key, FLAT_DBLM_REBUILD_SEQ_KEY, sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1) == 0) ||
           (key_len == 8 && memcmp(key, "\0orphans", 8) == 0);
}

static unsigned dblm_rebuild_journal_index_count_txn(MDB_txn *txn, FlatDblmGlobalEnv *global) {
    MDB_stat meta_stat;
    MDB_val seq_key, seq_value, orphan_key, orphan_value;
    unsigned rebuilds;
    int rc;
    rc = mdb_stat(txn, global->rebuild_dbi, &meta_stat);
    if (rc != 0) return 1;
    rebuilds = (unsigned)meta_stat.ms_entries;
    seq_key.mv_data = (void *)FLAT_DBLM_REBUILD_SEQ_KEY;
    seq_key.mv_size = sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1;
    orphan_key.mv_data = (void *)"\0orphans";
    orphan_key.mv_size = 8;
    if (rebuilds && mdb_get(txn, global->rebuild_dbi, &seq_key, &seq_value) == 0) rebuilds--;
    if (rebuilds && mdb_get(txn, global->rebuild_dbi, &orphan_key, &orphan_value) == 0) rebuilds--;
    return rebuilds;
}

static void dblm_rebuild_journal_active_dec(FlatDblmGlobalEnv *global) {
    if (!global) return;
    dblm_lock();
    if (global->rebuild_journal_active) global->rebuild_journal_active--;
    dblm_unlock();
}

static void dblm_rebuild_journal_active_inc(FlatDblmGlobalEnv *global) {
    if (!global) return;
    dblm_lock();
    if (global->rebuild_journal_active < UINT_MAX) global->rebuild_journal_active++;
    dblm_unlock();
}

static int dblm_rebuild_journal_needed(MDB_txn *txn, FlatDblmGlobalEnv *global) {
    unsigned count;
    if (!global) return 1;
    if (global->rebuild_journal_active) return 1;
    count = dblm_rebuild_journal_index_count_txn(txn, global);
    if (count) {
        dblm_lock();
        global->rebuild_journal_active = count;
        dblm_unlock();
        return 1;
    }
    if (global->perf_diag_enabled) {
        dblm_lock();
        global->diag_rebuild_journal_fast_skips++;
        dblm_unlock();
    }
    return 0;
}

static int dblm_rebuild_journal_check_limit(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                            const char *index_name, size_t index_name_len,
                                            const void *primary_key, size_t primary_len,
                                            const void *new_value, size_t new_len) {
    DblmRebuildMeta meta; MDB_dbi shadow, source, delta; MDB_val k, old;
    uint64_t entries, bytes, old_bytes = 0, new_bytes;
    int found = 0, rc, has_old = 0;
    rc = dblm_rebuild_meta_get(txn, global, index_name, index_name_len, &meta, &found);
    if (rc != 0 || !found) return rc;
    rc = dblm_rebuild_open_dbs(txn, &meta, &shadow, &source, &delta);
    if (rc != 0) return rc;
    rc = dblm_rebuild_journal_ensure_stats(txn, delta, &meta);
    if (rc != 0) return rc;
    k.mv_data = (void *)primary_key; k.mv_size = primary_len;
    rc = mdb_get(txn, delta, &k, &old);
    if (rc == 0) { has_old = 1; old_bytes = (uint64_t)primary_len + (uint64_t)old.mv_size; }
    else if (rc != MDB_NOTFOUND) return rc;
    entries = meta.journal_entries;
    bytes = meta.journal_bytes;
    if (has_old) {
        if (bytes < old_bytes) return MDB_BAD_VALSIZE;
        bytes -= old_bytes;
    } else {
        if (entries == UINT64_MAX) return MDB_BAD_VALSIZE;
        entries++;
    }
    new_bytes = (uint64_t)primary_len + (new_value ? (uint64_t)new_len + 1u : 1u);
    if (UINT64_MAX - bytes < new_bytes) return MDB_BAD_VALSIZE;
    bytes += new_bytes;
    if ((global->rebuild_journal_max_entries && entries > global->rebuild_journal_max_entries) ||
        (global->rebuild_journal_max_bytes && bytes > global->rebuild_journal_max_bytes))
        return DBLM_ERR_REBUILD_JOURNAL_LIMIT;
    return 0;
}

static int dblm_rebuild_journal_update(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                      const char *index_name, size_t index_name_len,
                                      const void *primary_key, size_t primary_len,
                                      const void *new_value, size_t new_len) {
    DblmRebuildMeta meta; MDB_dbi shadow, source, delta; MDB_val k, v, old;
    unsigned char *record = NULL; size_t record_len; uint64_t old_bytes = 0, new_bytes;
    int found = 0, rc, has_old = 0;
    rc = dblm_rebuild_meta_get(txn, global, index_name, index_name_len, &meta, &found);
    if (rc != 0 || !found) return rc;
    rc = dblm_rebuild_open_dbs(txn, &meta, &shadow, &source, &delta);
    if (rc != 0) return rc;
    rc = dblm_rebuild_journal_ensure_stats(txn, delta, &meta);
    if (rc != 0) return rc;
    record_len = new_value ? new_len + 1 : 1;
    record = (unsigned char *)malloc(record_len);
    if (!record) return ENOMEM;
    record[0] = new_value ? 1 : 0;
    if (new_value && new_len) memcpy(record + 1, new_value, new_len);
    k.mv_data = (void *)primary_key; k.mv_size = primary_len;
    rc = mdb_get(txn, delta, &k, &old);
    if (rc == 0) { has_old = 1; old_bytes = (uint64_t)primary_len + (uint64_t)old.mv_size; }
    else if (rc != MDB_NOTFOUND) { free(record); return rc; }
    if (has_old) {
        if (meta.journal_bytes < old_bytes) { free(record); return MDB_BAD_VALSIZE; }
        meta.journal_bytes -= old_bytes;
    } else {
        if (meta.journal_entries == UINT64_MAX) { free(record); return MDB_BAD_VALSIZE; }
        meta.journal_entries++;
    }
    new_bytes = (uint64_t)primary_len + (uint64_t)record_len;
    if (UINT64_MAX - meta.journal_bytes < new_bytes) { free(record); return MDB_BAD_VALSIZE; }
    meta.journal_bytes += new_bytes;
    meta.journal_stats_valid = 1;
    v.mv_data = record; v.mv_size = record_len;
    rc = mdb_put(txn, delta, &k, &v, 0);
    free(record);
    if (rc == 0) rc = dblm_rebuild_meta_put(txn, global, index_name, index_name_len, &meta);
    return rc;
}

static unsigned char *dblm_index_catalog_encode_v3(const FlatDblmIndexDef *def,
                                                    const char *physical_name, size_t *out_len) {
    size_t path_len, physical_len, n;
    unsigned char *record;
    if (!def || !physical_name || !out_len) return NULL;
    path_len = strlen(def->path); physical_len = strlen(physical_name);
    if (!path_len || path_len > FLAT_DBLM_INDEX_PATH_MAX || physical_len == 0 ||
        physical_len > FLAT_DBLM_INDEX_DBI_NAME_MAX ||
        strncmp(physical_name, FLAT_DBLM_INDEX_DBI_PREFIX, FLAT_DBLM_INDEX_DBI_PREFIX_LEN) != 0)
        return NULL;
    n = 5 + path_len + physical_len;
    record = (unsigned char *)malloc(n);
    if (!record) return NULL;
    record[0] = 3; record[1] = (unsigned char)(def->unique != 0); record[2] = 1;
    record[3] = (unsigned char)(path_len & 0xff); record[4] = (unsigned char)((path_len >> 8) & 0xff);
    memcpy(record + 5, def->path, path_len);
    memcpy(record + 5 + path_len, physical_name, physical_len);
    *out_len = n;
    return record;
}

typedef struct DblmExtractedKeys {
    unsigned char **keys;
    size_t *lens;
    size_t count;
    size_t capacity;
    size_t *hash_slots; /* open-addressed slots store key index + 1 */
    size_t hash_capacity;
} DblmExtractedKeys;

static void dblm_index_keys_free(DblmExtractedKeys *set) {
    size_t i;
    if (!set) return;
    for (i = 0; i < set->count; ++i) free(set->keys[i]);
    free(set->keys); free(set->lens); free(set->hash_slots);
    memset(set, 0, sizeof(*set));
}

static int dblm_index_encode_scalar(FlatStringPool *pool, const FlatValue *value,
                                    size_t max_key_size,
                                    unsigned char **out, size_t *out_len) {
    unsigned char *encoded = NULL;
    *out = NULL; *out_len = 0;
    if (value->tag == VAL_STR_INLINE || value->tag == VAL_STR_REF) {
        const void *bytes; size_t len;
        if (value->tag == VAL_STR_INLINE) { bytes = value->u.ins.bytes; len = value->u.ins.len; }
        else bytes = flat_pool_read(pool, value->u.ref_id, &len);
        if (!bytes || len > SIZE_MAX - 1) return 0;
        /* String keys carry a one-byte type tag. Reject values that cannot
         * be represented by an LMDB key before any index/primary mutation. */
        if (max_key_size == 0 || len >= max_key_size)
            return DBLM_ERR_INDEX_VALUE_TOO_LONG;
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

static int dblm_index_keys_reserve(DblmExtractedKeys *set, size_t needed) {
    size_t capacity;
    unsigned char **keys;
    size_t *lens;
    if (needed <= set->capacity) return 0;
    /* Multi-value paths can yield hundreds of distinct scalars. Grow the
     * descriptor arrays geometrically instead of reallocating on every key. */
    capacity = set->capacity ? set->capacity : 4;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2) { capacity = needed; break; }
        capacity *= 2;
    }
    if (capacity > SIZE_MAX / sizeof(*keys) ||
        capacity > SIZE_MAX / sizeof(*lens)) return -1;
    keys = (unsigned char **)realloc(set->keys, capacity * sizeof(*keys));
    if (!keys) return -1;
    set->keys = keys;
    lens = (size_t *)realloc(set->lens, capacity * sizeof(*lens));
    if (!lens) return -1;
    set->lens = lens;
    set->capacity = capacity;
    return 0;
}

static uint64_t dblm_index_key_hash(const unsigned char *key, size_t len) {
    uint64_t hash = UINT64_C(14695981039346656037);
    size_t i;
    for (i = 0; i < len; ++i) {
        hash ^= (uint64_t)key[i];
        hash *= UINT64_C(1099511628211);
    }
    /* Keep zero available as the empty-slot marker. */
    return hash ? hash : UINT64_C(1);
}

static int dblm_index_keys_hash_reserve(DblmExtractedKeys *set, size_t needed) {
    size_t capacity = set->hash_capacity ? set->hash_capacity : 8;
    size_t *slots;
    if (set->hash_capacity && needed <= set->hash_capacity - set->hash_capacity / 4)
        return 0;
    while (needed > capacity - capacity / 4) {
        if (capacity > SIZE_MAX / 2) return -1;
        capacity *= 2;
    }
    if (capacity > SIZE_MAX / sizeof(*slots)) return -1;
    slots = (size_t *)calloc(capacity, sizeof(*slots));
    if (!slots) return -1;
    if (set->hash_slots) {
        size_t i;
        for (i = 0; i < set->count; ++i) {
            size_t pos = (size_t)dblm_index_key_hash(set->keys[i], set->lens[i]) & (capacity - 1);
            while (slots[pos]) pos = (pos + 1) & (capacity - 1);
            slots[pos] = i + 1;
        }
    }
    free(set->hash_slots);
    set->hash_slots = slots;
    set->hash_capacity = capacity;
    return 0;
}

static int dblm_index_keys_contains(const DblmExtractedKeys *set,
                                    const unsigned char *key, size_t len) {
    uint64_t hash;
    size_t pos;
    if (!set || !set->hash_capacity || !set->hash_slots) return 0;
    hash = dblm_index_key_hash(key, len);
    pos = (size_t)hash & (set->hash_capacity - 1);
    while (set->hash_slots[pos]) {
        size_t index = set->hash_slots[pos] - 1;
        if (set->lens[index] == len &&
            memcmp(set->keys[index], key, len) == 0) return 1;
        pos = (pos + 1) & (set->hash_capacity - 1);
    }
    return 0;
}

static int dblm_index_keys_add(DblmExtractedKeys *set, unsigned char *key, size_t len) {
    uint64_t hash;
    size_t pos;
    if (set->hash_capacity == 0 && dblm_index_keys_hash_reserve(set, 1) != 0) {
        free(key);
        return -1;
    }
    hash = dblm_index_key_hash(key, len);
    pos = (size_t)hash & (set->hash_capacity - 1);
    while (set->hash_slots[pos]) {
        size_t index = set->hash_slots[pos] - 1;
        if (set->lens[index] == len && memcmp(set->keys[index], key, len) == 0) {
            free(key);
            return 0;
        }
        pos = (pos + 1) & (set->hash_capacity - 1);
    }
    if (set->count == SIZE_MAX ||
        dblm_index_keys_hash_reserve(set, set->count + 1) != 0 ||
        dblm_index_keys_reserve(set, set->count + 1) != 0) {
        free(key);
        return -1;
    }
    /* A hash-table growth may have changed the slot layout. */
    pos = (size_t)hash & (set->hash_capacity - 1);
    while (set->hash_slots[pos]) pos = (pos + 1) & (set->hash_capacity - 1);
    set->keys[set->count] = key;
    set->lens[set->count] = len;
    set->hash_slots[pos] = set->count + 1;
    set->count++;
    return 0;
}

/* FLJ1 scalar extraction keeps strings and values as non-owning views until
 * the encoded LMDB posting key is materialized. Numeric conversion mirrors
 * the FlatValue index encoder, including its double-based ordering bytes. */
static int dblm_index_encode_binary_scalar(const FlatJsonBinaryValue *value,
                                           size_t max_key_size,
                                           unsigned char **out, size_t *out_len) {
    FlatJsonBinaryType type;
    unsigned char *encoded = NULL;
    *out = NULL;
    *out_len = 0;
    if (flat_json_binary_type(value, &type) != 0) return -1;
    if (type == FLAT_JSON_BINARY_STRING) {
        const char *bytes = NULL;
        size_t len = 0;
        if (flat_json_binary_string(value, &bytes, &len) != 0) return -1;
        if (len > SIZE_MAX - 1) return DBLM_ERR_INDEX_VALUE_TOO_LONG;
        if (max_key_size == 0 || len >= max_key_size)
            return DBLM_ERR_INDEX_VALUE_TOO_LONG;
        encoded = (unsigned char *)malloc(len + 1);
        if (!encoded) return -1;
        encoded[0] = 1;
        if (len) memcpy(encoded + 1, bytes, len);
        *out_len = len + 1;
    } else if (type == FLAT_JSON_BINARY_BOOL) {
        int boolean = 0;
        if (flat_json_binary_bool(value, &boolean) != 0) return -1;
        encoded = (unsigned char *)malloc(2);
        if (!encoded) return -1;
        encoded[0] = 3;
        encoded[1] = boolean ? 1 : 0;
        *out_len = 2;
    } else if (type == FLAT_JSON_BINARY_NUMBER) {
        uint8_t number_class = 0, storage = 0;
        uint64_t payload = 0, bits;
        double number;
        if (flat_json_binary_number_parts(value, &number_class, &storage, &payload) != 0)
            return -1;
        (void)number_class;
        switch (storage) {
        case FLAT_NUM_STOR_F64:
            memcpy(&number, &payload, sizeof(number));
            break;
        case FLAT_NUM_STOR_F32: {
            uint32_t raw = (uint32_t)payload;
            float f;
            memcpy(&f, &raw, sizeof(f));
            number = (double)f;
            break;
        }
        case FLAT_NUM_STOR_U8: number = (double)(uint8_t)payload; break;
        case FLAT_NUM_STOR_U16: number = (double)(uint16_t)payload; break;
        case FLAT_NUM_STOR_U32: number = (double)(uint32_t)payload; break;
        case FLAT_NUM_STOR_U64: number = (double)payload; break;
        case FLAT_NUM_STOR_S8: number = (double)(int8_t)(uint8_t)payload; break;
        case FLAT_NUM_STOR_S16: number = (double)(int16_t)(uint16_t)payload; break;
        case FLAT_NUM_STOR_S32: number = (double)(int32_t)(uint32_t)payload; break;
        case FLAT_NUM_STOR_S64: number = (double)(int64_t)payload; break;
        default: return -1;
        }
        if (isnan(number)) return 0;
        if (number == 0.0) number = 0.0;
        memcpy(&bits, &number, sizeof(bits));
        encoded = (unsigned char *)malloc(9);
        if (!encoded) return -1;
        encoded[0] = 2;
        {
            int i;
            for (i = 0; i < 8; ++i)
                encoded[i + 1] = (unsigned char)(bits >> (56 - i * 8));
        }
        *out_len = 9;
    } else {
        /* NULL, OBJECT and ARRAY are deliberately not scalar index values. */
        return 0;
    }
    *out = encoded;
    return 1;
}

static int dblm_index_extract_binary_document(const FlatDblmIndexDef *def,
                                              const FlatJsonBinaryDoc *binary,
                                              size_t max_key_size,
                                              DblmExtractedKeys *out) {
    FlatJsonBinaryValue value;
    char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
    char *part, *save = NULL;
    uint64_t i, count = 0;
    int rc = 0;
    int root_path;
    memset(out, 0, sizeof(*out));
    if (!def || !binary || !binary->opened ||
        flat_json_binary_root(binary, &value) != 0) return -1;
    root_path = strcmp(def->path, "$") == 0;
    if (!root_path) {
        if (strlen(def->path) > FLAT_DBLM_INDEX_PATH_MAX) return -1;
        memcpy(path, def->path, strlen(def->path) + 1);
        part = strtok_r(path, ".", &save);
        while (part) {
            FlatJsonBinaryValue next;
            if (flat_json_binary_object_get(&value, part, strlen(part), &next) != 0)
                return 0; /* Missing member or non-object ancestor. */
            value = next;
            part = strtok_r(NULL, ".", &save);
        }
    }
    {
        FlatJsonBinaryType type;
        if (flat_json_binary_type(&value, &type) != 0) return -1;
        if (type == FLAT_JSON_BINARY_ARRAY && !root_path) {
            if (flat_json_binary_array_count(&value, &count) != 0) return -1;
            for (i = 0; i < count; ++i) {
                FlatJsonBinaryValue item;
                unsigned char *key = NULL;
                size_t key_len = 0;
                int er;
                if (flat_json_binary_array_get(&value, i, &item) != 0) { rc = -1; break; }
                er = dblm_index_encode_binary_scalar(&item, max_key_size, &key, &key_len);
                if (er < 0) { rc = er; break; }
                if (er > 0 && dblm_index_keys_add(out, key, key_len) != 0) { rc = -1; break; }
            }
        } else {
            unsigned char *key = NULL;
            size_t key_len = 0;
            int er = dblm_index_encode_binary_scalar(&value, max_key_size, &key, &key_len);
            if (er < 0) rc = er;
            else if (er > 0 && dblm_index_keys_add(out, key, key_len) != 0) rc = -1;
        }
    }
    if (rc < 0) dblm_index_keys_free(out);
    return rc;
}

static int dblm_index_extract_binary_storage(const FlatDblmIndexDef *def,
                                             const void *stored, size_t stored_len,
                                             size_t max_key_size,
                                             DblmExtractedKeys *out) {
    FlatJsonBinaryDoc binary;
    int rc;
    memset(&binary, 0, sizeof(binary));
    /* Primary FLJ1 values read from this environment are writer-owned; local
     * bounds in accessors suffice for build/check/rebuild scans. */
    if (flat_json_binary_open_fast(&binary, stored, stored_len) != 0) {
        memset(out, 0, sizeof(*out));
        return -1;
    }
    rc = dblm_index_extract_binary_document(def, &binary, max_key_size, out);
    flat_json_binary_close(&binary);
    return rc;
}

static void dblm_json_document_destroy(DblmJsonDocument *doc) {
    if (!doc) return;
    if (doc->coll) flat_coll_destroy(doc->coll);
    if (doc->pool) flat_pool_destroy(doc->pool);
    memset(doc, 0, sizeof(*doc));
}

static int dblm_json_document_init(DblmJsonDocument *doc, const void *json,
                                   size_t json_len) {
    int parse_rc;
    memset(doc, 0, sizeof(*doc));
    if (json_len == SIZE_MAX) return 0;
    doc->pool = flat_pool_create();
    doc->coll = flat_coll_create();
    if (!doc->pool || !doc->coll) {
        dblm_json_document_destroy(doc);
        return -1;
    }
    parse_rc = flat_json_query_parse_value(json, json_len, doc->pool,
                                           doc->coll, &doc->value);
    if (parse_rc < 0) {
        dblm_json_document_destroy(doc);
        return -1;
    }
    doc->valid = parse_rc == 0;
    return 0;
}

/* Format-1 storage is explicitly JSON, unlike format-0's historical
 * text/query fallback. Do not use flat_json_query_parse_value() here because
 * it intentionally converts non-JSON UTF-8 text into a JSON string. */
static int dblm_json_document_init_strict(DblmJsonDocument *doc, const void *json,
                                          size_t json_len) {
    char *text;
    int parse_rc;
    size_t i;
    int only_ws = 1;
    memset(doc, 0, sizeof(*doc));
    if ((!json && json_len) || json_len == 0 || json_len == SIZE_MAX ||
        memchr(json, 0, json_len) != NULL) return 0;
    for (i = 0; i < json_len; ++i) {
        unsigned char c = ((const unsigned char *)json)[i];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
            only_ws = 0;
            break;
        }
    }
    if (only_ws) return 0;
    text = (char *)malloc(json_len + 1);
    if (!text) return -1;
    memcpy(text, json, json_len);
    text[json_len] = '\0';
    doc->pool = flat_pool_create();
    doc->coll = flat_coll_create();
    if (!doc->pool || !doc->coll) {
        free(text);
        dblm_json_document_destroy(doc);
        return -1;
    }
    parse_rc = flat_json_parse(text, &doc->value, doc->pool, doc->coll);
    free(text);
    if (parse_rc != 0) {
        dblm_json_document_destroy(doc);
        return 0;
    }
    doc->valid = 1;
    return 0;
}


/* Extracts from a shared parsed document. Each old/new JSON value is parsed
 * once per write, regardless of the number of READY secondary indexes. */
static int dblm_index_extract_document(const FlatDblmIndexDef *def,
                                       const DblmJsonDocument *doc,
                                       size_t max_key_size,
                                       DblmExtractedKeys *out) {
    FlatValue value;
    char path[FLAT_DBLM_INDEX_PATH_MAX + 1], *part, *save = NULL;
    int rc = 0, root_path;
    memset(out, 0, sizeof(*out));
    if (!doc || !doc->valid) return 0;
    value = doc->value;
    root_path = strcmp(def->path, "$") == 0;
    if (root_path) {
        /* A root index indexes the root scalar itself. Arrays are not expanded
         * into postings here: `$ = value` compares the whole root value. */
        if (value.tag != VAL_OBJECT && value.tag != VAL_LIST) {
            unsigned char *key = NULL; size_t key_len = 0;
            int er = dblm_index_encode_scalar(doc->pool, &value, max_key_size,
                                              &key, &key_len);
            if (er < 0) rc = er;
            else if (er > 0 && dblm_index_keys_add(out, key, key_len) != 0) rc = -1;
        }
        goto done;
    }
    if (value.tag != VAL_OBJECT) goto done;
    snprintf(path, sizeof(path), "%s", def->path);
    part = strtok_r(path, ".", &save);
    while (part) {
        FlatValue next;
        if (value.tag != VAL_OBJECT ||
            flat_obj_get(doc->coll, value.u.coll_id, part, &next) != 0)
            goto done;
        value = next;
        part = strtok_r(NULL, ".", &save);
    }
    if (value.tag == VAL_LIST) {
        int len = 0, i;
        if (flat_list_len(doc->coll, value.u.coll_id, &len) != 0 || len < 0)
            goto done;
        for (i = 0; i < len; ++i) {
            FlatValue item; unsigned char *key = NULL; size_t key_len = 0;
            int er;
            if (flat_list_get(doc->coll, value.u.coll_id, (uint32_t)i, &item) != 0)
                continue;
            er = dblm_index_encode_scalar(doc->pool, &item, max_key_size,
                                          &key, &key_len);
            if (er < 0) { rc = er; goto done; }
            if (er > 0 && dblm_index_keys_add(out, key, key_len) != 0) {
                rc = -1; goto done;
            }
        }
    } else {
        unsigned char *key = NULL; size_t key_len = 0;
        int er = dblm_index_encode_scalar(doc->pool, &value, max_key_size,
                                          &key, &key_len);
        if (er < 0) rc = er;
        else if (er > 0 && dblm_index_keys_add(out, key, key_len) != 0) rc = -1;
    }
done:
    if (rc < 0) dblm_index_keys_free(out);
    return rc;
}

/* Primary records use the environment-selected representation. Rebuild and
 * consistency-check paths must decode FLJ1 instead of treating it as JSON. */
static int dblm_index_extract_storage(FlatDblmGlobalEnv *global,
                                      const FlatDblmIndexDef *def,
                                      const void *stored, size_t stored_len,
                                      size_t max_key_size, DblmExtractedKeys *out) {
    DblmJsonDocument doc;
    int rc;
    memset(&doc, 0, sizeof(doc));
    if (global && global->json_format == 1u)
        return dblm_index_extract_binary_storage(def, stored, stored_len,
                                                 max_key_size, out);
    rc = dblm_json_document_init(&doc, stored, stored_len);
    if (rc != 0) {
        dblm_json_document_destroy(&doc);
        memset(out, 0, sizeof(*out));
        return rc;
    }
    rc = dblm_index_extract_document(def, &doc, max_key_size, out);
    dblm_json_document_destroy(&doc);
    return rc;
}

static int dblm_index_insert(MDB_txn *txn, MDB_dbi dbi, int unique,
                             const void *index_key, size_t index_len,
                             const void *primary_key, size_t primary_len) {
    MDB_val k, v; int rc;
    k.mv_data = (void *)index_key; k.mv_size = index_len;
    v.mv_data = (void *)primary_key; v.mv_size = primary_len;
    if (unique) {
        unsigned int flags = 0;
        rc = mdb_dbi_flags(txn, dbi, &flags);
        if (rc != 0) return rc;
        rc = mdb_put(txn, dbi, &k, &v, (flags & MDB_DUPSORT) ? MDB_NODUPDATA : MDB_NOOVERWRITE);
    } else rc = mdb_put(txn, dbi, &k, &v, MDB_NODUPDATA);
    return rc;
}

static int dblm_index_remove(MDB_txn *txn, MDB_dbi dbi, int unique,
                             const void *index_key, size_t index_len,
                             const void *primary_key, size_t primary_len) {
    MDB_val k, v; int rc;
    k.mv_data = (void *)index_key; k.mv_size = index_len;
    if (unique) {
        unsigned int flags = 0;
        rc = mdb_dbi_flags(txn, dbi, &flags);
        if (rc != 0) return rc;
        rc = mdb_get(txn, dbi, &k, &v);
        if (rc == MDB_NOTFOUND) return 0;
        if (rc != 0) return rc;
        if (v.mv_size != primary_len || memcmp(v.mv_data, primary_key, primary_len) != 0) return 0;
        if (flags & MDB_DUPSORT) {
            v.mv_data = (void *)primary_key; v.mv_size = primary_len;
            rc = mdb_del(txn, dbi, &k, &v);
            return rc == MDB_NOTFOUND ? 0 : rc;
        }
        return mdb_del(txn, dbi, &k, NULL);
    }
    v.mv_data = (void *)primary_key; v.mv_size = primary_len;
    rc = mdb_del(txn, dbi, &k, &v);
    return rc == MDB_NOTFOUND ? 0 : rc;
}

typedef struct DblmCatalogCacheLoadContext {
    FlatDblmGlobalEnv *global;
    MDB_txn *txn;
} DblmCatalogCacheLoadContext;

static int dblm_catalog_cache_load(void *opaque, FlatDblmIndexDef **out_defs,
                                   size_t *out_count) {
    DblmCatalogCacheLoadContext *context = (DblmCatalogCacheLoadContext *)opaque;
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    FlatDblmIndexDef *defs = NULL;
    size_t count = 0;
    int rc;
    uint64_t load_started = 0;
    if (!context || !context->global || !context->txn || !out_defs || !out_count)
        return EINVAL;
    if (context->global->perf_diag_enabled) {
        load_started = dblm_perf_now_ns();
        dblm_lock(); context->global->diag_catalog_loads++; dblm_unlock();
    }
    *out_defs = NULL;
    *out_count = 0;
    defs = (FlatDblmIndexDef *)calloc(FLAT_DBLM_MAX_INDEXES, sizeof(*defs));
    if (!defs) return ENOMEM;
    rc = mdb_cursor_open(context->txn, context->global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == 0) {
        if (count >= FLAT_DBLM_MAX_INDEXES ||
            dblm_index_catalog_decode(&value, key.mv_data, key.mv_size, &defs[count]) != 0) {
            rc = MDB_BAD_VALSIZE;
            break;
        }
        count++;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    if (cursor) mdb_cursor_close(cursor);
    if (rc == MDB_NOTFOUND) rc = 0;
    if (rc != 0) {
        free(defs);
        goto load_done;
    }
    if (count == 0) {
        free(defs);
        defs = NULL;
    } else {
        FlatDblmIndexDef *compact = (FlatDblmIndexDef *)realloc(defs, count * sizeof(*defs));
        if (compact) defs = compact;
    }
    *out_defs = defs;
    *out_count = count;
    rc = 0;
load_done:
    if (context->global->perf_diag_enabled && load_started) {
        uint64_t load_ended = dblm_perf_now_ns();
        dblm_lock();
        if (load_ended >= load_started) context->global->diag_catalog_load_ns += load_ended - load_started;
        dblm_unlock();
    }
    return rc;
}

typedef struct DblmIndexDefsView {
    const FlatDblmIndexDef *defs;
    size_t count;
    FlatDblmCatalogCacheVersion *cache_lease;
} DblmIndexDefsView;

static void dblm_index_defs_view_clear(DblmIndexDefsView *view) {
    if (!view) return;
    if (view->cache_lease) flat_dblm_catalog_cache_release(view->cache_lease);
    memset(view, 0, sizeof(*view));
}

static int dblm_index_defs_scan_direct(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                       FlatDblmTransaction *tx_owner,
                                       FlatDblmIndexDef *stack_defs, size_t *out_count) {
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    size_t n = 0;
    int rc;
    if (global->perf_diag_enabled) {
        uint64_t direct_started = dblm_perf_now_ns();
        dblm_lock(); global->diag_catalog_direct_requests++; dblm_unlock();
        rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
        if (rc == 0) rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
        while (rc == 0) {
            if (n >= FLAT_DBLM_MAX_INDEXES ||
                dblm_index_catalog_decode(&value, key.mv_data, key.mv_size, &stack_defs[n]) != 0) {
                rc = MDB_BAD_VALSIZE;
                break;
            }
            n++;
            rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
        }
        if (cursor) mdb_cursor_close(cursor);
        {
            uint64_t direct_ended = dblm_perf_now_ns();
            dblm_lock();
            if (direct_ended >= direct_started) global->diag_catalog_direct_ns += direct_ended - direct_started;
            dblm_unlock();
        }
        if (rc == MDB_NOTFOUND) rc = 0;
        if (rc != 0) return rc;
        *out_count = n;
        if (tx_owner) {
            if (n) {
                tx_owner->index_defs = (FlatDblmIndexDef *)malloc(n * sizeof(*tx_owner->index_defs));
                if (!tx_owner->index_defs) return ENOMEM;
                memcpy(tx_owner->index_defs, stack_defs, n * sizeof(*stack_defs));
            }
            tx_owner->index_def_count = n;
            tx_owner->index_defs_cached = 1;
        }
        return 0;
    }
    rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == 0) {
        if (n >= FLAT_DBLM_MAX_INDEXES ||
            dblm_index_catalog_decode(&value, key.mv_data, key.mv_size, &stack_defs[n]) != 0) {
            rc = MDB_BAD_VALSIZE;
            break;
        }
        n++;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    if (cursor) mdb_cursor_close(cursor);
    if (rc == MDB_NOTFOUND) {
        *out_count = n;
        if (tx_owner) {
            if (n) {
                tx_owner->index_defs = (FlatDblmIndexDef *)malloc(n * sizeof(*tx_owner->index_defs));
                if (!tx_owner->index_defs) return ENOMEM;
                memcpy(tx_owner->index_defs, stack_defs, n * sizeof(*stack_defs));
            }
            tx_owner->index_def_count = n;
            tx_owner->index_defs_cached = 1;
        }
        return 0;
    }
    return rc;
}

static int dblm_index_defs_txn(FlatDblmGlobalEnv *global, MDB_txn *txn,
                               FlatDblmTransaction *tx_owner, int use_global_cache,
                               FlatDblmIndexDef *stack_defs, DblmIndexDefsView *view) {
    FlatDblmCatalogCacheVersion *version = NULL;
    int rc;
    memset(view, 0, sizeof(*view));
    if (tx_owner && tx_owner->index_defs_cached) {
        if (global->perf_diag_enabled) {
            dblm_lock(); global->diag_catalog_tx_snapshots++; dblm_unlock();
        }
        view->count = tx_owner->index_def_count;
        if (view->count) {
            memcpy(stack_defs, tx_owner->index_defs, view->count * sizeof(*stack_defs));
            view->defs = stack_defs;
        }
        return 0;
    }
    if (!tx_owner && use_global_cache) {
        uint64_t epoch = 0, generation = 0;
        DblmCatalogCacheLoadContext context;
        size_t cached_count = 0;
        uint64_t meta_started = 0, acquire_started = 0;
        if (global->perf_diag_enabled) {
            meta_started = dblm_perf_now_ns();
            dblm_lock(); global->diag_catalog_cache_requests++; global->diag_catalog_meta_reads++; dblm_unlock();
        }
        rc = dblm_catalog_identity_get(txn, global->meta_dbi, &epoch, &generation);
        if (global->perf_diag_enabled) {
            uint64_t meta_ended = dblm_perf_now_ns();
            dblm_lock();
            if (meta_ended >= meta_started) global->diag_catalog_meta_ns += meta_ended - meta_started;
            dblm_unlock();
        }
        if (rc != 0) return rc;

        /* Acquire a caller reference while the shared lease pointer is
         * protected. A concurrent thread may otherwise drop the last lease
         * and free the version between the pointer check and try_acquire. */
        dblm_lock();
        if (global->catalog_lease_version &&
            (global->catalog_lease_epoch != epoch ||
             global->catalog_lease_generation != generation))
            dblm_catalog_lease_drop_locked(global);
        if (global->catalog_lease_version &&
            global->catalog_lease_epoch == epoch &&
            global->catalog_lease_generation == generation) {
            rc = flat_dblm_catalog_cache_try_acquire(global->path, epoch, generation, &version);
            if (rc != 0) dblm_catalog_lease_drop_locked(global);
        } else {
            rc = ENOENT;
        }
        dblm_unlock();

        if (rc == ENOENT) {
            context.global = global;
            context.txn = txn;
            if (global->perf_diag_enabled) acquire_started = dblm_perf_now_ns();
            rc = flat_dblm_catalog_cache_acquire(global->path, epoch, generation,
                                                  dblm_catalog_cache_load, &context, &version);
            if (global->perf_diag_enabled) {
                uint64_t acquire_ended = dblm_perf_now_ns();
                dblm_lock();
                if (acquire_ended >= acquire_started) global->diag_catalog_acquire_ns += acquire_ended - acquire_started;
                dblm_unlock();
            }
            if (rc != 0) return rc;

            /* The acquire above owns the caller's reference. Publish a
             * separate lease reference only if no other thread installed one
             * in the meantime. */
            dblm_lock();
            if (global->catalog_lease_version &&
                (global->catalog_lease_epoch != epoch ||
                 global->catalog_lease_generation != generation))
                dblm_catalog_lease_drop_locked(global);
            if (!global->catalog_lease_version) {
                FlatDblmCatalogCacheVersion *lease_version = NULL;
                if (flat_dblm_catalog_cache_try_acquire(global->path, epoch, generation,
                                                        &lease_version) == 0) {
                    global->catalog_lease_version = lease_version;
                    global->catalog_lease_epoch = epoch;
                    global->catalog_lease_generation = generation;
                }
            }
            dblm_unlock();
        } else if (rc != 0) {
            return rc;
        }

        view->defs = flat_dblm_catalog_cache_defs(version, &cached_count);
        if (cached_count > FLAT_DBLM_MAX_INDEXES || (cached_count && !view->defs)) {
            dblm_lock();
            if (global->catalog_lease_version == version)
                dblm_catalog_lease_drop_locked(global);
            dblm_unlock();
            flat_dblm_catalog_cache_release(version);
            return MDB_BAD_VALSIZE;
        }
        if (global->perf_diag_enabled && cached_count) {
            dblm_lock();
            global->diag_catalog_defs += cached_count;
            dblm_unlock();
        }
        view->count = cached_count;
        view->cache_lease = version;
        return 0;
    }
    rc = dblm_index_defs_scan_direct(txn, global, tx_owner, stack_defs, &view->count);
    if (rc != 0) return rc;
    view->defs = stack_defs;
    return 0;
}

static int dblm_index_open_ready(FlatDblmGlobalEnv *global, MDB_txn *txn,
                                 const FlatDblmIndexDef *defs, size_t count, MDB_dbi *dbis) {
    int global_index = dblm_global_index_of(global);
    uint64_t txnid = (uint64_t)mdb_txn_id(txn);
    size_t i;
    int rc = 0;
    if (global_index < 0) return EINVAL;
    dblm_lock();
    if (global->perf_diag_enabled) {
        FlatDblmDbiRegistryEntry *scan;
        uint64_t scanned = 0;
        uint64_t started = dblm_perf_now_ns();
        for (scan = flat_dblm_dbi_registry_env[global_index]; scan; scan = scan->next) scanned++;
        {
            uint64_t ended = dblm_perf_now_ns();
            global->diag_registry_batch_opens++;
            global->diag_registry_entries_in_list += scanned;
            if (ended >= started) global->diag_registry_scan_ns += ended - started;
        }
    }
    for (i = 0; i < count; ++i) {
        if (!defs[i].ready) { dbis[i] = 0; continue; }
        if (global->perf_diag_enabled) global->diag_registry_lookups++;
        rc = dblm_index_dbi_open_locked(txn, global, global_index, txnid,
                                        defs[i].physical_name, 0, &dbis[i]);
        if (rc != 0) break;
    }
    dblm_unlock();
    return rc;
}

static int dblm_index_update_record_ex(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                      FlatDblmTransaction *tx_owner, int use_global_cache,
                                      const void *primary_key, size_t primary_len,
                                      MDB_val *old_record, int *old_lookup_done,
                                      int *old_found,
                                      const void *new_value, size_t new_len,
                                      const void *new_storage_value, size_t new_storage_len,
                                      const DblmJsonDocument *new_doc_input) {
    FlatDblmIndexDef stack_defs[FLAT_DBLM_MAX_INDEXES];
    DblmIndexDefsView index_defs;
    MDB_dbi dbis[FLAT_DBLM_MAX_INDEXES];
    DblmExtractedKeys old_sets[FLAT_DBLM_MAX_INDEXES] = {0};
    DblmExtractedKeys new_sets[FLAT_DBLM_MAX_INDEXES] = {0};
    DblmJsonDocument old_doc, new_doc;
    FlatJsonBinaryDoc old_binary, new_binary;
    int old_doc_ready = 0, new_doc_ready = 0, old_binary_ready = 0, new_binary_ready = 0;
    int new_extract_from_doc = 0;
    int has_ready = 0;
    size_t i, j;
    size_t max_key_size = (size_t)mdb_env_get_maxkeysize(global->env);
    int rc = dblm_index_defs_txn(global, txn, tx_owner, use_global_cache, stack_defs, &index_defs);
    if (rc != 0) return rc;
    rc = dblm_index_open_ready(global, txn, index_defs.defs, index_defs.count, dbis);
    if (rc != 0) goto done;
    for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready) { has_ready = 1; break; }
    memset(&old_doc, 0, sizeof(old_doc)); memset(&new_doc, 0, sizeof(new_doc));
    memset(&old_binary, 0, sizeof(old_binary)); memset(&new_binary, 0, sizeof(new_binary));
    if (!has_ready) { rc = 0; goto done; }
    if (!*old_lookup_done) {
        MDB_val primary;
        primary.mv_data = (void *)primary_key; primary.mv_size = primary_len;
        rc = mdb_get(txn, global->dbi, &primary, old_record);
        *old_lookup_done = 1;
        if (rc == 0) *old_found = 1;
        else if (rc == MDB_NOTFOUND) { *old_found = 0; rc = 0; }
        else goto done;
    }
    if (*old_found && global->json_format == 1u) {
        if (flat_json_binary_open_fast(&old_binary, old_record->mv_data,
                                       old_record->mv_size) != 0) {
            rc = ENOMEM;
            goto done;
        }
        old_binary_ready = 1;
    } else if (*old_found) {
        rc = dblm_json_document_init(&old_doc, old_record->mv_data, old_record->mv_size);
        if (rc != 0) goto done;
        old_doc_ready = 1;
    }
    if (new_value && global->json_format == 1u) {
        if (new_doc_input && new_doc_input->valid) {
            new_doc = *new_doc_input;
            new_doc_ready = 0;
            new_extract_from_doc = 1;
        } else if (!new_storage_value ||
                   flat_json_binary_open_fast(&new_binary, new_storage_value,
                                              new_storage_len) != 0) {
            rc = MDB_BAD_VALSIZE;
            goto done;
        } else {
            new_binary_ready = 1;
        }
    }
    if (new_value && global->json_format != 1u) {
        if (new_doc_input) {
            new_doc = *new_doc_input;
            new_doc_ready = 0; /* caller owns the parsed document */
        } else {
            rc = dblm_json_document_init(&new_doc, new_value, new_len);
            if (rc != 0) goto done;
            new_doc_ready = 1;
        }
    }
    for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready) {
        if (*old_found) {
            int er = global->json_format == 1u
                ? dblm_index_extract_binary_document(&index_defs.defs[i], &old_binary,
                        max_key_size, &old_sets[i])
                : dblm_index_extract_document(&index_defs.defs[i], &old_doc, max_key_size, &old_sets[i]);
            if (er < 0) { rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM; goto done; }
        }
        if (new_value) {
            int er = global->json_format == 1u
                ? (new_extract_from_doc
                    ? dblm_index_extract_document(&index_defs.defs[i], &new_doc,
                            max_key_size, &new_sets[i])
                    : dblm_index_extract_binary_document(&index_defs.defs[i],
                            &new_binary, max_key_size, &new_sets[i]))
                : dblm_index_extract_document(&index_defs.defs[i], &new_doc,
                        max_key_size, &new_sets[i]);
            if (er < 0) { rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM; goto done; }
        }
        if (index_defs.defs[i].unique) for (j = 0; j < new_sets[i].count; ++j) {
            MDB_val k, existing; k.mv_data = new_sets[i].keys[j]; k.mv_size = new_sets[i].lens[j];
            rc = mdb_get(txn, dbis[i], &k, &existing);
            if (rc == 0) {
                if (existing.mv_size != primary_len || memcmp(existing.mv_data, primary_key, primary_len) != 0) { rc = MDB_KEYEXIST; goto done; }
                rc = 0;
            } else if (rc == MDB_NOTFOUND) rc = 0; else goto done;
        }
    }
    if (dblm_rebuild_journal_needed(txn, global)) {
        /* Preflight every pending rebuild before mutating active indexes or the
         * primary record. This keeps a limit rejection operation-atomic even
         * inside an explicit caller-owned LMDB transaction. */
        for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready) {
            rc = dblm_rebuild_journal_check_limit(txn, global, index_defs.defs[i].name,
                                                  strlen(index_defs.defs[i].name),
                                                  primary_key, primary_len, new_value, new_len);
            if (rc != 0) goto done;
        }
    }
    /* Keep unchanged extracted values in place. In particular, changing an
     * unrelated JSON field must not dirty READY secondary-index pages. The
     * extracted sets are already hash-deduplicated, so membership checks are
     * expected O(1) and preserve multi-value index semantics. */
    for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready)
        for (j = 0; j < old_sets[i].count; ++j) {
            if (dblm_index_keys_contains(&new_sets[i], old_sets[i].keys[j],
                                         old_sets[i].lens[j])) continue;
            rc = dblm_index_remove(txn, dbis[i], index_defs.defs[i].unique,
                                   old_sets[i].keys[j], old_sets[i].lens[j],
                                   primary_key, primary_len);
            if (rc != 0) goto done;
        }
    for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready)
        for (j = 0; j < new_sets[i].count; ++j) {
            if (dblm_index_keys_contains(&old_sets[i], new_sets[i].keys[j],
                                         new_sets[i].lens[j])) continue;
            rc = dblm_index_insert(txn, dbis[i], index_defs.defs[i].unique,
                                   new_sets[i].keys[j], new_sets[i].lens[j],
                                   primary_key, primary_len);
            if (rc != 0) goto done;
        }
    if (global->rebuild_journal_active) {
        /* If an online rebuild is registered for this index, journal the latest
         * primary value in the same LMDB write transaction as the active-index
         * maintenance and primary-record mutation. */
        for (i = 0; i < index_defs.count; ++i) if (index_defs.defs[i].ready) {
            rc = dblm_rebuild_journal_update(txn, global, index_defs.defs[i].name,
                                             strlen(index_defs.defs[i].name),
                                             primary_key, primary_len, new_value, new_len);
            if (rc != 0) goto done;
        }
    }
    rc = 0;
done:
    dblm_index_defs_view_clear(&index_defs);
    if (old_binary_ready) flat_json_binary_close(&old_binary);
    if (new_binary_ready) flat_json_binary_close(&new_binary);
    if (old_doc_ready) dblm_json_document_destroy(&old_doc);
    if (new_doc_ready) dblm_json_document_destroy(&new_doc);
    for (i = 0; i < FLAT_DBLM_MAX_INDEXES; ++i) { dblm_index_keys_free(&old_sets[i]); dblm_index_keys_free(&new_sets[i]); }
    return rc;
}

static int dblm_index_update_record(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                   FlatDblmTransaction *tx_owner, int use_global_cache,
                                   const void *primary_key, size_t primary_len,
                                   const void *old_value, size_t old_len,
                                   const void *new_value, size_t new_len) {
    MDB_val old_record;
    int lookup_done = 1, old_found = old_value != NULL;
    old_record.mv_data = (void *)old_value;
    old_record.mv_size = old_len;
    return dblm_index_update_record_ex(txn, global, tx_owner, use_global_cache,
            primary_key, primary_len, &old_record, &lookup_done, &old_found,
            new_value, new_len, NULL, 0, NULL);
}

static int dblm_index_build_internal(FlatDblmRuntime *rt, uint32_t id,
                          const char *name, size_t name_len,
                          int rebuild, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_cursor *cursor = NULL; MDB_dbi index_dbi = 0;
    MDB_val k, v, catalog_value; char dbname[FLAT_DBLM_INDEX_DBI_PREFIX_LEN + FLAT_DBLM_INDEX_NAME_MAX + 1];
    FlatDblmIndexDef def; int rc, publish_gate = 0; uint64_t build_txnid = 0; unsigned int dbi_flags = 0; unsigned char *record = NULL;
    const char *op = rebuild ? "index.rebuild" : "index.build";
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.name"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, op) != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &catalog_value);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found"); return -1; }
    if (rc != 0) goto fail;
    memset(&def, 0, sizeof(def));
    if (dblm_index_catalog_decode(&catalog_value, name, name_len, &def) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    if (def.ready && !rebuild) { mdb_txn_abort(txn); return 0; }
    if (rebuild && !def.ready) {
        mdb_txn_abort(txn);
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        return -1;
    }
    if (def.physical_name[0]) snprintf(dbname, sizeof(dbname), "%s", def.physical_name);
    else if (dblm_index_dbi_name(name, dbname, sizeof(dbname)) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    if (def.ready) {
        if (dblm_index_cache_get(global, name, &index_dbi) != 0) {
            rc = mdb_dbi_open(txn, dbname, 0, &index_dbi);
            if (rc != 0) goto fail;
        }
        rc = mdb_dbi_flags(txn, index_dbi, &dbi_flags);
        if (rc != 0) goto fail;
        if (!def.unique && !(dbi_flags & MDB_DUPSORT)) { rc = MDB_INCOMPATIBLE; goto fail; }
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
            int er = dblm_index_extract_storage(global, &def, v.mv_data, v.mv_size,
                                                (size_t)mdb_env_get_maxkeysize(global->env), &extracted);
            if (er < 0) {
                rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM;
                dblm_index_keys_free(&extracted); break;
            }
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
    rc = dblm_catalog_generation_bump(txn, global->meta_dbi);
    if (rc != 0) goto fail;
    build_txnid = (uint64_t)mdb_txn_id(txn);
    rc = dblm_dbi_publish_begin(global);
    if (rc != 0) goto fail;
    publish_gate = 1;
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc == 0) {
        /* New snapshots are held until the generation is visible to the
         * process-local registry. Older snapshots have txnid < build_txnid. */
        (void)dblm_dbi_registry_register(global, dbname, index_dbi, build_txnid);
        dblm_lock();
        dblm_index_cache_add(global, name, index_dbi);
        dblm_unlock();
    }
    dblm_dbi_publish_end(global); publish_gate = 0;
    if (rc != 0) goto fail;
    return 0;
fail:
    if (publish_gate) dblm_dbi_publish_end(global);
    free(record);
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    if (rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long");
        if (out_lmdb_code) *out_lmdb_code = 0;
    } else {
        dblm_error(err, err_sz, op, rc);
        if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
        if (out_lmdb_code) *out_lmdb_code = rc;
    }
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
    FlatDblmIndexRebuildStatus status;
    int rc;
    rc = flat_dblm_index_rebuild_start(rt, id, name, name_len, err, err_sz, out_lmdb_code);
    if (rc != 0) return -1;
    do {
        rc = flat_dblm_index_rebuild_step(rt, id, name, name_len, 4096, &status,
                                          err, err_sz, out_lmdb_code);
        if (rc != 0) return -1;
    } while (!status.done);
    return 0;
}


static int dblm_rebuild_total_records(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                      uint64_t *out_total) {
    MDB_stat primary_stat, meta_stat;
    MDB_cursor *cursor = NULL; MDB_val k, v;
    uint64_t ready = 0, rebuilds = 0, orphans = 0, internal;
    int rc;
    MDB_val seq_key, seq_value, orphan_key, orphan_value;
    if (!out_total) return EINVAL;
    rc = mdb_stat(txn, global->dbi, &primary_stat);
    if (rc != 0) return rc;
    rc = mdb_cursor_open(txn, global->catalog_dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
    while (rc == 0) {
        FlatDblmIndexDef def;
        if (dblm_index_catalog_decode(&v, k.mv_data, k.mv_size, &def) != 0) { rc = MDB_BAD_VALSIZE; break; }
        if (def.ready) ready++;
        rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
    }
    if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
    if (rc == MDB_NOTFOUND) rc = 0;
    if (rc != 0) return rc;
    rc = mdb_stat(txn, global->rebuild_dbi, &meta_stat);
    if (rc != 0) return rc;
    seq_key.mv_data = (void *)FLAT_DBLM_REBUILD_SEQ_KEY;
    seq_key.mv_size = sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1;
    rc = mdb_get(txn, global->rebuild_dbi, &seq_key, &seq_value);
    if (rc != 0 && rc != MDB_NOTFOUND) return rc;
    orphan_key.mv_data = (void *)"\0orphans"; orphan_key.mv_size = 8;
    rc = mdb_get(txn, global->rebuild_dbi, &orphan_key, &orphan_value);
    if (rc == 0 && orphan_value.mv_size == 8) orphans = dblm_u64_decode((const unsigned char *)orphan_value.mv_data);
    else if (rc != MDB_NOTFOUND) return MDB_BAD_VALSIZE;
    rebuilds = meta_stat.ms_entries;
    if (mdb_get(txn, global->rebuild_dbi, &seq_key, &seq_value) == 0) {
        if (rebuilds) rebuilds--;
    }
    if (mdb_get(txn, global->rebuild_dbi, &orphan_key, &orphan_value) == 0) {
        if (rebuilds) rebuilds--;
    }
    /* The main DBI contains one descriptor per named DBI: catalog, rebuild
     * metadata, Key Tags settings/postings/hash/records, active indexes, three DBIs per rebuild,
     * and empty old-index generations retained for existing MVCC readers. */
    internal = 7 + (global->numeric_key_index ? 1u : 0u) + ready + rebuilds * 3 + orphans;
    *out_total = primary_stat.ms_entries > internal ? (uint64_t)primary_stat.ms_entries - internal : 0;
    return 0;
}

static int dblm_rebuild_cleanup_txn(MDB_txn *txn, FlatDblmGlobalEnv *global,
                                    const char *name, size_t name_len,
                                    const DblmRebuildMeta *meta) {
    MDB_dbi shadow, source, delta; MDB_val k; int rc;
    rc = dblm_rebuild_open_dbs(txn, meta, &shadow, &source, &delta);
    if (rc != 0) return rc;
    rc = mdb_drop(txn, shadow, 1);
    if (rc == 0) rc = mdb_drop(txn, source, 1);
    if (rc == 0) rc = mdb_drop(txn, delta, 1);
    if (rc != 0) return rc;
    k.mv_data = (void *)name; k.mv_size = name_len;
    return mdb_del(txn, global->rebuild_dbi, &k, NULL);
}

int flat_dblm_index_rebuild_start(FlatDblmRuntime *rt, uint32_t id,
                                  const char *name, size_t name_len,
                                  char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_val k, v, seq_key, seq_value;
    FlatDblmIndexDef def; DblmRebuildMeta meta; MDB_dbi shadow, source, delta;
    uint64_t generation = 0, total_records = 0; unsigned char seq_buf[8]; int rc, found = 0;
    char sn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], vn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], dn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!global || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.name"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "indexRebuildStart") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &v);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_found"); return -1; }
    if (rc != 0) goto fail;
    if (dblm_index_catalog_decode(&v, name, name_len, &def) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    if (!def.ready) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready"); return -1; }
    rc = dblm_rebuild_meta_get(txn, global, name, name_len, &meta, &found);
    if (rc != 0) goto fail;
    if (found) {
        rc = dblm_rebuild_open_dbs(txn, &meta, &shadow, &source, &delta);
        if (rc != 0) goto fail;
        rc = dblm_rebuild_journal_ensure_stats(txn, delta, &meta);
        if (rc != 0) goto fail;
        meta.life = FLAT_DBLM_REBUILD_LIFE_BUILDING;
        rc = dblm_rebuild_meta_put(txn, global, name, name_len, &meta);
        if (rc != 0) goto fail;
        rc = mdb_txn_commit(txn); txn = NULL;
        if (rc != 0) goto fail;
        return 0;
    }
    seq_key.mv_data = (void *)FLAT_DBLM_REBUILD_SEQ_KEY;
    seq_key.mv_size = sizeof(FLAT_DBLM_REBUILD_SEQ_KEY) - 1;
    rc = mdb_get(txn, global->rebuild_dbi, &seq_key, &seq_value);
    if (rc == 0) {
        if (seq_value.mv_size != 8) { rc = MDB_BAD_VALSIZE; goto fail; }
        generation = dblm_u64_decode((const unsigned char *)seq_value.mv_data);
    } else if (rc != MDB_NOTFOUND) goto fail;
    if (generation == UINT64_MAX) { rc = MDB_MAP_FULL; goto fail; }
    generation++;
    dblm_u64_encode(seq_buf, generation);
    seq_value.mv_data = seq_buf; seq_value.mv_size = sizeof(seq_buf);
    rc = mdb_put(txn, global->rebuild_dbi, &seq_key, &seq_value, 0);
    if (rc != 0) goto fail;
    rc = dblm_rebuild_total_records(txn, global, &total_records);
    if (rc != 0) goto fail;
    dblm_rebuild_db_names(generation, sn, vn, dn);
    rc = mdb_dbi_open(txn, sn, MDB_CREATE | MDB_DUPSORT, &shadow);
    if (rc == 0) rc = mdb_dbi_open(txn, vn, MDB_CREATE, &source);
    if (rc == 0) rc = mdb_dbi_open(txn, dn, MDB_CREATE, &delta);
    if (rc != 0) goto fail;
    memset(&meta, 0, sizeof(meta));
    meta.phase = FLAT_DBLM_REBUILD_PHASE_SCAN;
    meta.life = FLAT_DBLM_REBUILD_LIFE_BUILDING;
    meta.generation = generation;
    meta.total = total_records;
    meta.journal_stats_valid = 1;
    rc = dblm_rebuild_meta_put(txn, global, name, name_len, &meta);
    if (rc != 0) goto fail;
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != 0) goto fail;
    dblm_rebuild_journal_active_inc(global);
    return 0;
fail:
    if (txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "indexRebuildStart", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_index_rebuild_status(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                   const char *name, size_t name_len,
                                   FlatDblmIndexRebuildStatus *out,
                                   char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL; MDB_txn *txn = NULL; MDB_val k, v;
    FlatDblmIndexDef def; DblmRebuildMeta meta; MDB_dbi shadow, source, delta; int explicit_txn = 0, rc, found = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!out || !dblm_index_name_valid(name, name_len) ||
        dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.indexRebuildStatus.args");
        return -1;
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &v);
    if (rc == MDB_NOTFOUND) {
        out->state = FLAT_DBLM_REBUILD_NOT_FOUND;
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    if (rc != 0) goto fail;
    if (dblm_index_catalog_decode(&v, name, name_len, &def) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    if (!def.ready) {
        if (!explicit_txn) mdb_txn_abort(txn);
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        return -1;
    }
    rc = dblm_rebuild_meta_get(txn, global, name, name_len, &meta, &found);
    if (rc != 0) goto fail;
    if (!found) {
        out->state = def.ready ? FLAT_DBLM_REBUILD_READY : FLAT_DBLM_REBUILD_NOT_FOUND;
        out->progress = def.ready ? 100u : 0u;
        out->done = def.ready ? 1 : 0;
    } else {
        out->state = meta.life == FLAT_DBLM_REBUILD_LIFE_PAUSED ? FLAT_DBLM_REBUILD_PAUSED : FLAT_DBLM_REBUILD_BUILDING;
        out->rebuilding = 1;
        out->processed = meta.processed;
        out->total = meta.total;
        out->progress = meta.total ? (unsigned)((meta.processed >= meta.total ? 99 : (meta.processed * 100) / meta.total)) : 0u;
        if (out->progress > 99) out->progress = 99;
        rc = dblm_rebuild_open_dbs(txn, &meta, &shadow, &source, &delta);
        if (rc != 0) goto fail;
        if (meta.journal_stats_valid) {
            out->journal_entries = meta.journal_entries;
            out->journal_bytes = meta.journal_bytes;
        } else {
            rc = dblm_rebuild_journal_stats(txn, delta, &out->journal_entries, &out->journal_bytes);
            if (rc != 0) goto fail;
        }
    }
    if (!explicit_txn) mdb_txn_abort(txn);
    return 0;
fail:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "indexRebuildStatus", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_index_rebuild_step(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, uint32_t batch_size,
                                 FlatDblmIndexRebuildStatus *out,
                                 char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_cursor *cursor = NULL;
    MDB_val k, v, catalog_value;
    MDB_dbi shadow = 0, source = 0, delta = 0, old_dbi = 0;
    FlatDblmIndexDef def; DblmRebuildMeta meta;
    int rc, found = 0, done = 0, publish = 0, rebuild_journal_cleared = 0;
    int retire_prepared = 0, publish_gate = 0;
    uint64_t publish_txnid = 0;
    char old_physical[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1] = {0};
    unsigned processed_now = 0;
    unsigned char *last_key = NULL; size_t last_key_len = 0;
    char sn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], vn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1], dn[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!global || !out || !dblm_index_name_valid(name, name_len) || batch_size == 0 || batch_size > 1000000) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexRebuildStep.args");
        return -1;
    }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "indexRebuildStep") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &catalog_value);
    if (rc != 0) goto fail;
    if (dblm_index_catalog_decode(&catalog_value, name, name_len, &def) != 0 || !def.ready) { rc = MDB_BAD_VALSIZE; goto fail; }
    rc = dblm_rebuild_meta_get(txn, global, name, name_len, &meta, &found);
    if (rc != 0) goto fail;
    if (!found) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.indexRebuild.not_found"); return -1; }
    if (meta.life != FLAT_DBLM_REBUILD_LIFE_BUILDING) { mdb_txn_abort(txn); if (err && err_sz) snprintf(err, err_sz, "dblm.indexRebuild.not_started"); return -1; }
    rc = dblm_rebuild_open_dbs(txn, &meta, &shadow, &source, &delta);
    if (rc != 0) goto fail;
    dblm_rebuild_db_names(meta.generation, sn, vn, dn);

    if (meta.phase == FLAT_DBLM_REBUILD_PHASE_SCAN) {
        rc = mdb_cursor_open(txn, global->dbi, &cursor);
        if (rc != 0) goto fail;
        if (meta.cursor_len) {
            k.mv_data = (void *)meta.cursor; k.mv_size = meta.cursor_len;
            rc = mdb_cursor_get(cursor, &k, &v, MDB_SET_RANGE);
            if (rc == 0 && k.mv_size == meta.cursor_len && memcmp(k.mv_data, meta.cursor, meta.cursor_len) == 0)
                rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
        } else rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
        if (rc == MDB_NOTFOUND) { rc = 0; meta.phase = FLAT_DBLM_REBUILD_PHASE_REPLAY; meta.cursor_len = 0; }
        while (rc == 0 && processed_now < batch_size) {
            if (!dblm_is_catalog_key(k.mv_data, k.mv_size)) {
                DblmExtractedKeys extracted; size_t ei;
                {
                    int er = dblm_index_extract_storage(global, &def, v.mv_data, v.mv_size,
                                                        (size_t)mdb_env_get_maxkeysize(global->env), &extracted);
                    if (er < 0) { rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM; break; }
                }
                for (ei = 0; ei < extracted.count; ++ei) {
                    MDB_val ik, iv; ik.mv_data = extracted.keys[ei]; ik.mv_size = extracted.lens[ei]; iv = k;
                    rc = mdb_put(txn, shadow, &ik, &iv, MDB_NODUPDATA);
                    if (rc != 0 && rc != MDB_KEYEXIST) break;
                    rc = 0;
                }
                dblm_index_keys_free(&extracted);
                if (rc != 0) break;
                rc = mdb_put(txn, source, &k, &v, 0);
                if (rc != 0) break;
                free(last_key); last_key = (unsigned char *)malloc(k.mv_size);
                if (!last_key) { rc = ENOMEM; break; }
                memcpy(last_key, k.mv_data, k.mv_size); last_key_len = k.mv_size;
                meta.processed++; processed_now++;
            }
            rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
        }
        if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
        if (rc == MDB_NOTFOUND) { rc = 0; meta.phase = FLAT_DBLM_REBUILD_PHASE_REPLAY; meta.cursor_len = 0; free(last_key); last_key = NULL; last_key_len = 0; }
        else if (rc == 0 && last_key) { meta.cursor = last_key; meta.cursor_len = (uint32_t)last_key_len; }
    } else if (meta.phase == FLAT_DBLM_REBUILD_PHASE_REPLAY) {
        rc = mdb_cursor_open(txn, delta, &cursor);
        if (rc != 0) goto fail;
        rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
        while (rc == 0 && processed_now < batch_size) {
            MDB_val old_source; int old_rc;
            old_rc = mdb_get(txn, source, &k, &old_source);
            if (old_rc == 0) {
                DblmExtractedKeys old_keys; size_t ei;
                {
                    int er = dblm_index_extract_storage(global, &def, old_source.mv_data, old_source.mv_size,
                                                        (size_t)mdb_env_get_maxkeysize(global->env), &old_keys);
                    if (er < 0) { rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM; break; }
                }
                for (ei = 0; ei < old_keys.count; ++ei) {
                    rc = dblm_index_remove(txn, shadow, 0, old_keys.keys[ei], old_keys.lens[ei], k.mv_data, k.mv_size);
                    if (rc != 0) break;
                }
                dblm_index_keys_free(&old_keys);
                if (rc != 0) break;
            } else if (old_rc != MDB_NOTFOUND) { rc = old_rc; break; }
            if (v.mv_size < 1 || (((unsigned char *)v.mv_data)[0] != 0 && ((unsigned char *)v.mv_data)[0] != 1)) { rc = MDB_BAD_VALSIZE; break; }
            if (((unsigned char *)v.mv_data)[0] == 1) {
                size_t new_len = v.mv_size - 1;
                unsigned char *new_copy = NULL, *binary_copy = NULL;
                const void *stored_copy;
                size_t stored_len = new_len;
                DblmJsonDocument replay_doc;
                int replay_doc_ready = 0;
                DblmExtractedKeys new_keys; size_t ei;
                memset(&replay_doc, 0, sizeof(replay_doc));
                if (new_len) {
                    new_copy = (unsigned char *)malloc(new_len);
                    if (!new_copy) { rc = ENOMEM; break; }
                    memcpy(new_copy, (unsigned char *)v.mv_data + 1, new_len);
                }
                stored_copy = new_copy;
                if (global->json_format == 1u) {
                    if (dblm_json_document_init_strict(&replay_doc, new_copy, new_len) != 0) {
                        free(new_copy); rc = ENOMEM; break;
                    }
                    replay_doc_ready = 1;
                    if (!replay_doc.valid) {
                        dblm_json_document_destroy(&replay_doc);
                        free(new_copy); rc = MDB_BAD_VALSIZE; break;
                    }
                    if (flat_dblm_bjson_encode(&replay_doc.value, replay_doc.pool,
                                               replay_doc.coll, &binary_copy,
                                               &stored_len) != 0) {
                        dblm_json_document_destroy(&replay_doc);
                        free(new_copy); rc = ENOMEM; break;
                    }
                    stored_copy = binary_copy;
                }
                if (replay_doc_ready) dblm_json_document_destroy(&replay_doc);
                {
                    int er = dblm_index_extract_storage(global, &def, stored_copy, stored_len,
                                                        (size_t)mdb_env_get_maxkeysize(global->env), &new_keys);
                    if (er < 0) {
                        free(binary_copy); free(new_copy);
                        rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? er : ENOMEM;
                        break;
                    }
                }
                for (ei = 0; ei < new_keys.count; ++ei) {
                    MDB_val ik, iv; ik.mv_data = new_keys.keys[ei]; ik.mv_size = new_keys.lens[ei]; iv = k;
                    rc = mdb_put(txn, shadow, &ik, &iv, MDB_NODUPDATA);
                    if (rc == MDB_KEYEXIST) rc = 0;
                    if (rc != 0) break;
                }
                dblm_index_keys_free(&new_keys);
                if (rc == 0) {
                    MDB_val sv; sv.mv_data = (void *)stored_copy; sv.mv_size = stored_len;
                    rc = mdb_put(txn, source, &k, &sv, 0);
                }
                free(binary_copy);
                free(new_copy);
                if (rc != 0) break;
            } else {
                rc = mdb_del(txn, source, &k, NULL);
                if (rc == MDB_NOTFOUND) rc = 0;
                if (rc != 0) break;
            }
            rc = mdb_del(txn, delta, &k, NULL);
            if (rc != 0) break;
            processed_now++;
            rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT);
        }
        if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
        if (rc == MDB_NOTFOUND) { rc = 0; meta.phase = def.unique ? FLAT_DBLM_REBUILD_PHASE_VALIDATE : FLAT_DBLM_REBUILD_PHASE_PUBLISH; meta.cursor_len = 0; }
    } else if (meta.phase == FLAT_DBLM_REBUILD_PHASE_VALIDATE) {
        rc = mdb_cursor_open(txn, shadow, &cursor);
        if (rc != 0) goto fail;
        if (meta.cursor_len) {
            k.mv_data = (void *)meta.cursor; k.mv_size = meta.cursor_len;
            rc = mdb_cursor_get(cursor, &k, &v, MDB_SET_RANGE);
            if (rc == 0 && k.mv_size == meta.cursor_len && memcmp(k.mv_data, meta.cursor, meta.cursor_len) == 0)
                rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT_NODUP);
        } else rc = mdb_cursor_get(cursor, &k, &v, MDB_FIRST);
        while (rc == 0 && processed_now < batch_size) {
            size_t duplicates = 0;
            rc = mdb_cursor_count(cursor, &duplicates);
            if (rc != 0) break;
            if (duplicates > 1) { rc = MDB_KEYEXIST; break; }
            free(last_key); last_key = (unsigned char *)malloc(k.mv_size);
            if (!last_key) { rc = ENOMEM; break; }
            memcpy(last_key, k.mv_data, k.mv_size); last_key_len = k.mv_size;
            processed_now++;
            rc = mdb_cursor_get(cursor, &k, &v, MDB_NEXT_NODUP);
        }
        if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
        if (rc == MDB_NOTFOUND) { rc = 0; meta.phase = FLAT_DBLM_REBUILD_PHASE_PUBLISH; meta.cursor_len = 0; free(last_key); last_key = NULL; last_key_len = 0; }
        else if (rc == 0 && last_key) { meta.cursor = last_key; meta.cursor_len = (uint32_t)last_key_len; }
    }
    if (rc != 0) goto fail;

    if (meta.phase == FLAT_DBLM_REBUILD_PHASE_PUBLISH) {
        MDB_stat delta_stat;
        rc = mdb_stat(txn, delta, &delta_stat);
        if (rc != 0) goto fail;
        if (delta_stat.ms_entries != 0) {
            meta.phase = FLAT_DBLM_REBUILD_PHASE_REPLAY;
            meta.cursor_len = 0;
        } else {
            size_t record_len; unsigned char *record;
            MDB_val catalog_key, catalog_record;
            snprintf(old_physical, sizeof(old_physical), "%s", def.physical_name);
            record = dblm_index_catalog_encode_v3(&def, sn, &record_len);
            if (!record) { rc = ENOMEM; goto fail; }
            catalog_key.mv_data = (void *)name; catalog_key.mv_size = name_len;
            catalog_record.mv_data = record; catalog_record.mv_size = record_len;
            rc = mdb_put(txn, global->catalog_dbi, &catalog_key, &catalog_record, 0);
            free(record);
            if (rc != 0) goto fail;
            rc = mdb_del(txn, global->rebuild_dbi, &catalog_key, NULL);
            if (rc != 0) goto fail;
            rebuild_journal_cleared = 1;
            rc = mdb_dbi_open(txn, old_physical, 0, &old_dbi);
            if (rc == 0) rc = mdb_drop(txn, old_dbi, 0); /* old snapshots keep their MVCC view */
            if (rc != 0) goto fail;
            rc = mdb_drop(txn, source, 1);
            if (rc == 0) rc = mdb_drop(txn, delta, 1);
            if (rc != 0) goto fail;
            /* Track the empty old DBI descriptor so progress estimates remain
             * accurate; it is reclaimed when the environment is reopened. */
            {
                MDB_val orphan_key, orphan_value; uint64_t orphans = 0; unsigned char obuf[8];
                orphan_key.mv_data = (void *)"\0orphans"; orphan_key.mv_size = 8;
                rc = mdb_get(txn, global->rebuild_dbi, &orphan_key, &orphan_value);
                if (rc == 0 && orphan_value.mv_size == 8) orphans = dblm_u64_decode((const unsigned char *)orphan_value.mv_data);
                else if (rc != MDB_NOTFOUND) goto fail;
                orphans++; dblm_u64_encode(obuf, orphans);
                orphan_value.mv_data = obuf; orphan_value.mv_size = 8;
                rc = mdb_put(txn, global->rebuild_dbi, &orphan_key, &orphan_value, 0);
                if (rc != 0) goto fail;
            }
            publish = 1; done = 1;
        }
    }
    if (!done) {
        rc = dblm_rebuild_journal_stats(txn, delta, &meta.journal_entries, &meta.journal_bytes);
        if (rc != 0) goto fail;
        meta.journal_stats_valid = 1;
        meta.life = FLAT_DBLM_REBUILD_LIFE_BUILDING;
        rc = dblm_rebuild_meta_put(txn, global, name, name_len, &meta);
        if (rc != 0) goto fail;
    }
    if (!done) {
        rc = dblm_rebuild_journal_stats(txn, delta, &out->journal_entries, &out->journal_bytes);
        if (rc != 0) goto fail;
    }
    if (publish) {
        rc = dblm_catalog_generation_bump(txn, global->meta_dbi);
        if (rc != 0) goto fail;
        publish_txnid = (uint64_t)mdb_txn_id(txn);
        rc = dblm_dbi_registry_retire_prepare(global, old_physical, publish_txnid);
        if (rc == 0) retire_prepared = 1;
        else if (rc == MDB_NOTFOUND) rc = 0; /* externally discovered old DBI */
        if (rc != 0) goto fail;
        rc = dblm_dbi_publish_begin(global);
        if (rc != 0) goto fail;
        publish_gate = 1;
    }
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc == 0 && publish) {
        (void)dblm_dbi_registry_register(global, sn, shadow, publish_txnid);
        if (retire_prepared) dblm_dbi_registry_retire_finish(global, old_physical);
        dblm_lock();
        dblm_index_cache_add(global, name, shadow);
        dblm_unlock();
    }
    if (publish_gate) { dblm_dbi_publish_end(global); publish_gate = 0; }
    if (rc != 0) goto fail;
    if (rebuild_journal_cleared) dblm_rebuild_journal_active_dec(global);
    free(last_key);
    out->state = done ? FLAT_DBLM_REBUILD_READY : FLAT_DBLM_REBUILD_BUILDING;
    out->processed = meta.processed; out->total = meta.total;
    out->progress = done ? 100u : (meta.total ? (unsigned)((meta.processed >= meta.total ? 99 : (meta.processed * 100) / meta.total)) : 0u);
    if (out->progress > 99 && !done) out->progress = 99;
    out->rebuilding = done ? 0 : 1; out->done = done;
    return 0;
fail:
    if (publish_gate) dblm_dbi_publish_end(global);
    if (retire_prepared) dblm_dbi_registry_retire_rollback(global, old_physical, publish_txnid);
    free(last_key);
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    if (rc == DBLM_ERR_INDEX_VALUE_TOO_LONG) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long");
        if (out_lmdb_code) *out_lmdb_code = 0;
    } else {
        dblm_error(err, err_sz, "indexRebuildStep", rc);
        if (rc == MDB_KEYEXIST && err && err_sz) snprintf(err, err_sz, "dblm.index.unique");
        if (out_lmdb_code) *out_lmdb_code = rc;
    }
    return -1;
}

static int dblm_index_rebuild_cleanup(FlatDblmRuntime *rt, uint32_t id,
                                      const char *name, size_t name_len, int require_building,
                                      int *out_changed, char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id); MDB_txn *txn = NULL;
    DblmRebuildMeta meta; int rc, found = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_changed) *out_changed = 0;
    if (!global || !out_changed || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.indexRebuild.cleanup.args"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "indexRebuildCleanup") != 0) return -1;
    rc = dblm_rebuild_meta_get(txn, global, name, name_len, &meta, &found);
    if (rc != 0) goto fail;
    if (!found || (require_building && meta.life != FLAT_DBLM_REBUILD_LIFE_BUILDING)) {
        mdb_txn_abort(txn); return 0;
    }
    rc = dblm_rebuild_cleanup_txn(txn, global, name, name_len, &meta);
    if (rc != 0) goto fail;
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != 0) goto fail;
    *out_changed = 1;
    dblm_rebuild_journal_active_dec(global);
    return 0;
fail:
    if (txn) mdb_txn_abort(txn);
    dblm_error(err, err_sz, "indexRebuildCleanup", rc);
    if (out_lmdb_code) *out_lmdb_code = rc;
    return -1;
}

int flat_dblm_index_rebuild_stop(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, int *out_stopped,
                                 char *err, size_t err_sz, int *out_lmdb_code) {
    return dblm_index_rebuild_cleanup(rt, id, name, name_len, 1, out_stopped, err, err_sz, out_lmdb_code);
}
int flat_dblm_index_rebuild_drop(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, int *out_dropped,
                                 char *err, size_t err_sz, int *out_lmdb_code) {
    return dblm_index_rebuild_cleanup(rt, id, name, name_len, 0, out_dropped, err, err_sz, out_lmdb_code);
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
    if (rc == 0) rc = dblm_catalog_generation_bump(txn, global->meta_dbi);
    if (rc == 0) rc = mdb_txn_commit(txn); else mdb_txn_abort(txn);
    if (rc != 0) { dblm_error(err, err_sz, "index.define", rc); if (out_lmdb_code) *out_lmdb_code = rc; return -1; }
    return 0;
}

int flat_dblm_index_drop(FlatDblmRuntime *rt, uint32_t id,
                         const char *name, size_t name_len, int *out_dropped,
                         char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = dblm_global_for(rt, id);
    MDB_txn *txn = NULL; MDB_val k, v; MDB_dbi index_dbi = 0;
    int rc, retire_prepared = 0, pending_rebuild_cleared = 0; uint64_t drop_txnid = 0; FlatDblmIndexDef drop_def;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_dropped) *out_dropped = 0;
    if (!global || !out_dropped || !dblm_index_name_valid(name, name_len)) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.name"); return -1; }
    if (dblm_index_schema_begin(global, &txn, err, err_sz, out_lmdb_code, "index.drop") != 0) return -1;
    k.mv_data = (void *)name; k.mv_size = name_len;
    rc = mdb_get(txn, global->catalog_dbi, &k, &v);
    if (rc == MDB_NOTFOUND) { mdb_txn_abort(txn); return 0; }
    if (rc != 0) goto fail;
    if (dblm_index_catalog_decode(&v, name, name_len, &drop_def) != 0) { rc = MDB_BAD_VALSIZE; goto fail; }
    {
        DblmRebuildMeta pending; int pending_found = 0;
        rc = dblm_rebuild_meta_get(txn, global, name, name_len, &pending, &pending_found);
        if (rc != 0) goto fail;
        if (pending_found) {
            rc = dblm_rebuild_cleanup_txn(txn, global, name, name_len, &pending);
            if (rc != 0) goto fail;
            pending_rebuild_cleared = 1;
        }
    }
    if (drop_def.ready) {
        rc = dblm_index_dbi_open(txn, global, drop_def.physical_name, 0, &index_dbi);
        if (rc != 0) goto fail;
        /* Keep the named DBI and its local handle alive. Old read snapshots
         * continue to see the old tree; the registry retires the handle only
         * after every snapshot/cursor that could see it has drained. */
        rc = mdb_drop(txn, index_dbi, 0);
        if (rc != 0) goto fail;
    }
    rc = mdb_del(txn, global->catalog_dbi, &k, NULL);
    if (rc != 0) goto fail;
    rc = dblm_catalog_generation_bump(txn, global->meta_dbi);
    if (rc != 0) goto fail;
    drop_txnid = (uint64_t)mdb_txn_id(txn);
    if (drop_def.ready) {
        rc = dblm_dbi_registry_retire_prepare(global, drop_def.physical_name, drop_txnid);
        if (rc == 0) retire_prepared = 1;
        else if (rc == MDB_NOTFOUND) rc = 0; /* externally discovered DBI: retain conservatively */
        else goto fail;
    }
    rc = mdb_txn_commit(txn); txn = NULL;
    if (rc != 0) {
        if (retire_prepared) dblm_dbi_registry_retire_rollback(global, drop_def.physical_name, drop_txnid);
        goto fail;
    }
    if (drop_def.ready) {
        dblm_lock();
        dblm_index_cache_remove(global, name);
        dblm_unlock();
        if (retire_prepared) dblm_dbi_registry_retire_finish(global, drop_def.physical_name);
    }
    if (pending_rebuild_cleared) dblm_rebuild_journal_active_dec(global);
    *out_dropped = 1;
    return 0;
fail:
    if (txn) mdb_txn_abort(txn);
    if (retire_prepared) dblm_dbi_registry_retire_rollback(global, drop_def.physical_name, drop_txnid);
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
        if (count >= capacity || dblm_index_catalog_decode(&v, k.mv_data, k.mv_size, &out[count]) != 0) {
            if (err && err_sz) snprintf(err, err_sz, count >= capacity ? "dblm.index.capacity" : "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; break;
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



typedef struct FlatDblmResetBytes {
    unsigned char *data;
    size_t len;
} FlatDblmResetBytes;

static void dblm_reset_bytes_free(FlatDblmResetBytes *items, size_t count) {
    size_t i;
    for (i = 0; i < count; ++i) free(items[i].data);
    free(items);
}

static int dblm_reset_bytes_add(FlatDblmResetBytes **items, size_t *count,
                                size_t *capacity, const void *data, size_t len) {
    FlatDblmResetBytes *next;
    if (*count == *capacity) {
        size_t cap = *capacity ? *capacity * 2 : 32;
        next = (FlatDblmResetBytes *)realloc(*items, cap * sizeof(*next));
        if (!next) return ENOMEM;
        *items = next; *capacity = cap;
    }
    (*items)[*count].data = (unsigned char *)malloc(len ? len : 1);
    if (!(*items)[*count].data) return ENOMEM;
    if (len) memcpy((*items)[*count].data, data, len);
    (*items)[*count].len = len;
    (*count)++;
    return 0;
}

int flat_dblm_reset(FlatDblmRuntime *rt, uint32_t id,
                    char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    FlatDblmResetBytes *internal_names = NULL, *records = NULL;
    size_t internal_count = 0, internal_capacity = 0, record_count = 0, record_capacity = 0;
    MDB_dbi new_catalog = 0, new_rebuild = 0;
    MDB_dbi new_keytag_postings = 0, new_keytag_hash = 0, new_keytag_records = 0, new_numeric_index = 0;
    size_t i;
    int rc = 0, reserved = 0, slot, index_handles_dropped = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (flat_dblm_reset_begin(rt, id, err, err_sz) != 0) return -1;
    reserved = 1;
    slot = dblm_local_slot(rt, id);
    global = slot >= 0 ? dblm_global_for(rt, id) : NULL;
    if (!global) { if (err && err_sz) snprintf(err, err_sz, "dblm.handle.invalid"); goto fail; }
    rc = mdb_txn_begin(global->env, NULL, 0, &txn);
    if (rc != 0) goto fail;

    /* Collect every internal index DBI name, including obsolete online-rebuild
     * generations. The catalog/rebuild DBIs are recreated below. */
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == 0) {
        if (key.mv_size >= FLAT_DBLM_INDEX_DBI_PREFIX_LEN &&
            memcmp(key.mv_data, FLAT_DBLM_INDEX_DBI_PREFIX, FLAT_DBLM_INDEX_DBI_PREFIX_LEN) == 0) {
            if (key.mv_size == 0 || key.mv_size > FLAT_DBLM_INDEX_DBI_NAME_MAX) { rc = MDB_BAD_VALSIZE; break; }
            rc = dblm_reset_bytes_add(&internal_names, &internal_count, &internal_capacity,
                                      key.mv_data, key.mv_size);
            if (rc != 0) break;
        }
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    if (rc == MDB_NOTFOUND) rc = 0;
    if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
    if (rc != 0) goto fail;

    for (i = 0; i < internal_count; ++i) {
        char name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
        MDB_dbi index_dbi;
        memcpy(name, internal_names[i].data, internal_names[i].len);
        name[internal_names[i].len] = '\0';
        rc = mdb_dbi_open(txn, name, 0, &index_dbi);
        if (rc == MDB_NOTFOUND) { rc = 0; continue; }
        if (rc != 0) goto fail;
        rc = mdb_drop(txn, index_dbi, 1);
        if (rc != 0) goto fail;
        dblm_dbi_registry_mark_closed(dblm_global_index_of(global), name);
        index_handles_dropped = 1;
    }

    /* Remove and recreate the catalog/rebuild DBIs. This clears index
     * definitions and online rebuild metadata while preserving the persistent
     * Key Tags mode configuration in its separate settings DBI. */
    rc = mdb_drop(txn, global->catalog_dbi, 1);
    if (rc == 0) rc = mdb_drop(txn, global->rebuild_dbi, 1);
    if (rc == 0) rc = mdb_drop(txn, global->keytag_postings_dbi, 1);
    if (rc == 0) rc = mdb_drop(txn, global->keytag_hash_dbi, 1);
    if (rc == 0) rc = mdb_drop(txn, global->keytag_records_dbi, 1);
    if (rc == 0 && global->numeric_key_index) rc = mdb_drop(txn, global->numeric_index_dbi, 1);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_CATALOG_DBI_NAME, MDB_CREATE, &new_catalog);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_REBUILD_DBI_NAME, MDB_CREATE, &new_rebuild);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_POSTINGS_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &new_keytag_postings);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_HASH_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &new_keytag_hash);
    if (rc == 0) rc = mdb_dbi_open(txn, FLAT_DBLM_KEYTAG_RECORDS_DBI_NAME, MDB_CREATE, &new_keytag_records);
    if (rc == 0 && global->numeric_key_index) rc = mdb_dbi_open(txn, FLAT_DBLM_NUMERIC_INDEX_DBI_NAME, MDB_CREATE | MDB_DUPSORT, &new_numeric_index);
    if (rc == 0) {
        MDB_val next_key;
        next_key.mv_data = (void *)FLAT_DBLM_KEYTAG_NEXT_ID_KEY;
        next_key.mv_size = sizeof(FLAT_DBLM_KEYTAG_NEXT_ID_KEY) - 1;
        rc = mdb_del(txn, global->keytag_settings_dbi, &next_key, NULL);
        if (rc == MDB_NOTFOUND) rc = 0;
        if (rc == 0) {
            MDB_val backfill_key;
            backfill_key.mv_data = (void *)FLAT_DBLM_KEYTAG_BACKFILL_KEY;
            backfill_key.mv_size = sizeof(FLAT_DBLM_KEYTAG_BACKFILL_KEY) - 1;
            rc = mdb_del(txn, global->keytag_settings_dbi, &backfill_key, NULL);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
        if (rc == 0 && global->numeric_key_index) {
            MDB_val numeric_backfill_key;
            numeric_backfill_key.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY;
            numeric_backfill_key.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_BACKFILL_KEY) - 1;
            rc = mdb_del(txn, global->keytag_settings_dbi, &numeric_backfill_key, NULL);
            if (rc == MDB_NOTFOUND) rc = 0;
        }
    }
    if (rc != 0) goto fail;

    /* Collect public primary keys after named index DBI descriptors have been
     * removed. Keep the catalog, rebuild, Key Tags settings, postings, hash, and records descriptors. */
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc == 0) rc = mdb_cursor_get(cursor, &key, &value, MDB_FIRST);
    while (rc == 0) {
        if (!dblm_is_catalog_key(key.mv_data, key.mv_size)) {
            rc = dblm_reset_bytes_add(&records, &record_count, &record_capacity,
                                      key.mv_data, key.mv_size);
            if (rc != 0) break;
        }
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    if (rc == MDB_NOTFOUND) rc = 0;
    if (cursor) { mdb_cursor_close(cursor); cursor = NULL; }
    if (rc != 0) goto fail;
    for (i = 0; i < record_count; ++i) {
        key.mv_data = records[i].data; key.mv_size = records[i].len;
        rc = mdb_del(txn, global->dbi, &key, NULL);
        if (rc != 0 && rc != MDB_NOTFOUND) goto fail;
    }

    /* Reset publishes a new catalog epoch atomically with the cleared
     * catalog/index state. Existing readers retain the prior LMDB snapshot. */
    rc = dblm_catalog_epoch_advance(txn, global->meta_dbi);
    if (rc != 0) goto fail;

    if (global->numeric_key_index) {
        unsigned char state = 1;
        MDB_val sk, sv;
        sk.mv_data = (void *)FLAT_DBLM_NUMERIC_INDEX_STATE_KEY;
        sk.mv_size = sizeof(FLAT_DBLM_NUMERIC_INDEX_STATE_KEY) - 1;
        sv.mv_data = &state; sv.mv_size = 1;
        rc = mdb_put(txn, global->keytag_settings_dbi, &sk, &sv, 0);
        if (rc != 0) goto fail;
    }
    rc = mdb_txn_commit(txn);
    txn = NULL;
    if (rc != 0) goto fail;
    /* reset dropped catalogued secondary DBIs with del=1 and removed their
     * registry entries. Close any remaining locally cached handles that had
     * already become orphaned through an external process. */
    dblm_dbi_registry_clear_global(dblm_global_index_of(global), global->env);
    dblm_lock();
    global->catalog_dbi = new_catalog;
    global->rebuild_dbi = new_rebuild;
    global->keytag_postings_dbi = new_keytag_postings;
    global->keytag_hash_dbi = new_keytag_hash;
    global->keytag_records_dbi = new_keytag_records;
    if (global->numeric_key_index) {
        global->numeric_index_dbi = new_numeric_index;
        global->numeric_index_state = 1;
    }
    global->index_count = 0;
    global->rebuild_journal_active = 0;
    memset(global->index_dbis, 0, sizeof(global->index_dbis));
    memset(global->index_names, 0, sizeof(global->index_names));
    dblm_unlock();
    dblm_reset_bytes_free(internal_names, internal_count);
    dblm_reset_bytes_free(records, record_count);
    if (reserved) flat_dblm_reset_end(rt, id);
    return 0;

fail:
    if (cursor) mdb_cursor_close(cursor);
    if (txn) mdb_txn_abort(txn);
    if (index_handles_dropped && global) {
        dblm_lock();
        global->index_count = 0;
        memset(global->index_dbis, 0, sizeof(global->index_dbis));
        memset(global->index_names, 0, sizeof(global->index_names));
        dblm_unlock();
    }
    dblm_reset_bytes_free(internal_names, internal_count);
    dblm_reset_bytes_free(records, record_count);
    if (rc != 0) {
        dblm_error(err, err_sz, "reset", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    }
    if (reserved) flat_dblm_reset_end(rt, id);
    return -1;
}

int flat_dblm_index_check(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          const char *name, size_t name_len, FlatDblmIndexCheck *out,
                          char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *primary = NULL, *index = NULL;
    MDB_val ck, cv, pk, pv, ik, iv;
    MDB_dbi index_dbi = 0;
    FlatDblmIndexDef def;
    int explicit_txn = 0, rc;
    unsigned int flags = 0;
    size_t max_key_size = 0;
    uint64_t diag_started = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out) memset(out, 0, sizeof(*out));
    if (!out || !dblm_index_name_valid(name, name_len)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexCheck.args");
        return -1;
    }
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (global->perf_diag_enabled) {
        diag_started = dblm_perf_now_ns();
        dblm_lock(); global->diag_indexcheck_calls++; dblm_unlock();
    }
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
    if (dblm_index_catalog_decode(&cv, name, name_len, &def) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
        rc = MDB_BAD_VALSIZE; goto fail;
    }
    if (!def.ready) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
        goto fail_no_lmdb;
    }
    rc = dblm_index_dbi_open(txn, global, def.physical_name, 0, &index_dbi);
    if (rc != 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing"); goto fail; }
    rc = mdb_dbi_flags(txn, index_dbi, &flags);
    if (rc != 0) goto fail;
    max_key_size = (size_t)mdb_env_get_maxkeysize(global->env);
    if (!def.unique && !(flags & MDB_DUPSORT)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_flags");
        goto fail_no_lmdb;
    }
    rc = mdb_cursor_open(txn, global->dbi, &primary);
    if (rc != 0) goto fail;
    rc = dblm_index_cursor_open(txn, global, index_dbi, &index);
    if (rc != 0) goto fail;

    /* First pass: every primary record contributes one posting per distinct
     * supported scalar in its indexed value/list. */
    rc = mdb_cursor_get(primary, &pk, &pv, MDB_FIRST);
    while (rc == 0) {
        if (!dblm_is_catalog_key(pk.mv_data, pk.mv_size)) {
            DblmExtractedKeys extracted; size_t ei;
            out->checked_records++;
            {
                if (global->perf_diag_enabled) {
                    dblm_lock(); global->diag_indexcheck_extracts++; global->diag_indexcheck_primary_records++; dblm_unlock();
                }
                int er = dblm_index_extract_storage(global, &def, pv.mv_data, pv.mv_size,
                                                    max_key_size, &extracted);
                if (er < 0) {
                    if (er == DBLM_ERR_INDEX_VALUE_TOO_LONG && err && err_sz)
                        snprintf(err, err_sz, "dblm.index.value_too_long");
                    rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? 0 : ENOMEM;
                    goto fail;
                }
            }
            for (ei = 0; ei < extracted.count; ++ei) {
                int found = 0, irc;
                out->expected_entries++;
                ik.mv_data = extracted.keys[ei]; ik.mv_size = extracted.lens[ei];
                if (def.unique) {
                    if (global->perf_diag_enabled) { dblm_lock(); global->diag_indexcheck_set++; dblm_unlock(); }
                    irc = mdb_cursor_get(index, &ik, &iv, MDB_SET);
                    if (irc == 0)
                        found = iv.mv_size == pk.mv_size &&
                                memcmp(iv.mv_data, pk.mv_data, pk.mv_size) == 0;
                    else if (irc != MDB_NOTFOUND) {
                        dblm_index_keys_free(&extracted); rc = irc; goto fail;
                    }
                } else {
                    /* DUPSORT permits an exact key+primary-key seek. Avoid
                     * MDB_SET followed by a duplicate scan for every posting. */
                    iv.mv_data = pk.mv_data;
                    iv.mv_size = pk.mv_size;
                    if (global->perf_diag_enabled) { dblm_lock(); global->diag_indexcheck_get_both++; dblm_unlock(); }
                    irc = mdb_cursor_get(index, &ik, &iv, MDB_GET_BOTH);
                    if (irc == 0) found = 1;
                    else if (irc != MDB_NOTFOUND) {
                        dblm_index_keys_free(&extracted); rc = irc; goto fail;
                    }
                }
                if (!found) out->missing_entries++;
            }
            dblm_index_keys_free(&extracted);
        }
        if (global->perf_diag_enabled) { dblm_lock(); global->diag_indexcheck_next++; dblm_unlock(); }
        rc = mdb_cursor_get(primary, &pk, &pv, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;

    /* Second pass: each stored posting must be present in the record's
     * extracted set. */
    rc = mdb_cursor_get(index, &ik, &iv, MDB_FIRST);
    while (rc == 0) {
        MDB_val primary_value; DblmExtractedKeys expected; size_t ei; int found = 0;
        out->actual_entries++;
        if (global->perf_diag_enabled) {
            dblm_lock(); global->diag_indexcheck_postings++; dblm_unlock();
        }
        primary_value.mv_data = NULL; primary_value.mv_size = 0;
        {
            int prc;
            MDB_val primary_key = iv;
            if (global->perf_diag_enabled) { dblm_lock(); global->diag_indexcheck_set++; dblm_unlock(); }
            prc = mdb_cursor_get(primary, &primary_key, &primary_value, MDB_SET);
            if (prc == MDB_NOTFOUND) out->orphan_entries++;
            else if (prc != 0) { rc = prc; goto fail; }
            else {
                {
                    if (global->perf_diag_enabled) {
                        dblm_lock(); global->diag_indexcheck_extracts++; dblm_unlock();
                    }
                    int er = dblm_index_extract_storage(global, &def, primary_value.mv_data, primary_value.mv_size,
                                                        max_key_size, &expected);
                    if (er < 0) {
                        if (er == DBLM_ERR_INDEX_VALUE_TOO_LONG && err && err_sz)
                            snprintf(err, err_sz, "dblm.index.value_too_long");
                        rc = er == DBLM_ERR_INDEX_VALUE_TOO_LONG ? 0 : ENOMEM;
                        goto fail;
                    }
                }
                for (ei = 0; ei < expected.count; ++ei)
                    if (expected.lens[ei] == ik.mv_size && memcmp(expected.keys[ei], ik.mv_data, ik.mv_size) == 0) { found = 1; break; }
                if (!found) out->orphan_entries++;
                dblm_index_keys_free(&expected);
            }
        }
        if (global->perf_diag_enabled) { dblm_lock(); global->diag_indexcheck_next++; dblm_unlock(); }
        rc = mdb_cursor_get(index, &ik, &iv, MDB_NEXT);
    }
    if (rc != MDB_NOTFOUND) goto fail;
    mdb_cursor_close(primary); primary = NULL;
    dblm_index_cursor_close(txn, global, index_dbi, index); index = NULL;
    if (!explicit_txn) mdb_txn_abort(txn);
    if (global && global->perf_diag_enabled && diag_started) {
        uint64_t ended = dblm_perf_now_ns();
        dblm_lock(); if (ended >= diag_started) global->diag_indexcheck_elapsed_ns += ended - diag_started; dblm_unlock();
    }
    return 0;
fail:
    if (primary) mdb_cursor_close(primary);
    if (index) dblm_index_cursor_close(txn, global, index_dbi, index);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc > 0) {
        dblm_error(err, err_sz, "index.check", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.indexCheck.failed");
    if (global && global->perf_diag_enabled && diag_started) {
        uint64_t ended = dblm_perf_now_ns();
        dblm_lock(); if (ended >= diag_started) global->diag_indexcheck_elapsed_ns += ended - diag_started; dblm_unlock();
    }
    return -1;
fail_no_lmdb:
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (global && global->perf_diag_enabled && diag_started) {
        uint64_t ended = dblm_perf_now_ns();
        dblm_lock(); if (ended >= diag_started) global->diag_indexcheck_elapsed_ns += ended - diag_started; dblm_unlock();
    }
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
    FlatDblmIndexDef catalog_def;
    size_t duplicate_count = 0;
    int explicit_txn = 0, rc;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!out_count || !dblm_index_name_valid(name, name_len) ||
        !index_key || !index_key_len) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexEstimate.args");
        return -1;
    }
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (index_key_len > (size_t)mdb_env_get_maxkeysize(global->env)) {
        *out_count = 0;
        return 0;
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
    {
        if (dblm_index_catalog_decode(&catalog_value, name, name_len, &catalog_def) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        if (!catalog_def.ready) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
            goto fail_no_lmdb;
        }
        if (expected_path && (strlen(catalog_def.path) != expected_path_len ||
            memcmp(catalog_def.path, expected_path, expected_path_len) != 0)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.path_changed");
            goto fail_no_lmdb;
        }
    }
    rc = dblm_index_dbi_open(txn, global, catalog_def.physical_name, 0, &index_dbi);
    if (rc != 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing"); goto fail; }
    rc = dblm_index_cursor_open(txn, global, index_dbi, &cursor);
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
    dblm_index_cursor_close(txn, global, index_dbi, cursor);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = (uint64_t)duplicate_count;
    return 0;
fail:
    if (cursor) dblm_index_cursor_close(txn, global, index_dbi, cursor);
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
    FlatDblmIndexDef catalog_def;
    int explicit_txn = 0, rc;
    uint64_t seen = 0, emitted = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_count) *out_count = 0;
    if (!callback || !out_count || !dblm_index_name_valid(name, name_len) ||
        !index_key || !index_key_len) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexLookup.args");
        return -1;
    }
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        return -1;
    if (index_key_len > (size_t)mdb_env_get_maxkeysize(global->env)) {
        if (expected_path) return 0; /* no READY index can contain this key */
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long");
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
    {
        if (dblm_index_catalog_decode(&catalog_value, name, name_len, &catalog_def) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        if (!catalog_def.ready) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
            goto fail_no_lmdb;
        }
        if (expected_path && (strlen(catalog_def.path) != expected_path_len ||
            memcmp(catalog_def.path, expected_path, expected_path_len) != 0)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.path_changed");
            goto fail_no_lmdb;
        }
    }
    rc = dblm_index_dbi_open(txn, global, catalog_def.physical_name, 0, &index_dbi);
    if (rc != 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing"); goto fail; }
    if (limit == 0) {
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    rc = dblm_index_cursor_open(txn, global, index_dbi, &cursor);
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
            /* READY unique scalar indexes omit MDB_DUPSORT; only multi-value
             * non-unique indexes store multiple primaries under one key. */
            if (catalog_def.unique) break;
            rc = mdb_cursor_get(cursor, &key, &primary, MDB_NEXT_DUP);
            if (rc == MDB_NOTFOUND) { rc = 0; break; }
            if (rc != 0) goto fail;
        }
    }
    if (cursor) dblm_index_cursor_close(txn, global, index_dbi, cursor);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = emitted;
    return 0;
fail:
    if (cursor) dblm_index_cursor_close(txn, global, index_dbi, cursor);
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


/* Stage953: merge two equality posting cursors directly. Both indexes use
 * MDB_DUPSORT values containing primary keys, so each stream is ordered by
 * the same bytewise comparator as the primary DBI. No candidate arrays are
 * allocated; only the two LMDB cursors and one primary-value lookup are live. */
int flat_dblm_index_intersect_many_ex(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                     const FlatDblmIndexScan *scans, size_t scan_count,
                                     int fetch_primary_values,
                                     FlatDblmIndexLookupCallback callback, void *user,
                                  uint64_t *out_count, uint64_t *out_cursor_reads,
                                  uint64_t *out_merge_steps, char *err, size_t err_sz,
                                  int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor **cursors = NULL;
    MDB_dbi *dbis = NULL;
    MDB_val *keys = NULL, *values = NULL;
    MDB_val catalog_key, catalog_value, primary_value;
    unsigned char *active = NULL;
    int explicit_txn = 0, rc = 0;
    uint64_t emitted = 0, merge_steps = 0;
    uint64_t *cursor_reads = NULL;
    size_t i;
    if (out_count) *out_count = 0;
    if (out_merge_steps) *out_merge_steps = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!scans || scan_count < 2 || scan_count > FLAT_DBLM_MAX_INDEXES ||
        (fetch_primary_values != 0 && fetch_primary_values != 1) ||
        !callback || !out_count) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexIntersect.args");
        return -1;
    }
    cursors = (MDB_cursor **)calloc(scan_count, sizeof(*cursors));
    dbis = (MDB_dbi *)calloc(scan_count, sizeof(*dbis));
    keys = (MDB_val *)calloc(scan_count, sizeof(*keys));
    values = (MDB_val *)calloc(scan_count, sizeof(*values));
    active = (unsigned char *)calloc(scan_count, 1);
    cursor_reads = (uint64_t *)calloc(scan_count, sizeof(*cursor_reads));
    if (!cursors || !dbis || !keys || !values || !active || !cursor_reads) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.indexIntersect.memory");
        goto fail_no_txn;
    }
    for (i = 0; i < scan_count; ++i) {
        if (!scans[i].name || !dblm_index_name_valid(scans[i].name, scans[i].name_len) ||
            !scans[i].index_key || !scans[i].index_key_len ||
            (scans[i].path_len && !scans[i].path)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.indexIntersect.args");
            goto fail_no_txn;
        }
    }
    if (dblm_resolve(rt, id, task_id, 0, &global, &txn, &explicit_txn, err, err_sz) != 0)
        goto fail_no_txn;
    for (i = 0; i < scan_count; ++i) {
        if (scans[i].index_key_len > (size_t)mdb_env_get_maxkeysize(global->env)) {
            if (!explicit_txn && txn) mdb_txn_abort(txn);
            free(cursors); free(dbis); free(keys); free(values); free(active); free(cursor_reads);
            return 1; /* caller performs the correctness-preserving primary scan */
        }
    }
    if (!explicit_txn) {
        rc = mdb_txn_begin(global->env, NULL, MDB_RDONLY, &txn);
        if (rc != 0) goto fail;
    }
    for (i = 0; i < scan_count; ++i) {
        FlatDblmIndexDef def;
        catalog_key.mv_data = (void *)scans[i].name;
        catalog_key.mv_size = scans[i].name_len;
        rc = mdb_get(txn, global->catalog_dbi, &catalog_key, &catalog_value);
        if (rc != 0) {
            if (rc == MDB_NOTFOUND && err && err_sz) snprintf(err, err_sz, "dblm.index.not_found");
            goto fail;
        }
        if (dblm_index_catalog_decode(&catalog_value, scans[i].name, scans[i].name_len, &def) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        if (!def.ready || (scans[i].path &&
            (strlen(def.path) != scans[i].path_len ||
             memcmp(def.path, scans[i].path, scans[i].path_len) != 0))) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready_or_path_changed");
            rc = MDB_NOTFOUND; goto fail;
        }
        rc = dblm_index_dbi_open(txn, global, def.physical_name, 0, &dbis[i]);
        if (rc != 0) goto fail;
        rc = dblm_index_cursor_open(txn, global, dbis[i], &cursors[i]);
        if (rc != 0) goto fail;
        keys[i].mv_data = (void *)scans[i].index_key;
        keys[i].mv_size = scans[i].index_key_len;
        rc = mdb_cursor_get(cursors[i], &keys[i], &values[i], MDB_SET);
        if (rc == MDB_NOTFOUND) { rc = 0; active[i] = 0; }
        else if (rc != 0) goto fail;
        else { active[i] = 1; cursor_reads[i]++; }
    }
    for (;;) {
        merge_steps++;
        size_t max_slot = 0;
        int all_equal = 1;
        for (i = 0; i < scan_count; ++i) if (!active[i]) goto done;
        for (i = 1; i < scan_count; ++i) {
            size_t n = values[i].mv_size < values[max_slot].mv_size ? values[i].mv_size : values[max_slot].mv_size;
            int cmp = n ? memcmp(values[i].mv_data, values[max_slot].mv_data, n) : 0;
            if (!cmp) cmp = values[i].mv_size < values[max_slot].mv_size ? -1 :
                            values[i].mv_size > values[max_slot].mv_size ? 1 : 0;
            if (cmp > 0) max_slot = i;
        }
        for (i = 0; i < scan_count; ++i) {
            size_t n = values[i].mv_size < values[max_slot].mv_size ? values[i].mv_size : values[max_slot].mv_size;
            int cmp = n ? memcmp(values[i].mv_data, values[max_slot].mv_data, n) : 0;
            if (!cmp) cmp = values[i].mv_size < values[max_slot].mv_size ? -1 :
                            values[i].mv_size > values[max_slot].mv_size ? 1 : 0;
            if (cmp != 0) { all_equal = 0; break; }
        }
        if (all_equal) {
            MDB_val primary_key = values[0];
            int cb;
            if (fetch_primary_values) {
                rc = mdb_get(txn, global->dbi, &primary_key, &primary_value);
                if (rc == MDB_NOTFOUND) rc = 0; /* Ignore stale postings. */
                else if (rc != 0) goto fail;
                else {
                    cb = callback(primary_key.mv_data, primary_key.mv_size,
                                  primary_value.mv_data, primary_value.mv_size, user);
                    if (cb < 0) {
                        if (err && err_sz) snprintf(err, err_sz, "dblm.indexIntersect.callback");
                        rc = -1; goto fail;
                    }
                    emitted++;
                    if (cb > 0) break;
                }
            } else {
                cb = callback(primary_key.mv_data, primary_key.mv_size, NULL, 0, user);
                if (cb < 0) {
                    if (err && err_sz) snprintf(err, err_sz, "dblm.indexIntersect.callback");
                    rc = -1; goto fail;
                }
                emitted++;
                if (cb > 0) break;
            }
            for (i = 0; i < scan_count; ++i) {
                rc = mdb_cursor_get(cursors[i], &keys[i], &values[i], MDB_NEXT_DUP);
                if (rc == MDB_NOTFOUND) { rc = 0; active[i] = 0; }
                else if (rc != 0) goto fail;
                else cursor_reads[i]++;
            }
        } else {
            /* Advance every stream below the current maximum. This is a
             * monotone multi-way merge: no stream can skip a common key. */
            for (i = 0; i < scan_count; ++i) {
                size_t n = values[i].mv_size < values[max_slot].mv_size ? values[i].mv_size : values[max_slot].mv_size;
                int cmp = n ? memcmp(values[i].mv_data, values[max_slot].mv_data, n) : 0;
                if (!cmp) cmp = values[i].mv_size < values[max_slot].mv_size ? -1 :
                                values[i].mv_size > values[max_slot].mv_size ? 1 : 0;
                if (cmp < 0) {
                    rc = mdb_cursor_get(cursors[i], &keys[i], &values[i], MDB_NEXT_DUP);
                    if (rc == MDB_NOTFOUND) { rc = 0; active[i] = 0; }
                    else if (rc != 0) goto fail;
                    else cursor_reads[i]++;
                }
            }
        }
    }
done:
    for (i = 0; i < scan_count; ++i) if (cursors[i]) dblm_index_cursor_close(txn, global, dbis[i], cursors[i]);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (out_cursor_reads) memcpy(out_cursor_reads, cursor_reads, scan_count * sizeof(*cursor_reads));
    if (out_merge_steps) *out_merge_steps = merge_steps;
    free(cursors); free(dbis); free(keys); free(values); free(active); free(cursor_reads);
    *out_count = emitted;
    return 0;
fail:
    for (i = 0; i < scan_count; ++i) if (cursors && cursors[i]) dblm_index_cursor_close(txn, global, dbis[i], cursors[i]);
    if (!explicit_txn && txn) mdb_txn_abort(txn);
    if (rc == MDB_NOTFOUND) {
        free(cursors); free(dbis); free(keys); free(values); free(active); free(cursor_reads);
        return 1;
    }
    if (rc > 0) {
        dblm_error(err, err_sz, "index.intersect", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    } else if (rc < 0 && err && err_sz && !err[0])
        snprintf(err, err_sz, "dblm.indexIntersect.failed");
fail_no_txn:
    free(cursors); free(dbis); free(keys); free(values); free(active); free(cursor_reads);
    return -1;
}

int flat_dblm_index_intersect_many(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                  const FlatDblmIndexScan *scans, size_t scan_count,
                                  FlatDblmIndexLookupCallback callback, void *user,
                                  uint64_t *out_count, uint64_t *out_cursor_reads,
                                  uint64_t *out_merge_steps, char *err, size_t err_sz,
                                  int *out_lmdb_code) {
    return flat_dblm_index_intersect_many_ex(rt, id, task_id, scans, scan_count, 1,
            callback, user, out_count, out_cursor_reads, out_merge_steps,
            err, err_sz, out_lmdb_code);
}

/* Stage956: a positive Key Tags atom can match several canonical tag IDs.
 * Each ID owns a DUPSORT posting stream ordered by primary key. Merge those
 * streams with a bounded min-heap, deduplicate keys that carry multiple tags
 * for the same field, then probe each unique key against JSON equality indexes. */
#define FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS 256u

typedef struct DblmKeyTagPostingStream {
    MDB_cursor *cursor;
    unsigned char id_bytes[8];
    MDB_val key;
    MDB_val value;
} DblmKeyTagPostingStream;

static int dblm_keytag_open_posting_stream(MDB_txn *txn, FlatDblmGlobalEnv *global,
        uint64_t id, DblmKeyTagPostingStream *stream, int *out_has_postings) {
    unsigned char id_bytes[8];
    int rc;
    *out_has_postings = 0;
    dblm_keytag_u64_encode(id, id_bytes);
    memcpy(stream->id_bytes, id_bytes, sizeof(id_bytes));
    stream->key.mv_data = stream->id_bytes;
    stream->key.mv_size = sizeof(stream->id_bytes);
    rc = mdb_cursor_open(txn, global->keytag_postings_dbi, &stream->cursor);
    if (rc != 0) return rc;
    rc = mdb_cursor_get(stream->cursor, &stream->key, &stream->value, MDB_SET);
    if (rc == MDB_NOTFOUND) {
        mdb_cursor_close(stream->cursor);
        stream->cursor = NULL;
        return 0;
    }
    if (rc != 0) {
        mdb_cursor_close(stream->cursor);
        stream->cursor = NULL;
        return rc;
    }
    *out_has_postings = 1;
    return 0;
}


static int dblm_keytag_stream_key_compare(const DblmKeyTagPostingStream *a,
                                          const DblmKeyTagPostingStream *b) {
    size_t n = a->value.mv_size < b->value.mv_size ? a->value.mv_size : b->value.mv_size;
    int cmp = n ? memcmp(a->value.mv_data, b->value.mv_data, n) : 0;
    if (cmp) return cmp;
    return a->value.mv_size < b->value.mv_size ? -1 :
           a->value.mv_size > b->value.mv_size ? 1 : 0;
}

static void dblm_keytag_heap_push(size_t *heap, size_t *heap_count,
                                  size_t stream_index,
                                  DblmKeyTagPostingStream *streams) {
    size_t at = (*heap_count)++;
    while (at) {
        size_t parent = (at - 1u) / 2u;
        if (dblm_keytag_stream_key_compare(&streams[heap[parent]], &streams[stream_index]) <= 0) break;
        heap[at] = heap[parent]; at = parent;
    }
    heap[at] = stream_index;
}

static size_t dblm_keytag_heap_pop(size_t *heap, size_t *heap_count,
                                   DblmKeyTagPostingStream *streams) {
    size_t result = heap[0], last = heap[--(*heap_count)], at = 0;
    if (*heap_count) {
        while (1) {
            size_t left = at * 2u + 1u, right = left + 1u, child;
            if (left >= *heap_count) break;
            child = left;
            if (right < *heap_count &&
                dblm_keytag_stream_key_compare(&streams[heap[right]], &streams[heap[left]]) < 0)
                child = right;
            if (dblm_keytag_stream_key_compare(&streams[last], &streams[heap[child]]) <= 0) break;
            heap[at] = heap[child]; at = child;
        }
        heap[at] = last;
    }
    return result;
}

/* Return the next distinct primary key in the union of one atom's tag-ID
 * posting streams. Each group's heap is ordered by primary key; duplicates
 * across canonical tag IDs are consumed together. */
/* Advance every posting stream in one atom's union to the first primary key
 * >= target. MDB_GET_BOTH_RANGE lets LMDB perform the skip inside each
 * DUPSORT duplicate set instead of issuing MDB_NEXT_DUP for every posting. */
static int dblm_keytag_group_seek_at_least(DblmKeyTagPostingStream *streams,
        size_t *heap, size_t *heap_count, size_t *scratch,
        const unsigned char *target, size_t target_len, uint64_t *seek_calls) {
    size_t old_count = *heap_count, i;
    int rc = 0;
    if (!old_count) return 0;
    memcpy(scratch, heap, old_count * sizeof(*scratch));
    *heap_count = 0;
    for (i = 0; i < old_count; ++i) {
        size_t stream_index = scratch[i];
        DblmKeyTagPostingStream *stream = &streams[stream_index];
        MDB_val key, value;
        key.mv_data = stream->id_bytes;
        key.mv_size = sizeof(stream->id_bytes);
        value.mv_data = (void *)target;
        value.mv_size = target_len;
        rc = mdb_cursor_get(stream->cursor, &key, &value, MDB_GET_BOTH_RANGE);
        if (rc == MDB_NOTFOUND) {
            mdb_cursor_close(stream->cursor);
            stream->cursor = NULL;
            rc = 0;
            continue;
        }
        if (rc != 0) return rc;
        stream->key.mv_data = stream->id_bytes;
        stream->key.mv_size = sizeof(stream->id_bytes);
        stream->value = value;
        dblm_keytag_heap_push(heap, heap_count, stream_index, streams);
        if (seek_calls) (*seek_calls)++;
    }
    return *heap_count ? 1 : 0;
}


static int dblm_keytag_group_next(DblmKeyTagPostingStream *streams, size_t *heap, size_t *heap_count,
        unsigned char **out_key, size_t *out_len, uint64_t *tag_reads) {
    const unsigned char *key_view;
    size_t key_len, first;
    int rc;
    if (!*heap_count) return 0;
    first = dblm_keytag_heap_pop(heap, heap_count, streams);
    key_len = streams[first].value.mv_size;
    key_view = (const unsigned char *)streams[first].value.mv_data;
    if (tag_reads) (*tag_reads)++;
    for (;;) {
        size_t current = first;
        rc = mdb_cursor_get(streams[current].cursor, &streams[current].key,
                            &streams[current].value, MDB_NEXT_DUP);
        if (rc == MDB_NOTFOUND) {
            mdb_cursor_close(streams[current].cursor); streams[current].cursor = NULL;
        } else if (rc != 0) return -1;
        else dblm_keytag_heap_push(heap, heap_count, current, streams);
        if (!*heap_count || streams[heap[0]].value.mv_size != key_len ||
            (key_len && memcmp(streams[heap[0]].value.mv_data, key_view, key_len) != 0)) break;
        first = dblm_keytag_heap_pop(heap, heap_count, streams);
        if (tag_reads) (*tag_reads)++;
    }
    /* LMDB read-transaction pages remain stable while these cursors advance.
     * The caller consumes this borrowed view before moving the group again. */
    *out_key = (unsigned char *)key_view;
    *out_len = key_len;
    return 1;
}

static int dblm_numeric_keytag_range_count(MDB_txn *txn, FlatDblmGlobalEnv *g,
        const char *field, int compare, int64_t lower, int64_t upper,
        uint64_t stop_after, uint64_t *out_count, uint64_t *out_reads);

static int dblm_numeric_keytag_json_cursor_intersection(MDB_txn *txn,
        FlatDblmGlobalEnv *g, const char *field, int compare, int64_t lower,
        int64_t upper, MDB_cursor **index_cursors, const FlatDblmIndexScan *scans,
        size_t scan_count, FlatDblmIndexLookupCallback callback, void *user,
        size_t max_candidates, size_t max_bytes, uint64_t *out_count,
        uint64_t *out_reads, uint64_t *out_unique, uint64_t *out_probes,
        size_t *out_temporary_bytes);

int flat_dblm_keytag_intersect_indexes_atoms(FlatDblmRuntime *rt, uint32_t id,
        uint64_t task_id, const FlatDblmKeyTagAtom *atoms, size_t atom_count,
        const FlatDblmIndexScan *scans, size_t scan_count,
        FlatDblmIndexLookupCallback callback, void *user, uint64_t *out_count,
        uint64_t *out_tag_reads, uint64_t *out_unique_candidates,
        uint64_t *out_index_probes, size_t max_candidates, size_t max_bytes,
        int *out_numeric_state, int *out_numeric_used, size_t *out_temporary_bytes,
        char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL; MDB_txn *txn = NULL; MDB_cursor *records = NULL;
    MDB_cursor **index_cursors = NULL; MDB_dbi *index_dbis = NULL;
    DblmKeyTagPostingStream *streams = NULL; size_t *heaps = NULL, *heap_counts = NULL;
    unsigned char **current = NULL; size_t *current_len = NULL;
    size_t stream_count = 0, i, j; MDB_val k, v, primary_value;
    unsigned char exact_atoms[FLAT_DBLM_MAX_INDEXES] = {0};
    DblmKeyTagBackfillMeta meta; uint64_t emitted = 0, reads = 0, unique = 0, probes = 0, seek_calls = 0;
    size_t *seek_scratch = NULL;
    int explicit_txn = 0, found = 0, rc = 0;
    int numeric_atom_index = -1, numeric_atom_count = 0;
    int numeric_state = -1, numeric_ready = 0, numeric_used = 0;
    size_t numeric_temporary_bytes = 0;
    uint64_t numeric_reads = 0, numeric_unique = 0, numeric_probes = 0;
    if (out_count) *out_count = 0;
    if (out_tag_reads) *out_tag_reads = 0;
    if (out_unique_candidates) *out_unique_candidates = 0;
    if (out_index_probes) *out_index_probes = 0;
    if (out_numeric_state) *out_numeric_state = -1;
    if (out_numeric_used) *out_numeric_used = 0;
    if (out_temporary_bytes) *out_temporary_bytes = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !atoms || atom_count < 2 || atom_count > FLAT_DBLM_MAX_INDEXES ||
        !scans || !scan_count || scan_count > FLAT_DBLM_MAX_INDEXES || !callback || !out_count) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagIntersectAtoms.args");
        return -1;
    }
    for (i=0;i<atom_count;i++) {
        if (!atoms[i].field || !atoms[i].field[0] || atoms[i].kind<0 || atoms[i].kind>3 || (atoms[i].kind==3 && !atoms[i].string_value)) return -1;
        if (atoms[i].kind == 2 && (atoms[i].compare == FLAT_DBLM_KQ_GT ||
            atoms[i].compare == FLAT_DBLM_KQ_GE || atoms[i].compare == FLAT_DBLM_KQ_LT ||
            atoms[i].compare == FLAT_DBLM_KQ_LE || atoms[i].compare == 6)) {
            numeric_atom_index = (int)i;
            numeric_atom_count++;
        }
    }
    /* Any positive numeric range atom is a safe candidate superset for the
     * enclosing AND. The callback rechecks every atom in the complete AST,
     * so additional numeric ranges need not be merged across value-ordered
     * postings (which would require a second primary-key materialization).
     * Stage978 selects the smallest measured positive range as the driver. */
    if (numeric_atom_count == 0) numeric_atom_index = -1;
    for (i=0;i<scan_count;i++) if (!scans[i].name || !dblm_index_name_valid(scans[i].name,scans[i].name_len) || !scans[i].index_key || !scans[i].index_key_len) return -1;
    index_cursors=calloc(scan_count,sizeof(*index_cursors)); index_dbis=calloc(scan_count,sizeof(*index_dbis));
    streams=calloc(FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,sizeof(*streams));
    heaps=calloc(atom_count*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,sizeof(*heaps)); heap_counts=calloc(atom_count,sizeof(*heap_counts));
    current=calloc(atom_count,sizeof(*current)); current_len=calloc(atom_count,sizeof(*current_len));
    seek_scratch=calloc(FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,sizeof(*seek_scratch));
    if(!index_cursors||!index_dbis||!streams||!heaps||!heap_counts||!current||!current_len||!seek_scratch){rc=ENOMEM;goto fail_no_txn;}
    if(dblm_resolve(rt,id,task_id,0,&g,&txn,&explicit_txn,err,err_sz)!=0 || !explicit_txn || !txn){if(err&&err_sz&&!err[0])snprintf(err,err_sz,"dblm.keyTagIntersectAtoms.transaction_required");goto fail_no_txn;}
    if (!g) { rc = 1; goto done; }
    for (i = 0; i < scan_count; ++i)
        if (scans[i].index_key_len > (size_t)mdb_env_get_maxkeysize(g->env)) { rc = 1; goto done; }
    if(g->key_tag_mode!=1u){rc=1;goto done;}
    rc=dblm_keytag_backfill_get(txn,g,&meta,&found); if(rc!=0)goto fail;
    if(!found||meta.state!=FLAT_DBLM_KEYTAG_BACKFILL_READY){rc=1;goto done;}
    if (numeric_atom_index >= 0) {
        DblmKeyTagBackfillMeta numeric_meta; int numeric_found = 0;
        numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_DISABLED;
        if (g->numeric_key_index) {
            rc = dblm_numeric_backfill_get(txn, g, &numeric_meta, &numeric_found);
            if (rc != 0) goto fail;
            if (!numeric_found) numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
            else if (numeric_meta.state == FLAT_DBLM_NUMERIC_BACKFILL_READY) {
                numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_READY;
                numeric_ready = 1;
            } else numeric_state = numeric_meta.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED
                ? FLAT_DBLM_NUMERIC_LOOKUP_PAUSED : FLAT_DBLM_NUMERIC_LOOKUP_BUILDING;
        }
        if (out_numeric_state) *out_numeric_state = numeric_state;
    }
    for(i=0;i<scan_count;i++){
        FlatDblmIndexDef def; MDB_val ck,cv; ck.mv_data=(void*)scans[i].name;ck.mv_size=scans[i].name_len;
        rc=mdb_get(txn,g->catalog_dbi,&ck,&cv);if(rc!=0)goto fail;
        if(dblm_index_catalog_decode(&cv,scans[i].name,scans[i].name_len,&def)!=0||!def.ready||(scans[i].path&&(strlen(def.path)!=scans[i].path_len||memcmp(def.path,scans[i].path,scans[i].path_len)))){rc=MDB_NOTFOUND;goto fail;}
        rc=dblm_index_dbi_open(txn,g,def.physical_name,0,&index_dbis[i]);if(rc!=0)goto fail;rc=dblm_index_cursor_open(txn,g,index_dbis[i],&index_cursors[i]);if(rc!=0)goto fail;
    }
    /* Stage978: among multiple positive numeric ranges, choose the one with
     * the fewest measured postings as the bounded candidate driver. Counts
     * are exact up to the current best and stop immediately once a range is
     * known to be larger. A single range avoids this estimation pass. The
     * callback still rechecks the complete AST, so all other predicates keep
     * their normal semantics and same-snapshot visibility. */
    if (numeric_ready) {
        const FlatDblmKeyTagAtom *numeric_atom;
        uint64_t estimate_reads = 0;
        size_t effective_max_candidates = max_candidates ? max_candidates : 262144u;
        if (numeric_atom_count > 1) {
            uint64_t best_count = (uint64_t)effective_max_candidates;
            int have_best = 0;
            for (i = 0; i < atom_count; ++i) {
                uint64_t candidate_count = 0, candidate_reads = 0;
                int estimate_rc;
                if (atoms[i].kind != 2 ||
                    !((atoms[i].compare >= FLAT_DBLM_KQ_GT && atoms[i].compare <= FLAT_DBLM_KQ_LE) ||
                      atoms[i].compare == 6)) continue;
                estimate_rc = dblm_numeric_keytag_range_count(txn, g, atoms[i].field,
                        atoms[i].compare, atoms[i].integer_value, atoms[i].integer_upper,
                        best_count, &candidate_count, &candidate_reads);
                if (estimate_rc != 0) {
                    if (estimate_rc != 1) { rc = estimate_rc; goto fail; }
                    continue;
                }
                estimate_reads += candidate_reads;
                if (!have_best || candidate_count < best_count) {
                    best_count = candidate_count;
                    numeric_atom_index = (int)i;
                    have_best = 1;
                }
                if (best_count == 0) break;
            }
        }
        numeric_atom = &atoms[numeric_atom_index];
        rc = dblm_numeric_keytag_json_cursor_intersection(txn, g, numeric_atom->field,
                numeric_atom->compare, numeric_atom->integer_value,
                numeric_atom->integer_upper, index_cursors, scans, scan_count,
                callback, user, effective_max_candidates,
                max_bytes ? max_bytes : (64u * 1024u * 1024u), &emitted,
                &numeric_reads, &numeric_unique, &numeric_probes,
                &numeric_temporary_bytes);
        numeric_reads += estimate_reads;
        if (rc == 0) {
            numeric_used = 1;
            reads = numeric_reads; unique = numeric_unique; probes = numeric_probes;
            if (out_numeric_used) *out_numeric_used = 1;
            if (out_temporary_bytes) *out_temporary_bytes = numeric_temporary_bytes;
            goto done;
        }
        if (rc != 1) goto fail;
        /* Include bounded estimate/materialization work even when the numeric
         * attempt falls back to the dictionary posting merge. */
        reads += numeric_reads;
        rc = 0;
        emitted = numeric_unique = numeric_probes = 0;
        numeric_temporary_bytes = 0;
    }
    /* Resolve exact positive atoms through hash -> canonical ID -> one posting
     * cursor. Only range/exists atoms enumerate the canonical records DBI. */
    for (i=0;i<atom_count;i++) {
        uint64_t tag_id = 0; int tag_found = 0, has_postings = 0;
        rc = dblm_keytag_atom_exact_id(txn,g,&atoms[i],&tag_id,&tag_found);
        if (rc == 0) continue; /* this atom needs dictionary enumeration */
        if (rc != 1) goto fail;
        exact_atoms[i] = 1;
        if (!tag_found) { rc=0; goto done; }
        if (stream_count>=FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS) { rc=1; goto done; }
        rc=dblm_keytag_open_posting_stream(txn,g,tag_id,&streams[stream_count],&has_postings);
        if(rc!=0)goto fail;
        if(has_postings)dblm_keytag_heap_push(heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,
                &heap_counts[i],stream_count,streams);
        stream_count++;
    }
    {
        int needs_records = 0;
        for(i=0;i<atom_count;i++) if(!exact_atoms[i]) { needs_records=1; break; }
        if(needs_records) {
            rc=mdb_cursor_open(txn,g->keytag_records_dbi,&records); if(rc!=0)goto fail;
            rc=mdb_cursor_get(records,&k,&v,MDB_FIRST);
            while(rc==0){
                if(k.mv_size!=8u){rc=MDB_BAD_VALSIZE;goto fail;}
                for(i=0;i<atom_count;i++) if(!exact_atoms[i] &&
                    dblm_keytag_atom_match((const unsigned char*)v.mv_data,v.mv_size,atoms[i].field,atoms[i].kind,atoms[i].compare,atoms[i].integer_value,atoms[i].integer_upper,atoms[i].string_value)){
                    DblmKeyTagPostingStream *st; size_t *heap=heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS;
                    if(stream_count>=FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS){rc=1;goto done;}
                    st=&streams[stream_count]; memcpy(st->id_bytes,k.mv_data,8); st->key.mv_data=st->id_bytes; st->key.mv_size=8;
                    rc=mdb_cursor_open(txn,g->keytag_postings_dbi,&st->cursor); if(rc!=0)goto fail;
                    stream_count++;
                    rc=mdb_cursor_get(st->cursor,&st->key,&st->value,MDB_SET);
                    if(rc==MDB_NOTFOUND){mdb_cursor_close(st->cursor);st->cursor=NULL;rc=0;}
                    else if(rc!=0)goto fail;
                    else dblm_keytag_heap_push(heap,&heap_counts[i],stream_count-1u,streams);
                }
                rc=mdb_cursor_get(records,&k,&v,MDB_NEXT);
            }
            if (rc == MDB_NOTFOUND) rc = 0;
            if (rc != 0) goto fail;
            mdb_cursor_close(records);
            records = NULL;
        }
    }
    for(i=0;i<atom_count;i++){
        int nr=dblm_keytag_group_next(streams,heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,&heap_counts[i],&current[i],&current_len[i],&reads);
        if(nr<0){rc=ENOMEM;goto fail;} if(!nr){rc=0;goto done;}
    }
    for(;;){
        size_t max_group=0; int changed;
        for(i=1;i<atom_count;i++) if(dblm_bytes_compare(current[i],current_len[i],current[max_group],current_len[max_group])>0)max_group=i;
        do {
            changed=0;
            for(i=0;i<atom_count;i++) while(dblm_bytes_compare(current[i],current_len[i],current[max_group],current_len[max_group])<0){
                int nr;
                nr = dblm_keytag_group_seek_at_least(streams,
                        heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,
                        &heap_counts[i], seek_scratch, current[max_group],
                        current_len[max_group], &seek_calls);
                if(nr<0){rc=ENOMEM;goto fail;}
                if(nr>1){rc=nr;goto fail;}
                if(!nr){rc=0;goto done;}
                nr=dblm_keytag_group_next(streams,heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,&heap_counts[i],&current[i],&current_len[i],&reads);
                if(nr<0){rc=ENOMEM;goto fail;} if(!nr){rc=0;goto done;}
                if(dblm_bytes_compare(current[i],current_len[i],current[max_group],current_len[max_group])>0){max_group=i;changed=1;}
            }
        } while(changed);
        { unsigned char *candidate=current[0]; int matched=1,stop=0; unique++;
          for(j=0;j<scan_count;j++){MDB_val ik,iv;ik.mv_data=(void*)scans[j].index_key;ik.mv_size=scans[j].index_key_len;iv.mv_data=candidate;iv.mv_size=current_len[0];probes++;rc=mdb_cursor_get(index_cursors[j],&ik,&iv,MDB_GET_BOTH);if(rc==MDB_NOTFOUND){rc=0;matched=0;break;}if(rc!=0)goto fail;}
          if(matched){MDB_val pk;pk.mv_data=candidate;pk.mv_size=current_len[0];rc=mdb_get(txn,g->dbi,&pk,&primary_value);if(rc==MDB_NOTFOUND)rc=0;else if(rc!=0)goto fail;else{int cb=callback(candidate,current_len[0],primary_value.mv_data,primary_value.mv_size,user);if(cb<0){rc=-1;goto fail;}emitted++;if(cb>0)stop=1;}}
          if(stop){rc=0;goto done;}
        }
        for(i=0;i<atom_count;i++){int nr;current[i]=NULL;nr=dblm_keytag_group_next(streams,heaps+i*FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS,&heap_counts[i],&current[i],&current_len[i],&reads);if(nr<0){rc=ENOMEM;goto fail;}if(!nr){rc=0;goto done;}}
    }
fail:
    if (out_lmdb_code) *out_lmdb_code = rc;
    if (rc > 0) dblm_error(err, err_sz, "keyTagIntersectAtoms", rc);
    else if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.keyTagIntersectAtoms.failed");
done:
    if(records)mdb_cursor_close(records);
    if(streams)for(i=0;i<stream_count;i++)if(streams[i].cursor)mdb_cursor_close(streams[i].cursor);
    if(index_cursors)for(i=0;i<scan_count;i++)if(index_cursors[i])dblm_index_cursor_close(txn, g, index_dbis[i], index_cursors[i]);
    free(index_cursors);free(index_dbis);free(streams);free(heaps);free(heap_counts);free(current);free(current_len);free(seek_scratch);
    if (out_count) *out_count = emitted;
    if (out_tag_reads) *out_tag_reads = reads;
    if (out_unique_candidates) *out_unique_candidates = unique;
    if (out_index_probes) *out_index_probes = probes;
    if (out_numeric_state && numeric_atom_index >= 0) *out_numeric_state = numeric_state;
    if (out_numeric_used) *out_numeric_used = numeric_used;
    if (out_temporary_bytes && numeric_used) *out_temporary_bytes = numeric_temporary_bytes;
    return rc;
fail_no_txn:
    free(index_cursors);free(index_dbis);free(streams);free(heaps);free(heap_counts);free(current);free(current_len);free(seek_scratch);return -1;
}

typedef struct DblmNumericCandidateKey {
    unsigned char *data;
    size_t len;
} DblmNumericCandidateKey;

static int dblm_numeric_candidate_key_compare(const void *a, const void *b) {
    const DblmNumericCandidateKey *x = (const DblmNumericCandidateKey *)a;
    const DblmNumericCandidateKey *y = (const DblmNumericCandidateKey *)b;
    return dblm_bytes_compare(x->data, x->len, y->data, y->len);
}

/* Stage978: count a numeric range's postings without materializing keys.
 * Stop as soon as the current best candidate count is exceeded. This gives
 * the planner an exact comparison whenever a range is no larger than the
 * current best, while bounding work for broad ranges. */
static int dblm_numeric_keytag_range_count(MDB_txn *txn, FlatDblmGlobalEnv *g,
        const char *field, int compare, int64_t lower, int64_t upper,
        uint64_t stop_after, uint64_t *out_count, uint64_t *out_reads) {
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    unsigned char seek[FLAT_DBLM_KEY_TAG_FIELD_MAX + 9u];
    unsigned char min_encoded[8], bound[8], upper_encoded[8];
    size_t field_len = strlen(field), key_len = field_len + 9u;
    uint64_t count = 0;
    int rc = 0;
    if (out_count) *out_count = 0;
    if (out_reads) *out_reads = 0;
    if (field_len > FLAT_DBLM_KEY_TAG_FIELD_MAX) return 1;
    memcpy(seek, field, field_len); seek[field_len] = 0;
    flat_dblm_numeric_key_encode(INT64_MIN, min_encoded);
    flat_dblm_numeric_key_encode(lower, bound);
    if (compare == 6) flat_dblm_numeric_key_encode(upper, upper_encoded);
    if (compare == FLAT_DBLM_KQ_LT || compare == FLAT_DBLM_KQ_LE)
        memcpy(seek + field_len + 1u, min_encoded, 8);
    else memcpy(seek + field_len + 1u, bound, 8);
    rc = mdb_cursor_open(txn, g->numeric_index_dbi, &cursor);
    if (rc != 0) goto done;
    key.mv_data = seek; key.mv_size = key_len;
    rc = mdb_cursor_get(cursor, &key, &value, MDB_SET_RANGE);
    if (rc == MDB_NOTFOUND) { rc = 0; goto done; }
    if (compare == FLAT_DBLM_KQ_GT && key.mv_size == key_len &&
        memcmp(key.mv_data, seek, key_len) == 0) {
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT_NODUP);
        if (rc == MDB_NOTFOUND) { rc = 0; goto done; }
        if (rc != 0) goto done;
    }
    while (rc == 0) {
        int cmp;
        if (key.mv_size != key_len || memcmp(key.mv_data, field, field_len) != 0 ||
            ((const unsigned char *)key.mv_data)[field_len] != 0) break;
        cmp = memcmp((const unsigned char *)key.mv_data + field_len + 1u,
                     compare == 6 ? upper_encoded : bound, 8);
        if ((compare == FLAT_DBLM_KQ_LT && cmp >= 0) ||
            (compare == FLAT_DBLM_KQ_LE && cmp > 0) ||
            (compare == 6 && cmp > 0)) break;
        count++;
        if (count > stop_after) break;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
        if (rc == MDB_NOTFOUND) { rc = 0; break; }
    }
done:
    if (cursor) mdb_cursor_close(cursor);
    if (out_count) *out_count = count;
    if (out_reads) *out_reads = count;
    return rc;
}

/* Stage975: materialize only the bounded numeric-range side, sort/deduplicate
 * primary keys, then probe the READY JSON cursors. Numeric DBI order is by
 * (field,value), not primary key, so feeding it directly to the posting merge
 * heap would be incorrect. The explicit budget makes this path fail closed. */
static int dblm_numeric_keytag_json_cursor_intersection(MDB_txn *txn,
        FlatDblmGlobalEnv *g, const char *field, int compare, int64_t lower,
        int64_t upper, MDB_cursor **index_cursors, const FlatDblmIndexScan *scans,
        size_t scan_count, FlatDblmIndexLookupCallback callback, void *user,
        size_t max_candidates, size_t max_bytes, uint64_t *out_count,
        uint64_t *out_reads, uint64_t *out_unique, uint64_t *out_probes,
        size_t *out_temporary_bytes) {
    MDB_cursor *cursor = NULL;
    MDB_val key, value;
    DblmNumericCandidateKey *items = NULL;
    size_t count = 0, capacity = 0, bytes = 0, i, unique_count = 0;
    unsigned char seek[FLAT_DBLM_KEY_TAG_FIELD_MAX + 9u];
    unsigned char min_encoded[8], bound[8], upper_encoded[8];
    size_t field_len = strlen(field), key_len = field_len + 9u;
    uint64_t reads = 0, unique = 0, probes = 0, emitted = 0;
    size_t peak_bytes = 0;
    int rc = 0;
    if (field_len > FLAT_DBLM_KEY_TAG_FIELD_MAX) goto done;
    memcpy(seek, field, field_len); seek[field_len] = 0;
    flat_dblm_numeric_key_encode(INT64_MIN, min_encoded);
    flat_dblm_numeric_key_encode(lower, bound);
    if (compare == 6) flat_dblm_numeric_key_encode(upper, upper_encoded);
    if (compare == FLAT_DBLM_KQ_LT || compare == FLAT_DBLM_KQ_LE)
        memcpy(seek + field_len + 1u, min_encoded, 8);
    else
        memcpy(seek + field_len + 1u, bound, 8);
    rc = mdb_cursor_open(txn, g->numeric_index_dbi, &cursor);
    if (rc != 0) goto done;
    key.mv_data = seek; key.mv_size = key_len;
    rc = mdb_cursor_get(cursor, &key, &value, MDB_SET_RANGE);
    if (rc == MDB_NOTFOUND) { rc = 0; goto done; }
    if (compare == FLAT_DBLM_KQ_GT && key.mv_size == key_len &&
        memcmp(key.mv_data, seek, key_len) == 0) {
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT_NODUP);
        if (rc == MDB_NOTFOUND) { rc = 0; goto done; }
        if (rc != 0) goto done;
    }
    while (rc == 0) {
        int cmp;
        if (key.mv_size != key_len || memcmp(key.mv_data, field, field_len) != 0 ||
            ((const unsigned char *)key.mv_data)[field_len] != 0) break;
        cmp = memcmp((const unsigned char *)key.mv_data + field_len + 1u,
                     compare == 6 ? upper_encoded : bound, 8);
        if ((compare == FLAT_DBLM_KQ_LT && cmp >= 0) ||
            (compare == FLAT_DBLM_KQ_LE && cmp > 0) ||
            (compare == 6 && cmp > 0)) break;
        if (count >= max_candidates || value.mv_size > max_bytes ||
            bytes > max_bytes - value.mv_size ||
            (count + 1u) > (max_bytes - bytes - value.mv_size) / sizeof(*items) ||
            (capacity && capacity * sizeof(*items) > max_bytes - bytes - value.mv_size)) {
            rc = 1; goto done;
        }
        if (count == capacity) {
            size_t next = capacity ? capacity * 2u : 64u;
            size_t budget_capacity = (max_bytes - bytes) / sizeof(*items);
            DblmNumericCandidateKey *grown;
            if (next > max_candidates) next = max_candidates;
            if (next > budget_capacity) next = budget_capacity;
            if (next <= capacity || next > SIZE_MAX / sizeof(*items)) { rc = 1; goto done; }
            grown = (DblmNumericCandidateKey *)realloc(items, next * sizeof(*items));
            if (!grown) { rc = ENOMEM; goto done; }
            items = grown; capacity = next;
            if (capacity * sizeof(*items) + bytes > peak_bytes)
                peak_bytes = capacity * sizeof(*items) + bytes;
        }
        items[count].data = (unsigned char *)malloc(value.mv_size ? value.mv_size : 1u);
        if (!items[count].data) { rc = ENOMEM; goto done; }
        if (value.mv_size) memcpy(items[count].data, value.mv_data, value.mv_size);
        items[count].len = value.mv_size;
        bytes += value.mv_size;
        if (capacity * sizeof(*items) + bytes > peak_bytes)
            peak_bytes = capacity * sizeof(*items) + bytes;
        count++; reads++;
        rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
        if (rc == MDB_NOTFOUND) { rc = 0; break; }
    }
    if (rc != 0) goto done;
    if (count > 1u) qsort(items, count, sizeof(*items), dblm_numeric_candidate_key_compare);
    for (i = 0; i < count; ++i) {
        size_t j;
        int matches = 1;
        if (unique_count && dblm_bytes_compare(items[i].data, items[i].len,
                items[unique_count - 1u].data, items[unique_count - 1u].len) == 0) {
            free(items[i].data); items[i].data = NULL; continue;
        }
        if (unique_count != i) {
            items[unique_count] = items[i];
            items[i].data = NULL;
        }
        unique_count++;
        unique++;
        for (j = 0; j < scan_count; ++j) {
            MDB_val ik, iv;
            ik.mv_data = (void *)scans[j].index_key; ik.mv_size = scans[j].index_key_len;
            iv.mv_data = items[unique_count - 1u].data; iv.mv_size = items[unique_count - 1u].len;
            probes++;
            rc = mdb_cursor_get(index_cursors[j], &ik, &iv, MDB_GET_BOTH);
            if (rc == MDB_NOTFOUND) { rc = 0; matches = 0; break; }
            if (rc != 0) goto done;
        }
        if (matches) {
            MDB_val pk, primary;
            pk.mv_data = items[unique_count - 1u].data; pk.mv_size = items[unique_count - 1u].len;
            rc = mdb_get(txn, g->dbi, &pk, &primary);
            if (rc == MDB_NOTFOUND) rc = 0;
            else if (rc != 0) goto done;
            else {
                int cb = callback(pk.mv_data, pk.mv_size, primary.mv_data, primary.mv_size, user);
                if (cb < 0) { rc = -1; goto done; }
                emitted++;
                if (cb > 0) break;
            }
        }
    }
    rc = 0;
done:
    if (cursor) mdb_cursor_close(cursor);
    for (i = 0; i < count; ++i) free(items[i].data);
    free(items);
    if (out_count) *out_count = emitted;
    if (out_reads) *out_reads = reads;
    if (out_unique) *out_unique = unique;
    if (out_probes) *out_probes = probes;
    if (out_temporary_bytes) *out_temporary_bytes = peak_bytes;
    return rc;
}

int flat_dblm_keytag_intersect_indexes_atom(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
        const char *field, int kind, int compare, int64_t integer_value, int64_t integer_upper,
        const char *string_value, const FlatDblmIndexScan *scans, size_t scan_count,
        FlatDblmIndexLookupCallback callback, void *user, uint64_t *out_count,
        uint64_t *out_tag_reads, uint64_t *out_unique_candidates, uint64_t *out_index_probes,
        size_t max_candidates, size_t max_bytes, int *out_numeric_state,
        int *out_numeric_used, size_t *out_temporary_bytes,
        char *err, size_t err_sz, int *out_lmdb_code) {
    FlatDblmGlobalEnv *g = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *records = NULL;
    MDB_cursor **index_cursors = NULL;
    MDB_dbi *index_dbis = NULL;
    DblmKeyTagPostingStream *streams = NULL;
    size_t *heap = NULL;
    size_t stream_count = 0, heap_count = 0, i;
    MDB_val k, v, primary_value;
    DblmKeyTagBackfillMeta meta;
    uint64_t count = 0, tag_reads = 0, unique_candidates = 0, probes = 0;
    size_t numeric_temporary_bytes = 0;
    int explicit_txn = 0, found = 0, rc = 0;
    int numeric_state = -1, numeric_ready = 0;
    if (out_numeric_state) *out_numeric_state = -1;
    if (out_numeric_used) *out_numeric_used = 0;
    if (out_temporary_bytes) *out_temporary_bytes = 0;
    if (out_count) *out_count = 0;
    if (out_tag_reads) *out_tag_reads = 0;
    if (out_unique_candidates) *out_unique_candidates = 0;
    if (out_index_probes) *out_index_probes = 0;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (!rt || !field || !field[0] || !callback || !out_count ||
        !scans || !scan_count || scan_count > FLAT_DBLM_MAX_INDEXES ||
        kind < 0 || kind > 3 || (kind == 3 && !string_value)) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagIntersect.args");
        return -1;
    }
    for (i = 0; i < scan_count; ++i) {
        if (!scans[i].name || !dblm_index_name_valid(scans[i].name, scans[i].name_len) ||
            !scans[i].index_key || !scans[i].index_key_len ||
            (scans[i].path_len && !scans[i].path)) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagIntersect.args");
            return -1;
        }
    }
    index_cursors = (MDB_cursor **)calloc(scan_count, sizeof(*index_cursors));
    index_dbis = (MDB_dbi *)calloc(scan_count, sizeof(*index_dbis));
    streams = (DblmKeyTagPostingStream *)calloc(FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS, sizeof(*streams));
    heap = (size_t *)malloc(FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS * sizeof(*heap));
    if (!index_cursors || !index_dbis || !streams || !heap) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagIntersect.memory");
        goto fail_no_txn;
    }
    if (dblm_resolve(rt, id, task_id, 0, &g, &txn, &explicit_txn, err, err_sz) != 0 ||
        !explicit_txn || !txn) {
        if (err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.keyTagIntersect.transaction_required");
        goto fail_no_txn;
    }
    if (!g) { rc = 1; goto done; }
    for (i = 0; i < scan_count; ++i)
        if (scans[i].index_key_len > (size_t)mdb_env_get_maxkeysize(g->env)) { rc = 1; goto done; }
    if (g->key_tag_mode != 1u) { rc = 1; goto done; }
    rc = dblm_keytag_backfill_get(txn, g, &meta, &found);
    if (rc != 0) goto fail;
    if (!found || meta.state != FLAT_DBLM_KEYTAG_BACKFILL_READY) { rc = 1; goto done; }

    if (kind == 2 && (compare == FLAT_DBLM_KQ_GT || compare == FLAT_DBLM_KQ_GE ||
        compare == FLAT_DBLM_KQ_LT || compare == FLAT_DBLM_KQ_LE || compare == 6)) {
        DblmKeyTagBackfillMeta numeric_meta; int numeric_found = 0;
        numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_DISABLED;
        if (!g->numeric_key_index) numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_DISABLED;
        else {
            rc = dblm_numeric_backfill_get(txn, g, &numeric_meta, &numeric_found);
            if (rc != 0) goto fail;
            if (!numeric_found) numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND;
            else if (numeric_meta.state == FLAT_DBLM_NUMERIC_BACKFILL_READY) {
                numeric_state = FLAT_DBLM_NUMERIC_LOOKUP_READY; numeric_ready = 1;
            } else numeric_state = numeric_meta.state == FLAT_DBLM_NUMERIC_BACKFILL_PAUSED
                ? FLAT_DBLM_NUMERIC_LOOKUP_PAUSED : FLAT_DBLM_NUMERIC_LOOKUP_BUILDING;
        }
        if (out_numeric_state) *out_numeric_state = numeric_state;
    }

    /* A READY numeric range is the driving source for the JSON cursor path.
     * Other states retain the established dictionary-posting fallback. */
    if (!numeric_ready) {
    /* Exact positive equality atoms resolve one canonical ID by hash. */
    {
        uint64_t tag_id = 0; int tag_found = 0, has_postings = 0;
        rc = dblm_keytag_atom_find_exact_id(txn,g,field,kind,compare,
                integer_value,string_value,&tag_id,&tag_found);
        if (rc == 1) {
            if (!tag_found) { rc=0; goto done; }
            rc = dblm_keytag_open_posting_stream(txn,g,tag_id,&streams[0],&has_postings);
            if (rc != 0) goto fail;
            if (has_postings) { stream_count=1; dblm_keytag_heap_push(heap,&heap_count,0,streams); }
        } else if (rc == 0) {
            /* Non-equality atoms (exists and integer ranges) enumerate records. */
            rc = mdb_cursor_open(txn, g->keytag_records_dbi, &records);
            if (rc != 0) goto fail;
            rc = mdb_cursor_get(records, &k, &v, MDB_FIRST);
            while (rc == 0) {
                if (k.mv_size != 8u) { rc = MDB_BAD_VALSIZE; goto fail; }
                if (dblm_keytag_atom_match((const unsigned char *)v.mv_data, v.mv_size,
                        field, kind, compare, integer_value, integer_upper, string_value)) {
                    DblmKeyTagPostingStream *stream;
                    if (stream_count >= FLAT_DBLM_KEYTAG_MAX_MERGE_STREAMS) { rc = 1; goto done; }
                    stream = &streams[stream_count];
                    memcpy(stream->id_bytes, k.mv_data, sizeof(stream->id_bytes));
                    stream->key.mv_data = stream->id_bytes; stream->key.mv_size = sizeof(stream->id_bytes);
                    rc = mdb_cursor_open(txn, g->keytag_postings_dbi, &stream->cursor);
                    if (rc != 0) goto fail;
                    stream_count++;
                    rc = mdb_cursor_get(stream->cursor, &stream->key, &stream->value, MDB_SET);
                    if (rc == MDB_NOTFOUND) {
                        mdb_cursor_close(stream->cursor); stream->cursor = NULL; rc = 0;
                    } else if (rc != 0) goto fail;
                    else dblm_keytag_heap_push(heap, &heap_count, stream_count - 1u, streams);
                }
                rc = mdb_cursor_get(records, &k, &v, MDB_NEXT);
            }
            if (rc == MDB_NOTFOUND) rc = 0;
            if (rc != 0) goto fail;
            mdb_cursor_close(records); records = NULL;
        } else goto fail;
    }
    }
    if (!numeric_ready && !heap_count) { rc = 0; goto done; }

    for (i = 0; i < scan_count; ++i) {
        FlatDblmIndexDef def;
        MDB_val ck, cv;
        ck.mv_data = (void *)scans[i].name; ck.mv_size = scans[i].name_len;
        rc = mdb_get(txn, g->catalog_dbi, &ck, &cv);
        if (rc != 0) goto fail;
        if (dblm_index_catalog_decode(&cv, scans[i].name, scans[i].name_len, &def) != 0) {
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        if (!def.ready || (scans[i].path &&
            (strlen(def.path) != scans[i].path_len || memcmp(def.path, scans[i].path, scans[i].path_len)))) {
            rc = MDB_NOTFOUND; goto fail;
        }
        rc = dblm_index_dbi_open(txn, g, def.physical_name, 0, &index_dbis[i]);
        if (rc != 0) goto fail;
        rc = dblm_index_cursor_open(txn, g, index_dbis[i], &index_cursors[i]);
        if (rc != 0) goto fail;
    }

    if (numeric_ready) {
        rc = dblm_numeric_keytag_json_cursor_intersection(txn, g, field, compare,
                integer_value, integer_upper, index_cursors, scans, scan_count,
                callback, user, max_candidates ? max_candidates : 262144u,
                max_bytes ? max_bytes : (64u * 1024u * 1024u), &count,
                &tag_reads, &unique_candidates, &probes, &numeric_temporary_bytes);
        if (rc == 0 && out_numeric_used) *out_numeric_used = 1;
        if (out_temporary_bytes) *out_temporary_bytes = numeric_temporary_bytes;
        if (rc == 1) { /* Budget overflow: let the caller use its safe fallback. */
            count = tag_reads = unique_candidates = probes = 0;
            goto done;
        }
        if (rc != 0) goto fail;
        goto done;
    }

    while (heap_count) {
        size_t first = dblm_keytag_heap_pop(heap, &heap_count, streams);
        unsigned char *candidate_key;
        size_t candidate_len = streams[first].value.mv_size;
        int matches = 1, stop = 0;
        candidate_key = (unsigned char *)malloc(candidate_len ? candidate_len : 1u);
        if (!candidate_key) { rc = ENOMEM; goto fail; }
        if (candidate_len) memcpy(candidate_key, streams[first].value.mv_data, candidate_len);
        tag_reads++;

        /* Advance every stream currently at this primary key. This both
         * deduplicates keys with multiple matching tags and restores heap order. */
        for (;;) {
            size_t current = first;
            rc = mdb_cursor_get(streams[current].cursor, &streams[current].key,
                                &streams[current].value, MDB_NEXT_DUP);
            if (rc == MDB_NOTFOUND) {
                rc = 0;
                mdb_cursor_close(streams[current].cursor); streams[current].cursor = NULL;
            } else if (rc != 0) { free(candidate_key); goto fail; }
            else dblm_keytag_heap_push(heap, &heap_count, current, streams);

            if (!heap_count || streams[heap[0]].value.mv_size != candidate_len ||
                (candidate_len && memcmp(streams[heap[0]].value.mv_data, candidate_key, candidate_len) != 0))
                break;
            first = dblm_keytag_heap_pop(heap, &heap_count, streams);
            tag_reads++;
        }
        unique_candidates++;
        for (i = 0; i < scan_count; ++i) {
            MDB_val ik, iv;
            ik.mv_data = (void *)scans[i].index_key; ik.mv_size = scans[i].index_key_len;
            iv.mv_data = candidate_key; iv.mv_size = candidate_len;
            probes++;
            rc = mdb_cursor_get(index_cursors[i], &ik, &iv, MDB_GET_BOTH);
            if (rc == MDB_NOTFOUND) { rc = 0; matches = 0; break; }
            if (rc != 0) { free(candidate_key); goto fail; }
        }
        if (matches) {
            MDB_val pk; pk.mv_data = candidate_key; pk.mv_size = candidate_len;
            rc = mdb_get(txn, g->dbi, &pk, &primary_value);
            if (rc == MDB_NOTFOUND) rc = 0;
            else if (rc != 0) { free(candidate_key); goto fail; }
            else {
                int cb = callback(candidate_key, candidate_len,
                                  primary_value.mv_data, primary_value.mv_size, user);
                if (cb < 0) { free(candidate_key); rc = -1; if (err && err_sz) snprintf(err, err_sz, "dblm.keyTagIntersect.callback"); goto fail; }
                count++;
                if (cb > 0) stop = 1;
            }
        }
        free(candidate_key);
        if (stop) break;
    }
    rc = 0;
    goto done;
fail:
    if (out_lmdb_code) *out_lmdb_code = rc;
    if (rc > 0) dblm_error(err, err_sz, "keyTagIntersect", rc);
    else if (rc < 0 && err && err_sz && !err[0]) snprintf(err, err_sz, "dblm.keyTagIntersect.failed");
done:
    if (records) mdb_cursor_close(records);
    if (streams) for (i = 0; i < stream_count; ++i) if (streams[i].cursor) mdb_cursor_close(streams[i].cursor);
    if (index_cursors) for (i = 0; i < scan_count; ++i) if (index_cursors[i]) dblm_index_cursor_close(txn, g, index_dbis[i], index_cursors[i]);
    free(index_cursors); free(index_dbis); free(streams); free(heap);
    if (out_count) *out_count = count;
    if (out_tag_reads) *out_tag_reads = tag_reads;
    if (out_unique_candidates) *out_unique_candidates = unique_candidates;
    if (out_index_probes) *out_index_probes = probes;
    return rc;
fail_no_txn:
    free(index_cursors); free(index_dbis); free(streams); free(heap);
    return -1;
}

int flat_dblm_index_intersect2(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                               const FlatDblmIndexScan *left,
                               const FlatDblmIndexScan *right,
                               FlatDblmIndexLookupCallback callback, void *user,
                               uint64_t *out_count, char *err, size_t err_sz,
                               int *out_lmdb_code) {
    FlatDblmIndexScan scans[2];
    if (!left || !right) return -1;
    scans[0] = *left; scans[1] = *right;
    return flat_dblm_index_intersect_many(rt, id, task_id, scans, 2, callback, user,
                                          out_count, NULL, NULL, err, err_sz, out_lmdb_code);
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
    FlatDblmIndexDef catalog_def;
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
    if (bound_len > (size_t)mdb_env_get_maxkeysize(global->env)) {
        free(bound);
        if (err && err_sz) snprintf(err, err_sz, "dblm.index.value_too_long");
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
    {
        if (dblm_index_catalog_decode(&catalog_value, name, name_len, &catalog_def) != 0) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.catalog_corrupt");
            rc = MDB_BAD_VALSIZE; goto fail;
        }
        if (!catalog_def.ready) {
            if (err && err_sz) snprintf(err, err_sz, "dblm.index.not_ready");
            goto fail_no_lmdb;
        }
    }
    rc = dblm_index_dbi_open(txn, global, catalog_def.physical_name, 0, &index_dbi);
    if (rc != 0) { if (err && err_sz) snprintf(err, err_sz, "dblm.index.dbi_missing"); goto fail; }
    if (limit == 0) {
        free(bound);
        if (!explicit_txn) mdb_txn_abort(txn);
        return 0;
    }
    rc = dblm_index_cursor_open(txn, global, index_dbi, &cursor);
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
    if (cursor) dblm_index_cursor_close(txn, global, index_dbi, cursor);
    free(bound);
    if (!explicit_txn) mdb_txn_abort(txn);
    *out_count = emitted;
    return 0;
fail:
    if (cursor) dblm_index_cursor_close(txn, global, index_dbi, cursor);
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

int flat_dblm_scan_delete(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          FlatDblmSelectorKind selector_kind,
                          const void *start, size_t start_len,
                          const void *end, size_t end_len,
                          FlatDblmScanDeleteCallback callback, void *user,
                          uint64_t *out_deleted, char *err, size_t err_sz,
                          int *out_lmdb_code) {
    FlatDblmGlobalEnv *global = NULL;
    FlatDblmTransaction *tx_owner = NULL;
    MDB_txn *txn = NULL;
    MDB_cursor *cursor = NULL;
    MDB_val key, value, bound;
    uint64_t deleted = 0;
    int explicit_txn = 0, rc, decision;
    MDB_cursor_op op;
    if (out_lmdb_code) *out_lmdb_code = 0;
    if (out_deleted) *out_deleted = 0;
    if (!callback || !out_deleted || selector_kind < FLAT_DBLM_SELECT_ALL ||
        selector_kind > FLAT_DBLM_SELECT_RANGE) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.scan_delete.args");
        return -1;
    }
    if (dblm_resolve(rt, id, task_id, 1, &global, &txn, &explicit_txn,
                     err, err_sz) != 0) return -1;
    if (!explicit_txn) {
        if (err && err_sz) snprintf(err, err_sz, "dblm.scan_delete.transaction_required");
        return -1;
    }
    tx_owner = dblm_transaction_for(rt, id, task_id, err, err_sz);
    if (!tx_owner) return -1;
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
    rc = mdb_cursor_open(txn, global->dbi, &cursor);
    if (rc != 0) goto fail;
    memset(&key, 0, sizeof key);
    memset(&value, 0, sizeof value);
    if (selector_kind == FLAT_DBLM_SELECT_ALL) op = MDB_FIRST;
    else {
        key.mv_data = (void *)start;
        key.mv_size = start_len;
        op = selector_kind == FLAT_DBLM_SELECT_EXACT ? MDB_SET : MDB_SET_RANGE;
    }
    rc = mdb_cursor_get(cursor, &key, &value, (MDB_cursor_op)op);
    if (rc == MDB_NOTFOUND) rc = 0;
    else if (rc != 0) goto fail;
    else {
        for (;;) {
            if (dblm_is_catalog_key(key.mv_data, key.mv_size)) {
                if (selector_kind == FLAT_DBLM_SELECT_EXACT) break;
                rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
                if (rc == MDB_NOTFOUND) { rc = 0; break; }
                if (rc != 0) goto fail;
                continue;
            }
            if (selector_kind == FLAT_DBLM_SELECT_EXACT &&
                dblm_bytes_compare(key.mv_data, key.mv_size, start, start_len) != 0) break;
            if (selector_kind == FLAT_DBLM_SELECT_PREFIX &&
                (key.mv_size < start_len || memcmp(key.mv_data, start, start_len) != 0)) break;
            if (selector_kind == FLAT_DBLM_SELECT_RANGE &&
                dblm_bytes_compare(key.mv_data, key.mv_size, end, end_len) > 0) break;
            decision = callback(key.mv_data, key.mv_size, value.mv_data, value.mv_size, user);
            if (decision < 0) {
                if (err && err_sz) snprintf(err, err_sz, "dblm.scan_delete.callback");
                rc = EINVAL;
                goto fail;
            }
            if (decision > 0) {
                rc = dblm_index_update_record(txn, global, tx_owner, 0,
                        key.mv_data, key.mv_size, value.mv_data, value.mv_size, NULL, 0);
                if (rc != 0) goto fail;
                rc = dblm_keytag_update_record(txn, global, key.mv_data, key.mv_size, 1);
                if (rc != 0) goto fail;
                rc = mdb_cursor_del(cursor, 0);
                if (rc != 0) goto fail;
                deleted++;
            }
            if (selector_kind == FLAT_DBLM_SELECT_EXACT) break;
            rc = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
            if (rc == MDB_NOTFOUND) { rc = 0; break; }
            if (rc != 0) goto fail;
        }
    }
    mdb_cursor_close(cursor);
    *out_deleted = deleted;
    return 0;
fail:
    if (cursor) mdb_cursor_close(cursor);
    if (rc > 0) {
        dblm_error(err, err_sz, "scan_delete", rc);
        if (out_lmdb_code) *out_lmdb_code = rc;
    }
    return -1;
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
