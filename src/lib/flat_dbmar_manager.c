#include "flat_dbmar_manager.h"
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

static void manager_error(char *err, unsigned long err_sz, const char *message) {
    if (err && err_sz) {
        snprintf(err, err_sz, "%s", message);
    }
}

static atomic_uint_fast32_t g_manager_token = ATOMIC_VAR_INIT(1);

static uint64_t manager_make_id(const FlatDbmarManager *manager, unsigned int slot,
                                uint64_t generation) {
    return ((uint64_t)manager->manager_token << 40) |
           ((generation & UINT64_C(0xffffffff)) << FLAT_DBMAR_MANAGER_ID_SLOT_BITS) |
           (uint64_t)(slot + 1u);
}

static int manager_decode_id(const FlatDbmarManager *manager, uint64_t id,
                             unsigned int *slot, uint64_t *generation) {
    uint64_t low = id & FLAT_DBMAR_MANAGER_ID_SLOT_MASK;
    uint64_t token = id >> 40;
    uint64_t gen = (id >> FLAT_DBMAR_MANAGER_ID_SLOT_BITS) & UINT64_C(0xffffffff);
    if (!id || token != manager->manager_token || low == 0 ||
        low > 255u || gen == 0) {
        return -1;
    }
    *slot = (unsigned int)(low - 1u);
    *generation = gen;
    return 0;
}

static void manager_retire_statement(FlatDbmarManagerStatementSlot *slot);

static int manager_find_slot(FlatDbmarManager *manager, uint64_t id,
                             unsigned int *slot_out) {
    unsigned int slot;
    uint64_t generation;
    if (manager_decode_id(manager, id, &slot, &generation) != 0 ||
        slot >= FLAT_DBMAR_MAX_CONNECTIONS || !manager->slots[slot].active ||
        manager->slots[slot].generation != generation) {
        return -1;
    }
    *slot_out = slot;
    return 0;
}

int flat_dbmar_manager_init(FlatDbmarManager *manager) {
    unsigned int i;
    int rc;
    if (!manager) {
        return -1;
    }
    memset(manager, 0, sizeof(*manager));
    rc = pthread_mutex_init(&manager->mutex, NULL);
    if (rc != 0) {
        return -1;
    }
    {
        uint_fast32_t token = atomic_fetch_add_explicit(&g_manager_token, 1, memory_order_relaxed);
        if (token == 0 || token > UINT32_C(0x00ffffff)) {
            (void)pthread_mutex_destroy(&manager->mutex);
            return -1;
        }
        manager->manager_token = (uint32_t)token;
    }
    flat_dbmar_runtime_init(&manager->runtime);
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) manager->slots[i].generation = 1;
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) manager->statement_slots[i].generation = 1;
    manager->initialized = 1;
    return 0;
}

void flat_dbmar_manager_destroy(FlatDbmarManager *manager) {
    if (!manager || !manager->initialized) {
        return;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        return;
    }
    flat_dbmar_runtime_destroy(&manager->runtime);
    memset(manager->slots, 0, sizeof(manager->slots));
    manager->initialized = 0;
    (void)pthread_mutex_unlock(&manager->mutex);
    (void)pthread_mutex_destroy(&manager->mutex);
}

