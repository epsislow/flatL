#ifndef FLAT_DBLM_RUNTIME_H
#define FLAT_DBLM_RUNTIME_H

#include <stddef.h>
#include <stdint.h>
#include "flat_value.h"

#define FLAT_DBLM_MAX_HANDLES 32
#define FLAT_DBLM_PATH_MAX 1024
/* WASM host hook: prefix relative project LMDB environment paths. */
int flat_dblm_set_path_prefix(const char *prefix);
int flat_dblm_clear_project_paths(void);
int flat_dblm_register_project_path(const char *path);
int flat_dblm_resolve_project_path(const char *path, char *out, size_t out_sz);
int flat_dblm_resolve_open_path(const char *path, char *out, size_t out_sz);
int flat_dblm_wasm_register_relative_open_path(const char *path);
#define FLAT_DBLM_MAX_TRANSACTIONS 32
#define FLAT_DBLM_MAX_CURSORS 64
#define FLAT_DBLM_MAX_INDEXES 32
#define FLAT_DBLM_INDEX_NAME_MAX 48
#define FLAT_DBLM_INDEX_PATH_MAX 256
#define FLAT_DBLM_INDEX_DBI_NAME_MAX 64
#define FLAT_DBLM_TX_HANDLE_BIT UINT32_C(0x80000000)
#define FLAT_DBLM_CURSOR_HANDLE_BIT UINT32_C(0x40000000)

typedef enum FlatDblmSelectorKind {
    FLAT_DBLM_SELECT_ALL = 0,
    FLAT_DBLM_SELECT_EXACT = 1,
    FLAT_DBLM_SELECT_PREFIX = 2,
    FLAT_DBLM_SELECT_RANGE = 3
} FlatDblmSelectorKind;

/* The value pointer is borrowed from LMDB and is valid only for the duration
 * of the callback. For autocommit reads, the read transaction is closed after
 * the callback returns. For explicit transactions, the caller-owned transaction
 * remains active as usual. */
typedef int (*FlatDblmValueViewCallback)(const void *value, size_t value_len,
                                         void *user);
typedef int (*FlatDblmScanCallback)(const void *key, size_t key_len,
                                    const void *value, size_t value_len, void *user);
/* Return 1 to delete the current record, 0 to keep it, or -1 on failure. */
typedef int (*FlatDblmScanDeleteCallback)(const void *key, size_t key_len,
                                          const void *value, size_t value_len, void *user);
typedef int (*FlatDblmIndexLookupCallback)(const void *primary_key, size_t key_len,
                                           const void *primary_value, size_t value_len,
                                           void *user);

typedef struct FlatDblmIndexDef {
    char name[FLAT_DBLM_INDEX_NAME_MAX + 1];
    char path[FLAT_DBLM_INDEX_PATH_MAX + 1];
    char physical_name[FLAT_DBLM_INDEX_DBI_NAME_MAX + 1];
    int unique;
    int ready;
} FlatDblmIndexDef;


typedef enum FlatDblmIndexRebuildState {
    FLAT_DBLM_REBUILD_NOT_FOUND = 0,
    FLAT_DBLM_REBUILD_READY = 1,
    FLAT_DBLM_REBUILD_BUILDING = 2,
    FLAT_DBLM_REBUILD_PAUSED = 3
} FlatDblmIndexRebuildState;

typedef struct FlatDblmIndexRebuildStatus {
    FlatDblmIndexRebuildState state;
    uint64_t processed;
    uint64_t total;
    uint64_t journal_entries;
    uint64_t journal_bytes;
    unsigned progress;
    int rebuilding;
    int done;
} FlatDblmIndexRebuildStatus;

typedef struct FlatDblmIndexCheck {
    uint64_t checked_records;
    uint64_t expected_entries;
    uint64_t actual_entries;
    uint64_t missing_entries;
    uint64_t orphan_entries;
} FlatDblmIndexCheck;

/* Environment-wide LMDB capacity and primary-DB statistics. The used-byte
 * estimate is the mapped data-file extent, not live key/value payload bytes. */
typedef struct FlatDblmKeyTagStats {
    uint64_t tag_records;
    uint64_t hash_entries;
    uint64_t posting_entries;
    uint64_t tags_without_postings;
    uint64_t orphan_postings;
    unsigned key_tag_mode;
} FlatDblmKeyTagStats;

typedef struct FlatDblmKeyTagPruneResult {
    uint64_t dictionary_records_removed;
    uint64_t hash_entries_removed;
    uint64_t orphan_postings_removed;
} FlatDblmKeyTagPruneResult;

