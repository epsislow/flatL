#include "flat_dbmar_manager.h"
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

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


#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
/* mysql_use_result() is streaming: after abandoning a result, consume it and
 * every later result set before allowing another command on this connection. */
static void query_discard_current_result(MYSQL_RES *res) {
    if (!res) return;
    while (mysql_fetch_row(res) != NULL) { /* drain current result */ }
    mysql_free_result(res);
}

static void query_drain_remaining_results(MYSQL *mysql) {
    int next_rc;
    if (!mysql) return;
    while ((next_rc = mysql_next_result(mysql)) == 0) {
        MYSQL_RES *res = mysql_use_result(mysql);
        if (res) {
            while (mysql_fetch_row(res) != NULL) { /* drain */ }
            mysql_free_result(res);
        } else if (mysql_field_count(mysql) != 0) {
            /* Connector/C reported a result-set retrieval error. There is no
             * safe further result to consume in this state. */
            break;
        }
    }
}
#endif

static int query_append(char *out, size_t cap, size_t *used, const char *p, size_t n) {
    if (*used > cap || n > cap - *used - 1) return -1;
    memcpy(out + *used, p, n); *used += n; out[*used] = '\0'; return 0;
}
static int query_json_string(char *out, size_t cap, size_t *used, const char *p, size_t n) {
    size_t i; if (query_append(out, cap, used, "\"", 1) != 0) return -1;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)p[i]; char esc[7]; size_t en = 0;
        if (c == '"' || c == '\\') { esc[0] = '\\'; esc[1] = (char)c; en = 2; }
        else if (c == '\n') { esc[0] = '\\'; esc[1] = 'n'; en = 2; }
        else if (c == '\r') { esc[0] = '\\'; esc[1] = 'r'; en = 2; }
        else if (c == '\t') { esc[0] = '\\'; esc[1] = 't'; en = 2; }
        else if (c < 0x20) { int k = snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c); en = k > 0 ? (size_t)k : 0; }
        else { esc[0] = (char)c; en = 1; }
        if (!en || query_append(out, cap, used, esc, en) != 0) return -1;
    }
    return query_append(out, cap, used, "\"", 1);
}