int flat_dbmar_manager_open(FlatDbmarManager *manager, const char *dsn,
                            uint64_t *out_id, char *err, unsigned long err_sz) {
    unsigned int i;
    uint32_t runtime_id = 0;
    if (!manager || !manager->initialized || !dsn || !out_id) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        if (!manager->slots[i].active && !manager->slots[i].retired) {
            break;
        }
    }
    if (i == FLAT_DBMAR_MAX_CONNECTIONS) {
        manager_error(err, err_sz, "dbmar.connection-limit");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    if (flat_dbmar_open(&manager->runtime, dsn, &runtime_id, err, err_sz) != 0) {
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    manager->slots[i].runtime_id = runtime_id;
    manager->slots[i].active = 1;
    *out_id = manager_make_id(manager, i, manager->slots[i].generation);
    (void)pthread_mutex_unlock(&manager->mutex);
    return 0;
}

int flat_dbmar_manager_close(FlatDbmarManager *manager, uint64_t id,
                             char *err, unsigned long err_sz) {
    unsigned int slot;
    int rc;
    if (!manager || !manager->initialized) {
        manager_error(err, err_sz, "dbmar.invalid-manager");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    if (manager_find_slot(manager, id, &slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-handle");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    rc = flat_dbmar_close(&manager->runtime, manager->slots[slot].runtime_id, err, err_sz);
    if (rc == 0) {
        unsigned int i;
        for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
            if (manager->statement_slots[i].active &&
                manager->statement_slots[i].connection_id == id) {
                manager_retire_statement(&manager->statement_slots[i]);
            }
        }
        manager->slots[slot].active = 0;
        manager->slots[slot].runtime_id = 0;
        if (manager->slots[slot].generation == FLAT_DBMAR_MANAGER_GENERATION_MAX) {
            /* Never wrap a generation: stale external IDs must stay stale. */
            manager->slots[slot].retired = 1;
        } else {
            manager->slots[slot].generation++;
        }
    }
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

int flat_dbmar_manager_close_all(FlatDbmarManager *manager, unsigned int *out_closed,
                                 char *err, unsigned long err_sz) {
    unsigned int i, closed = 0;
    int failed = 0;
    if (!manager || !manager->initialized || !out_closed) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    *out_closed = 0;
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    /* Hold the manager mutex for the whole sweep: no open or statement call
       can interleave and survive the administrative close-all operation. */
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        FlatDbmarManagerSlot *slot = &manager->slots[i];
        uint64_t id;
        unsigned int j;
        char local_err[256] = {0};
        if (!slot->active) continue;
        id = manager_make_id(manager, i, slot->generation);
        if (flat_dbmar_close(&manager->runtime, slot->runtime_id, local_err, sizeof(local_err)) != 0) {
            failed = 1;
            if (err && err_sz && !*err) manager_error(err, err_sz, local_err[0] ? local_err : "dbmar.close-failed");
            continue;
        }
        for (j = 0; j < FLAT_DBMAR_MAX_STATEMENTS; ++j) {
            if (manager->statement_slots[j].active && manager->statement_slots[j].connection_id == id)
                manager_retire_statement(&manager->statement_slots[j]);
        }
        slot->active = 0;
        slot->runtime_id = 0;
        if (slot->generation == FLAT_DBMAR_MANAGER_GENERATION_MAX) slot->retired = 1;
        else slot->generation++;
        ++closed;
    }
    *out_closed = closed;
    (void)pthread_mutex_unlock(&manager->mutex);
    return failed ? -1 : 0;
}

int flat_dbmar_manager_exec(FlatDbmarManager *manager, uint64_t id, const char *sql,
                            char *err, unsigned long err_sz) {
    unsigned int slot;
    int rc;
    if (!manager || !manager->initialized || !sql) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    if (manager_find_slot(manager, id, &slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-handle");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    rc = flat_dbmar_exec(&manager->runtime, manager->slots[slot].runtime_id,
                         sql, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

static uint64_t manager_make_statement_id(const FlatDbmarManager *manager,
                                          unsigned int slot, uint64_t generation) {
    return manager_make_id(manager, slot, generation);
}

static int manager_find_statement(FlatDbmarManager *manager, uint64_t id,
                                  unsigned int *slot_out) {
    unsigned int slot;
    uint64_t generation;
    if (manager_decode_id(manager, id, &slot, &generation) != 0 ||
        slot >= FLAT_DBMAR_MAX_STATEMENTS) return -1;
    if (!manager->statement_slots[slot].active ||
        manager->statement_slots[slot].generation != generation) return -1;
    *slot_out = slot;
    return 0;
}

static void manager_retire_statement(FlatDbmarManagerStatementSlot *slot) {
    slot->active = 0;
    slot->runtime_id = 0;
    slot->connection_id = 0;
    if (slot->generation == FLAT_DBMAR_MANAGER_GENERATION_MAX) slot->retired = 1;
    else slot->generation++;
}

int flat_dbmar_manager_prepare(FlatDbmarManager *manager, uint64_t connection_id,
                               const char *sql, uint64_t *out_statement_id,
                               char *err, unsigned long err_sz) {
    unsigned int connection_slot, i;
    uint32_t runtime_statement_id = 0;
    int rc;
    if (!manager || !manager->initialized || !sql || !out_statement_id) {
        manager_error(err, err_sz, "dbmar.invalid-argument"); return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock"); return -1;
    }
    if (manager_find_slot(manager, connection_id, &connection_slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-handle");
        (void)pthread_mutex_unlock(&manager->mutex); return -1;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i)
        if (!manager->statement_slots[i].active && !manager->statement_slots[i].retired) break;
    if (i == FLAT_DBMAR_MAX_STATEMENTS) {
        manager_error(err, err_sz, "dbmar.statement-limit");
        (void)pthread_mutex_unlock(&manager->mutex); return -1;
    }
    rc = flat_dbmar_prepare(&manager->runtime, manager->slots[connection_slot].runtime_id,
                            sql, &runtime_statement_id, err, err_sz);
    if (rc == 0) {
        FlatDbmarManagerStatementSlot *slot = &manager->statement_slots[i];
        slot->runtime_id = runtime_statement_id;
        slot->connection_id = connection_id;
        slot->active = 1;
        *out_statement_id = manager_make_statement_id(manager, i, slot->generation);
    }
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

#define DBMAR_MANAGER_STMT_CALL(name, args) \
int name args

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_bind,
 (FlatDbmarManager *manager, uint64_t statement_id, int index, const FlatValue *value,
  const FlatStringPool *pool, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized) { manager_error(err, err_sz, "dbmar.invalid-manager"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_bind(&manager->runtime, manager->statement_slots[slot].runtime_id, index, value, pool, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_step,
 (FlatDbmarManager *manager, uint64_t statement_id, int *has_row, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized || !has_row) { manager_error(err, err_sz, "dbmar.invalid-argument"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_step(&manager->runtime, manager->statement_slots[slot].runtime_id, has_row, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_column,
 (FlatDbmarManager *manager, uint64_t statement_id, int index, FlatValue *out,
  FlatStringPool *pool, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized || !out || !pool) { manager_error(err, err_sz, "dbmar.invalid-argument"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_column(&manager->runtime, manager->statement_slots[slot].runtime_id, index, out, pool, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_finalize,
 (FlatDbmarManager *manager, uint64_t statement_id, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized) { manager_error(err, err_sz, "dbmar.invalid-manager"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_finalize(&manager->runtime, manager->statement_slots[slot].runtime_id, err, err_sz);
    if (rc == 0) manager_retire_statement(&manager->statement_slots[slot]);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_column_count,
 (FlatDbmarManager *manager, uint64_t statement_id, int *out_count, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized || !out_count) { manager_error(err, err_sz, "dbmar.invalid-argument"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_column_count(&manager->runtime, manager->statement_slots[slot].runtime_id, out_count, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

DBMAR_MANAGER_STMT_CALL(flat_dbmar_manager_column_name,
 (FlatDbmarManager *manager, uint64_t statement_id, int index, FlatValue *out,
  FlatStringPool *pool, char *err, unsigned long err_sz)) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized || !out || !pool) { manager_error(err, err_sz, "dbmar.invalid-argument"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_statement(manager, statement_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-statement"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    rc = flat_dbmar_column_name(&manager->runtime, manager->statement_slots[slot].runtime_id, index, out, pool, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

int flat_dbmar_manager_column_names(FlatDbmarManager *manager, uint64_t statement_id,
                                    FlatCollectionPool *coll, FlatStringPool *pool,
                                    FlatValue *out, char *err, unsigned long err_sz) {
    unsigned int slot;
    int rc;
    if (!manager || !manager->initialized || !coll || !pool || !out) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    if (manager_find_statement(manager, statement_id, &slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-statement");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    rc = flat_dbmar_column_names(&manager->runtime,
                                 manager->statement_slots[slot].runtime_id,
                                 coll, pool, out, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

int flat_dbmar_manager_row(FlatDbmarManager *manager, uint64_t statement_id,
                           FlatCollectionPool *coll, FlatStringPool *pool,
                           FlatValue *out, char *err, unsigned long err_sz) {
    unsigned int slot;
    int rc;
    if (!manager || !manager->initialized || !coll || !pool || !out) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    if (manager_find_statement(manager, statement_id, &slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-statement");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    rc = flat_dbmar_row(&manager->runtime,
                        manager->statement_slots[slot].runtime_id,
                        coll, pool, out, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

int flat_dbmar_manager_row_obj(FlatDbmarManager *manager, uint64_t statement_id,
                               FlatCollectionPool *coll, FlatStringPool *pool,
                               FlatValue *out, char *err, unsigned long err_sz) {
    unsigned int slot;
    int rc;
    if (!manager || !manager->initialized || !coll || !pool || !out) {
        manager_error(err, err_sz, "dbmar.invalid-argument");
        return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) {
        manager_error(err, err_sz, "dbmar.manager-lock");
        return -1;
    }
    if (manager_find_statement(manager, statement_id, &slot) != 0) {
        manager_error(err, err_sz, "dbmar.invalid-statement");
        (void)pthread_mutex_unlock(&manager->mutex);
        return -1;
    }
    rc = flat_dbmar_row_obj(&manager->runtime,
                            manager->statement_slots[slot].runtime_id,
                            coll, pool, out, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex);
    return rc;
}

static int manager_connection_call(FlatDbmarManager *manager, uint64_t connection_id,
                                   unsigned long long *out, int last_insert,
                                   char *err, unsigned long err_sz) {
    unsigned int slot; int rc;
    if (!manager || !manager->initialized || !out) { manager_error(err, err_sz, "dbmar.invalid-argument"); return -1; }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_slot(manager, connection_id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-handle"); (void)pthread_mutex_unlock(&manager->mutex); return -1; }
    if (last_insert) rc = flat_dbmar_last_insert_id(&manager->runtime, manager->slots[slot].runtime_id, out, err, err_sz);
    else rc = flat_dbmar_affected_rows(&manager->runtime, manager->slots[slot].runtime_id, out, err, err_sz);
    (void)pthread_mutex_unlock(&manager->mutex); return rc;
}

int flat_dbmar_manager_affected_rows(FlatDbmarManager *manager, uint64_t connection_id,
                                     unsigned long long *out_rows, char *err, unsigned long err_sz) {
    return manager_connection_call(manager, connection_id, out_rows, 0, err, err_sz);
}
int flat_dbmar_manager_last_insert_id(FlatDbmarManager *manager, uint64_t connection_id,
                                      unsigned long long *out_id, char *err, unsigned long err_sz) {
    return manager_connection_call(manager, connection_id, out_id, 1, err, err_sz);
}