typedef struct FlatDblmStorageStats {
    uint64_t map_size;
    uint64_t data_file_bytes;
    uint64_t used_bytes;
    uint64_t free_map_bytes;
    uint64_t page_size;
    uint64_t last_page;
    uint64_t last_txn_id;
    uint64_t max_readers;
    uint64_t num_readers;
    uint64_t main_branch_pages;
    uint64_t main_leaf_pages;
    uint64_t main_overflow_pages;
    uint64_t main_entries;
} FlatDblmStorageStats;

typedef struct FlatDblmEntry {
    uint32_t id;
    int global_index;
    unsigned index_cache; /* Per-handle autocommit catalog-cache policy. */
} FlatDblmEntry;

#if defined(_WIN32)
typedef uint32_t FlatDblmThreadId;
#elif defined(__EMSCRIPTEN__)
typedef uintptr_t FlatDblmThreadId;
#else
#include <pthread.h>
typedef pthread_t FlatDblmThreadId;
#endif

typedef struct FlatDblmTransaction {
    uint32_t id;
    int global_index;
    void *txn;
    uint64_t owner_task_id;
    FlatDblmThreadId owner_thread;
    int readonly;
    unsigned cursor_count;
    /* Index catalog snapshot cache: valid for this transaction's LMDB snapshot. */
    int index_defs_cached;
    size_t index_def_count;
    FlatDblmIndexDef *index_defs;
} FlatDblmTransaction;

typedef struct FlatDblmCursor {
    uint32_t id;
    int global_index;
    void *txn;
    void *cursor;
    uint32_t tx_id;
    uint64_t owner_task_id;
    FlatDblmThreadId owner_thread;
    int owns_txn;
} FlatDblmCursor;

typedef struct FlatDblmInvalidatedHandle {
    uint32_t id;
    unsigned kind; /* 1 transaction, 2 cursor */
    struct FlatDblmInvalidatedHandle *next;
} FlatDblmInvalidatedHandle;

typedef struct FlatDblmResizeState {
    uint64_t resize_id;
    uint64_t event_source_id;
    uint64_t old_map_size;
    uint64_t new_map_size;
    unsigned mode;
    char status[16];
    char err_msg[128];
    int active;
} FlatDblmResizeState;

typedef struct FlatDblmRuntime {
    FlatDblmEntry entries[FLAT_DBLM_MAX_HANDLES];
    FlatDblmTransaction transactions[FLAT_DBLM_MAX_TRANSACTIONS];
    FlatDblmCursor cursors[FLAT_DBLM_MAX_CURSORS];
    uint32_t next_cursor_id;
    uint32_t next_id;
    uint32_t next_tx_id;
    FlatDblmInvalidatedHandle *invalidated_handles;
    struct FlatDblmRuntime *registry_next;
    int registry_registered;
} FlatDblmRuntime;