int flat_dbmar_manager_query_json(FlatDbmarManager *manager, uint64_t id, const char *sql,
                                  unsigned int max_rows, char *out, size_t out_sz,
                                  char *err, unsigned long err_sz) {
#if defined(FLAT_WITH_DBMAR) && FLAT_WITH_DBMAR
    unsigned int slot; size_t used = 0; int first_result = 1, next_rc = 0; MYSQL *mysql; unsigned int ri;
    if (!manager || !manager->initialized || !sql || !*sql || !out || out_sz < 128 || max_rows < 1 || max_rows > 1000) {
        manager_error(err, err_sz, "dbmar.query.invalid-argument"); return -1;
    }
    if (pthread_mutex_lock(&manager->mutex) != 0) { manager_error(err, err_sz, "dbmar.manager-lock"); return -1; }
    if (manager_find_slot(manager, id, &slot) != 0) { manager_error(err, err_sz, "dbmar.invalid-handle"); pthread_mutex_unlock(&manager->mutex); return -1; }
    mysql = NULL;
    for (ri = 0; ri < FLAT_DBMAR_MAX_CONNECTIONS; ++ri) if (manager->runtime.entries[ri].id == manager->slots[slot].runtime_id) { mysql = manager->runtime.entries[ri].mysql; break; }
    if (!mysql) { manager_error(err, err_sz, "dbmar.invalid-handle"); pthread_mutex_unlock(&manager->mutex); return -1; }
    out[0] = '\0';
    if (mysql_real_query(mysql, sql, (unsigned long)strlen(sql)) != 0) {
        manager_error(err, err_sz, mysql_error(mysql)); pthread_mutex_unlock(&manager->mutex); return -1;
    }
    if (query_append(out, out_sz, &used, "{\"ok\":true,\"results\":[", strlen("{\"ok\":true,\"results\":[")) != 0) goto too_large;
    do {
        MYSQL_RES *res = mysql_use_result(mysql);
        if (!first_result && query_append(out, out_sz, &used, ",", 1) != 0) { if (res) query_discard_current_result(res); goto too_large; }
        first_result = 0;
        if (res) {
            MYSQL_FIELD *fields = mysql_fetch_fields(res); unsigned int nf = mysql_num_fields(res), i, rows = 0; uint64_t total = 0;
            if (query_append(out, out_sz, &used, "{\"columns\":[", 12) != 0) { query_discard_current_result(res); goto too_large; }
            for (i = 0; i < nf; ++i) { if (i && query_append(out,out_sz,&used,",",1)!=0) { query_discard_current_result(res); goto too_large; }
                if (query_json_string(out,out_sz,&used,fields[i].name,fields[i].name_length)!=0) { query_discard_current_result(res); goto too_large; } }
            if (query_append(out,out_sz,&used,"],\"rows\":[",strlen("],\"rows\":["))!=0) { query_discard_current_result(res); goto too_large; }
            for (;;) { MYSQL_ROW row = mysql_fetch_row(res); unsigned long *lens; if (!row) break; ++total; if (rows >= max_rows) continue;
                lens = mysql_fetch_lengths(res); if (rows && query_append(out,out_sz,&used,",",1)!=0) { query_discard_current_result(res); goto too_large; }
                if (query_append(out,out_sz,&used,"[",1)!=0) { query_discard_current_result(res); goto too_large; }
                for (i=0;i<nf;++i) { if (i && query_append(out,out_sz,&used,",",1)!=0) { query_discard_current_result(res); goto too_large; }
                    if (!row[i]) { if (query_append(out,out_sz,&used,"null",4)!=0) { query_discard_current_result(res); goto too_large; } }
                    else if (query_json_string(out,out_sz,&used,row[i],lens[i])!=0) { query_discard_current_result(res); goto too_large; } }
                if (query_append(out,out_sz,&used,"]",1)!=0) { query_discard_current_result(res); goto too_large; } ++rows;
            }
            if (mysql_errno(mysql) != 0) { manager_error(err, err_sz, mysql_error(mysql)); query_discard_current_result(res); query_drain_remaining_results(mysql); pthread_mutex_unlock(&manager->mutex); return -1; }
            { char tail[160]; int n = snprintf(tail,sizeof(tail),"],\"rowCount\":%" PRIu64 ",\"truncated\":%s}",total,total>rows?"true":"false");
              if (n<0 || query_append(out,out_sz,&used,tail,(size_t)n)!=0) { query_discard_current_result(res); goto too_large; } }
            query_discard_current_result(res);
        } else {
            char item[192]; int n;
            if (mysql_field_count(mysql) != 0) {
                manager_error(err, err_sz, mysql_error(mysql));
                query_drain_remaining_results(mysql);
                pthread_mutex_unlock(&manager->mutex);
                return -1;
            }
            {
                my_ulonglong affected = mysql_affected_rows(mysql);
                uint64_t affected_rows = affected == (my_ulonglong)-1 ? 0 : (uint64_t)affected;
                n = snprintf(item,sizeof(item),"{\"columns\":[],\"rows\":[],\"rowCount\":0,\"affectedRows\":%" PRIu64 ",\"lastInsertId\":%" PRIu64 "}", affected_rows,(uint64_t)mysql_insert_id(mysql));
            }
            if (n<0 || query_append(out,out_sz,&used,item,(size_t)n)!=0) goto too_large;
        }
        next_rc = mysql_next_result(mysql);
        if (next_rc > 0) { manager_error(err,err_sz,mysql_error(mysql)); pthread_mutex_unlock(&manager->mutex); return -1; }
    } while (next_rc == 0);
    if (query_append(out,out_sz,&used,"]}",2)!=0) goto too_large;
    pthread_mutex_unlock(&manager->mutex); return 0;
too_large:
    /* The current MYSQL_RES (if any) was freed at each failure site. Drain
     * later statements too, otherwise the next query sees unread protocol data. */
    query_drain_remaining_results(mysql);
    manager_error(err,err_sz,"dbmar.query.response-too-large"); pthread_mutex_unlock(&manager->mutex); return -1;
#else
    (void)manager;(void)id;(void)sql;(void)max_rows;(void)out;(void)out_sz; manager_error(err,err_sz,"dbmar.disabled"); return -1;
#endif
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