void flat_dblm_runtime_init(FlatDblmRuntime *rt);
void flat_dblm_runtime_destroy(FlatDblmRuntime *rt);
int flat_dblm_open(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                   uint64_t query_max_candidates, uint64_t query_max_bytes,
                   uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                   uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_open_ex(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                      uint64_t query_max_candidates, uint64_t query_max_bytes,
                      uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                      unsigned key_tag_mode, unsigned numeric_key_index, uint32_t *out_id, char *err, size_t err_sz,
                      int *out_lmdb_code);
int flat_dblm_open_ex_cache_format(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                            uint64_t query_max_candidates, uint64_t query_max_bytes,
                            uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                            unsigned key_tag_mode, unsigned numeric_key_index, unsigned index_cache, unsigned json_format,
                            uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_open_ex_cache(FlatDblmRuntime *rt, const char *path, uint64_t map_size,
                            uint64_t query_max_candidates, uint64_t query_max_bytes,
                            uint64_t rebuild_journal_max_entries, uint64_t rebuild_journal_max_bytes,
                            unsigned key_tag_mode, unsigned numeric_key_index, unsigned index_cache,
                            uint32_t *out_id, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_query_limits(FlatDblmRuntime *rt, uint32_t id,
                           size_t *out_max_candidates, size_t *out_max_bytes);
int flat_dblm_json_format(FlatDblmRuntime *rt, uint32_t id, unsigned *out_format);
int flat_dblm_close(FlatDblmRuntime *rt, uint32_t id, char *err, size_t err_sz,
                    int *out_lmdb_code);
int flat_dblm_reset_begin(FlatDblmRuntime *rt, uint32_t id,
                          char *err, size_t err_sz);
void flat_dblm_reset_end(FlatDblmRuntime *rt, uint32_t id);
int flat_dblm_reset(FlatDblmRuntime *rt, uint32_t id,
                    char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_begin(FlatDblmRuntime *rt, uint32_t db_id, int readonly,
                    uint64_t task_id, uint32_t *out_tx_id, char *err, size_t err_sz,
                    int *out_lmdb_code);
int flat_dblm_commit(FlatDblmRuntime *rt, uint32_t tx_id, uint64_t task_id,
                     char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_abort(FlatDblmRuntime *rt, uint32_t tx_id, uint64_t task_id,
                    char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_cursor_open(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          uint32_t *out_cursor_id, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_cursor_close(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_cursor_move(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                          int operation, const void *key, size_t key_len, int *out_found,
                          char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_cursor_value(FlatDblmRuntime *rt, uint32_t cursor_id, uint64_t task_id,
                           int want_key, FlatValue *out, FlatStringPool *pool,
                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_set(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, const void *value, size_t value_len,
                  char *err, size_t err_sz, int *out_lmdb_code);
/* Format-1 only: store FLJ1 bytes; optional tree uses caller pools for index extract. */
int flat_dblm_set_flj1(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       const void *key, size_t key_len,
                       const void *journal_value, size_t journal_len,
                       const void *flj1, size_t flj1_len,
                       const FlatValue *tree_root, FlatStringPool *tree_pool,
                       FlatCollectionPool *tree_coll,
                       char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_get(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, FlatValue *out, FlatStringPool *pool,
                  int *out_found, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_get_view(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       const void *key, size_t key_len,
                       FlatDblmValueViewCallback callback, void *user,
                       int *out_found, char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_del(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, int *out_deleted,
                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_has(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                  const void *key, size_t key_len, int *out_found,
                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_sync(FlatDblmRuntime *rt, uint32_t id,
                   char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_storage_stats(FlatDblmRuntime *rt, uint32_t id,
                            FlatDblmStorageStats *out,
                            char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_stats(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           FlatDblmKeyTagStats *out,
                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_prune(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           FlatDblmKeyTagPruneResult *out,
                           char *err, size_t err_sz, int *out_lmdb_code);
/* Native DBLM invocation gate used to keep force-abort away from in-flight
 * native operations. The force mapGrow call itself is not entered here. */
int flat_dblm_native_enter(char *err, size_t err_sz);
int flat_dblm_event_source_id(FlatDblmRuntime *rt, uint32_t id, uint64_t *out_source_id,
                              char *err, size_t err_sz);
int flat_dblm_resize_begin(FlatDblmRuntime *rt, uint32_t id, unsigned mode,
                           uint64_t new_map_size, FlatDblmResizeState *out,
                           char *err, size_t err_sz);
int flat_dblm_resize_finish(FlatDblmRuntime *rt, uint32_t id, uint64_t resize_id,
                            int success, const char *err_msg,
                            FlatDblmResizeState *out, char *err, size_t err_sz);
int flat_dblm_resize_state(FlatDblmRuntime *rt, uint32_t id,
                           FlatDblmResizeState *out, char *err, size_t err_sz);
void flat_dblm_native_leave(void);

int flat_dblm_map_grow(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                       uint64_t new_map_size, unsigned mode, uint32_t timeout_ms,
                       char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_count(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id, uint64_t *out_count,
                    char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_define(FlatDblmRuntime *rt, uint32_t id,
                           const char *name, size_t name_len,
                           const char *path, size_t path_len, int unique,
                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_build(FlatDblmRuntime *rt, uint32_t id,
                          const char *name, size_t name_len,
                          char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild(FlatDblmRuntime *rt, uint32_t id,
                            const char *name, size_t name_len,
                            char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild_start(FlatDblmRuntime *rt, uint32_t id,
                                  const char *name, size_t name_len,
                                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild_step(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, uint32_t batch_size,
                                 FlatDblmIndexRebuildStatus *out,
                                 char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild_status(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                   const char *name, size_t name_len,
                                   FlatDblmIndexRebuildStatus *out,
                                   char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild_stop(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, int *out_stopped,
                                 char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_rebuild_drop(FlatDblmRuntime *rt, uint32_t id,
                                 const char *name, size_t name_len, int *out_dropped,
                                 char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_rebuild_start(FlatDblmRuntime *rt, uint32_t id,
                                   char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_rebuild_step(FlatDblmRuntime *rt, uint32_t id, uint32_t batch_size,
                                  FlatDblmIndexRebuildStatus *out,
                                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_rebuild_status(FlatDblmRuntime *rt, uint32_t id,
                                    FlatDblmIndexRebuildStatus *out,
                                    char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_numeric_index_build(FlatDblmRuntime *rt, uint32_t id,
                                  char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_numeric_index_build_step(FlatDblmRuntime *rt, uint32_t id, uint32_t batch_size,
                                       FlatDblmIndexRebuildStatus *out,
                                       char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_numeric_index_build_status(FlatDblmRuntime *rt, uint32_t id,
                                         FlatDblmIndexRebuildStatus *out,
                                         char *err, size_t err_sz, int *out_lmdb_code);
/* Read a READY Key Tags posting predicate from the caller's read snapshot.
 * Returns 0 when executed, 1 when Key Tags are not READY (safe scan fallback),
 * and -1 on a runtime/LMDB error. kind: 0=any field tag, 1=boolean true,
 * 2=integer comparison, 3=string equality; compare uses the KeyQuery enum. */
int flat_dblm_keytag_is_ready(FlatDblmRuntime *rt, uint32_t tx_id,
                              uint64_t task_id, int *out_ready,
                              char *err, size_t err_sz, int *out_lmdb_code);
#define FLAT_DBLM_NUMERIC_LOOKUP_DISABLED 0
#define FLAT_DBLM_NUMERIC_LOOKUP_NOT_FOUND 1
#define FLAT_DBLM_NUMERIC_LOOKUP_BUILDING 2
#define FLAT_DBLM_NUMERIC_LOOKUP_PAUSED 3
#define FLAT_DBLM_NUMERIC_LOOKUP_READY 4
int flat_dblm_numeric_keytag_index_state(FlatDblmRuntime *rt, uint32_t tx_id,
                                           uint64_t task_id, int *out_index_state,
                                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_numeric_keytag_lookup_range(FlatDblmRuntime *rt, uint32_t tx_id,
                                           uint64_t task_id, const char *field,
                                           int compare, int64_t lower, int64_t upper,
                                           FlatDblmIndexLookupCallback callback, void *user,
                                           uint64_t *out_count, int *out_index_state,
                                           char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_keytag_lookup_atom(FlatDblmRuntime *rt, uint32_t tx_id,
                                 uint64_t task_id, const char *field,
                                 int kind, int compare, int64_t integer_value,
                                 int64_t integer_upper, const char *string_value,
                                 FlatDblmIndexLookupCallback callback, void *user,
                                 uint64_t *out_count, char *err, size_t err_sz,
                                 int *out_lmdb_code);
int flat_dblm_index_drop(FlatDblmRuntime *rt, uint32_t id,
                         const char *name, size_t name_len, int *out_dropped,
                         char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_list(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                         FlatDblmIndexDef *out, size_t capacity, size_t *out_count,
                         char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_check(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          const char *name, size_t name_len, FlatDblmIndexCheck *out,
                          char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_estimate(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                             const char *name, size_t name_len,
                             const char *expected_path, size_t expected_path_len,
                             const void *index_key, size_t index_key_len,
                             uint64_t *out_count, char *err, size_t err_sz,
                             int *out_lmdb_code);
typedef struct FlatDblmKeyTagAtom {
    const char *field;
    int kind;                 /* 0 exists, 1 boolean true, 2 integer, 3 string */
    int compare;              /* 0 eq, 2 gt, 3 ge, 4 lt, 5 le, 6 inclusive between */
    int64_t integer_value;
    int64_t integer_upper;
    const char *string_value;
} FlatDblmKeyTagAtom;
typedef struct FlatDblmIndexScan {
    const char *name;
    size_t name_len;
    const char *path;
    size_t path_len;
    const void *index_key;
    size_t index_key_len;
} FlatDblmIndexScan;
/* Intersect two or more sorted equality-posting streams in one LMDB snapshot.
 * Returns primary records in bytewise primary-key order without materializing
 * any posting list. Working memory is proportional to scan_count. */
int flat_dblm_index_intersect_many(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                  const FlatDblmIndexScan *scans, size_t scan_count,
                                  FlatDblmIndexLookupCallback callback, void *user,
                                  uint64_t *out_count, uint64_t *out_cursor_reads,
                                  uint64_t *out_merge_steps, char *err, size_t err_sz,
                                  int *out_lmdb_code);
/* Extended form: when fetch_primary_values is zero, callbacks receive only
 * the matched primary key (value=NULL, value_len=0), avoiding an MDB_GET. */
int flat_dblm_index_intersect_many_ex(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                     const FlatDblmIndexScan *scans, size_t scan_count,
                                     int fetch_primary_values,
                                     FlatDblmIndexLookupCallback callback, void *user,
                                     uint64_t *out_count, uint64_t *out_cursor_reads,
                                     uint64_t *out_merge_steps, char *err, size_t err_sz,
                                     int *out_lmdb_code);
/* Stage956: merge all READY Key Tags posting streams matching one positive
 * typed atom, then probe each unique primary key against JSON equality indexes.
 * kind: 0=exists, 1=boolean true, 2=integer comparison/BETWEEN, 3=string equality.
 * compare uses FlatDblmKeyQueryCompare; value 6 denotes inclusive BETWEEN.
 * Returns 1 for unsupported/not-READY/over-budget/too many tag streams (safe fallback). */
int flat_dblm_keytag_intersect_indexes_atoms(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
        const FlatDblmKeyTagAtom *atoms, size_t atom_count,
        const FlatDblmIndexScan *scans, size_t scan_count,
        FlatDblmIndexLookupCallback callback, void *user, uint64_t *out_count,
        uint64_t *out_tag_reads, uint64_t *out_unique_candidates,
        uint64_t *out_index_probes, size_t max_candidates, size_t max_bytes,
        int *out_numeric_state, int *out_numeric_used, size_t *out_temporary_bytes,
        char *err, size_t err_sz, int *out_lmdb_code);
/* Stage975: for a single integer range/BETWEEN atom, a READY numeric B-tree
 * may drive the JSON cursor probes. Its value-ordered primary keys are sorted
 * and deduplicated under max_candidates/max_bytes before cursor membership
 * checks. Other atoms and unavailable numeric-index states retain dictionary
 * posting streams. Returns 1 for an unsupported or over-budget direct plan. */
int flat_dblm_keytag_intersect_indexes_atom(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                            const char *field, int kind, int compare,
                                            int64_t integer_value, int64_t integer_upper,
                                            const char *string_value,
                                            const FlatDblmIndexScan *scans, size_t scan_count,
                                            FlatDblmIndexLookupCallback callback, void *user,
                                            uint64_t *out_count, uint64_t *out_tag_reads,
                                            uint64_t *out_unique_candidates,
                                            uint64_t *out_index_probes, size_t max_candidates,
                                            size_t max_bytes, int *out_numeric_state,
                                            int *out_numeric_used, size_t *out_temporary_bytes,
                                            char *err, size_t err_sz, int *out_lmdb_code);
int flat_dblm_index_intersect2(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                               const FlatDblmIndexScan *left,
                               const FlatDblmIndexScan *right,
                               FlatDblmIndexLookupCallback callback, void *user,
                               uint64_t *out_count, char *err, size_t err_sz,
                               int *out_lmdb_code);
int flat_dblm_index_lookup(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                           const char *name, size_t name_len,
                           const char *expected_path, size_t expected_path_len,
                           const void *index_key, size_t index_key_len,
                           uint64_t limit, uint64_t offset,
                           FlatDblmIndexLookupCallback callback, void *user,
                           uint64_t *out_count, char *err, size_t err_sz,
                           int *out_lmdb_code);
int flat_dblm_index_lookup_prefix(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                  const char *name, size_t name_len,
                                  const void *prefix, size_t prefix_len,
                                  uint64_t limit, uint64_t offset,
                                  FlatDblmIndexLookupCallback callback, void *user,
                                  uint64_t *out_count, char *err, size_t err_sz,
                                  int *out_lmdb_code);
int flat_dblm_index_lookup_range(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                                 const char *name, size_t name_len,
                                 const void *start, size_t start_len,
                                 const void *end, size_t end_len,
                                 uint64_t limit, uint64_t offset,
                                 FlatDblmIndexLookupCallback callback, void *user,
                                 uint64_t *out_count, char *err, size_t err_sz,
                                 int *out_lmdb_code);
int flat_dblm_scan_delete(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                          FlatDblmSelectorKind selector_kind,
                          const void *start, size_t start_len,
                          const void *end, size_t end_len,
                          FlatDblmScanDeleteCallback callback, void *user,
                          uint64_t *out_deleted, char *err, size_t err_sz,
                          int *out_lmdb_code);
int flat_dblm_scan(FlatDblmRuntime *rt, uint32_t id, uint64_t task_id,
                   FlatDblmSelectorKind selector_kind,
                   const void *start, size_t start_len,
                   const void *end, size_t end_len,
                   FlatDblmScanCallback callback, void *user,
                   char *err, size_t err_sz, int *out_lmdb_code);

#endif
