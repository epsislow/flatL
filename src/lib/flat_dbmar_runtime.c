#include "flat_dbmar_runtime.h"
#include "flat_number.h"
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_once_t flat_dbmar_lib_once = PTHREAD_ONCE_INIT;

typedef struct FlatDbmarStmtBindState {
    MYSQL_BIND binds[FLAT_DBMAR_MAX_PARAMS];
    int64_t i64[FLAT_DBMAR_MAX_PARAMS];
    uint64_t u64[FLAT_DBMAR_MAX_PARAMS];
    double dbl[FLAT_DBMAR_MAX_PARAMS];
    char *str[FLAT_DBMAR_MAX_PARAMS];
    my_bool is_null[FLAT_DBMAR_MAX_PARAMS];
    unsigned long str_len[FLAT_DBMAR_MAX_PARAMS];
} FlatDbmarStmtBindState;


static void flat_dbmar_lib_init_fn(void) {
    (void)mysql_library_init(0, NULL, NULL);
}

void flat_dbmar_library_init(void) {
    (void)pthread_once(&flat_dbmar_lib_once, flat_dbmar_lib_init_fn);
}

static void flat_dbmar_bind_state_clear(FlatDbmarStmtBindState *bs) {
    int i;
    if (!bs) {
        return;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_PARAMS; ++i) {
        free(bs->str[i]);
        bs->str[i] = NULL;
    }
    memset(bs, 0, sizeof(*bs));
}

static int flat_dbmar_dsn_valid(const char *dsn) {
    if (!dsn || !dsn[0]) {
        return 0;
    }
    if (strncmp(dsn, "mariadb://", 10) == 0 || strncmp(dsn, "mysql://", 8) == 0) {
        return 1;
    }
    return 0;
}

static void flat_dbmar_clear_stmt_entry(FlatDbmarRuntime *rt, int idx) {
    FlatDbmarStatementEntry *e;
    if (!rt || idx < 0 || idx >= FLAT_DBMAR_MAX_STATEMENTS) {
        return;
    }
    e = &rt->statements[idx];
    flat_dbmar_bind_state_clear((FlatDbmarStmtBindState *)e->bind_state);
    free(e->bind_state);
    e->bind_state = NULL;
    if (e->meta) {
        mysql_free_result(e->meta);
    }
    if (e->stmt) {
        mysql_stmt_close(e->stmt);
    }
    memset(e, 0, sizeof(*e));
    e->slot_index = idx;
}

void flat_dbmar_runtime_init(FlatDbmarRuntime *rt) {
    int i;
    if (!rt) {
        return;
    }
    memset(rt, 0, sizeof(*rt));
    rt->next_id = 1;
    rt->next_statement_id = 1;
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
        rt->statements[i].slot_index = i;
    }
}

void flat_dbmar_runtime_destroy(FlatDbmarRuntime *rt) {
    int i;
    if (!rt) {
        return;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
        if (rt->statements[i].stmt) {
            flat_dbmar_clear_stmt_entry(rt, i);
        }
    }
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        if (rt->entries[i].mysql) {
            mysql_close(rt->entries[i].mysql);
            rt->entries[i].mysql = NULL;
            rt->entries[i].id = 0;
        }
    }
}

/*
 * Runtime handles are monotonically allocated, but wrap-around must never
 * make a still-live handle refer to a different object.  The bounded scan is
 * cheap because each runtime has a small, fixed number of slots.
 */
static uint32_t flat_dbmar_alloc_db_id(FlatDbmarRuntime *rt) {
    uint32_t candidate;
    int attempt;
    if (!rt) {
        return 0;
    }
    candidate = rt->next_id ? rt->next_id : 1;
    for (attempt = 0; attempt <= FLAT_DBMAR_MAX_CONNECTIONS; ++attempt) {
        int i;
        int used = 0;
        for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
            if (rt->entries[i].mysql && rt->entries[i].id == candidate) {
                used = 1;
                break;
            }
        }
        if (!used) {
            rt->next_id = candidate + 1;
            if (!rt->next_id) {
                rt->next_id = 1;
            }
            return candidate;
        }
        ++candidate;
        if (!candidate) {
            candidate = 1;
        }
    }
    return 0;
}

static uint32_t flat_dbmar_alloc_statement_id(FlatDbmarRuntime *rt) {
    uint32_t candidate;
    int attempt;
    if (!rt) {
        return 0;
    }
    candidate = rt->next_statement_id ? rt->next_statement_id : 1;
    for (attempt = 0; attempt <= FLAT_DBMAR_MAX_STATEMENTS; ++attempt) {
        int i;
        int used = 0;
        for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
            if (rt->statements[i].stmt && rt->statements[i].id == candidate) {
                used = 1;
                break;
            }
        }
        if (!used) {
            rt->next_statement_id = candidate + 1;
            if (!rt->next_statement_id) {
                rt->next_statement_id = 1;
            }
            return candidate;
        }
        ++candidate;
        if (!candidate) {
            candidate = 1;
        }
    }
    return 0;
}

static FlatDbmarEntry *flat_dbmar_find_db(FlatDbmarRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !id) {
        return NULL;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        if (rt->entries[i].id == id && rt->entries[i].mysql) {
            return &rt->entries[i];
        }
    }
    return NULL;
}

static FlatDbmarStatementEntry *flat_dbmar_find_stmt(FlatDbmarRuntime *rt, uint32_t id) {
    int i;
    if (!rt || !id) {
        return NULL;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
        if (rt->statements[i].id == id && rt->statements[i].stmt) {
            return &rt->statements[i];
        }
    }
    return NULL;
}

static MYSQL *flat_dbmar_mysql_for_stmt(FlatDbmarRuntime *rt, FlatDbmarStatementEntry *e) {
    FlatDbmarEntry *db;
    if (!rt || !e) {
        return NULL;
    }
    db = flat_dbmar_find_db(rt, e->db_id);
    return db ? db->mysql : NULL;
}

static void flat_dbmar_store_conn_error(FlatDbmarRuntime *rt, MYSQL *mysql) {
    if (!rt || !mysql) {
        return;
    }
    rt->last_error_valid = 1;
    rt->last_error_code = mysql_errno(mysql);
    snprintf(rt->last_error_message, sizeof(rt->last_error_message), "%s", mysql_error(mysql));
}

typedef struct FlatDbmarDsnParts {
    char host[256];
    char user[128];
    char passwd[128];
    char db[128];
    unsigned int port;
    char charset[32];
    my_bool ssl_enforce;
    my_bool ssl_verify;
    char ssl_ca[512];
    char ssl_cert[512];
    char ssl_key[512];
} FlatDbmarDsnParts;

static int flat_dbmar_char_ieq(char a, char b) {
    if (a >= 'A' && a <= 'Z') {
        a = (char)(a + ('a' - 'A'));
    }
    if (b >= 'A' && b <= 'Z') {
        b = (char)(b + ('a' - 'A'));
    }
    return a == b;
}

static int flat_dbmar_key_match(const char *key, size_t key_len, const char *name) {
    size_t n = strlen(name);
    if (key_len != n) {
        return 0;
    }
    while (n--) {
        char k = key[n];
        char c = name[n];
        if (k == '_') {
            k = '-';
        }
        if (!flat_dbmar_char_ieq(k, c)) {
            return 0;
        }
    }
    return 1;
}

static int flat_dbmar_truthy(const char *v, size_t n) {
    if (n == 4 && flat_dbmar_key_match(v, 4, "true")) {
        return 1;
    }
    if (n == 3 && flat_dbmar_key_match(v, 3, "yes")) {
        return 1;
    }
    if (n == 2 && flat_dbmar_key_match(v, 2, "on")) {
        return 1;
    }
    return n == 1 && v[0] == '1';
}

static const char *flat_dbmar_dsn_query(const char *dsn) {
    const char *p;
    if (strncmp(dsn, "mariadb://", 10) == 0) {
        p = dsn + 10;
    } else if (strncmp(dsn, "mysql://", 8) == 0) {
        p = dsn + 8;
    } else {
        return NULL;
    }
    p = strchr(p, '?');
    return p ? p + 1 : NULL;
}

static void flat_dbmar_parse_dsn_query(const char *dsn, FlatDbmarDsnParts *out) {
    const char *query;
    const char *seg;
    const char *amp;
    if (!dsn || !out) {
        return;
    }
    snprintf(out->charset, sizeof(out->charset), "utf8mb4");
    query = flat_dbmar_dsn_query(dsn);
    if (!query || !query[0]) {
        return;
    }
    seg = query;
    while (seg && seg[0]) {
        const char *eq = strchr(seg, '=');
        amp = strchr(seg, '&');
        if (eq && (!amp || eq < amp)) {
            const char *key = seg;
            size_t key_len = (size_t)(eq - key);
            const char *val = eq + 1;
            size_t val_len = amp ? (size_t)(amp - val) : strlen(val);
            if (flat_dbmar_key_match(key, key_len, "ssl") || flat_dbmar_key_match(key, key_len, "tls")) {
                if (flat_dbmar_truthy(val, val_len)) {
                    out->ssl_enforce = 1;
                } else {
                    out->ssl_enforce = 0;
                }
            } else if (flat_dbmar_key_match(key, key_len, "ssl-verify")) {
                out->ssl_verify = flat_dbmar_truthy(val, val_len) ? 1 : 0;
            } else if (flat_dbmar_key_match(key, key_len, "ssl-ca")) {
                if (val_len > 0 && val_len < sizeof(out->ssl_ca)) {
                    memcpy(out->ssl_ca, val, val_len);
                    out->ssl_ca[val_len] = 0;
                }
            } else if (flat_dbmar_key_match(key, key_len, "ssl-cert")) {
                if (val_len > 0 && val_len < sizeof(out->ssl_cert)) {
                    memcpy(out->ssl_cert, val, val_len);
                    out->ssl_cert[val_len] = 0;
                }
            } else if (flat_dbmar_key_match(key, key_len, "ssl-key")) {
                if (val_len > 0 && val_len < sizeof(out->ssl_key)) {
                    memcpy(out->ssl_key, val, val_len);
                    out->ssl_key[val_len] = 0;
                }
            } else if (flat_dbmar_key_match(key, key_len, "charset")) {
                if (val_len > 0 && val_len < sizeof(out->charset)) {
                    memcpy(out->charset, val, val_len);
                    out->charset[val_len] = 0;
                }
            }
            seg = amp ? amp + 1 : NULL;
        } else {
            seg = amp ? amp + 1 : NULL;
        }
    }
}

static int flat_dbmar_parse_dsn(const char *dsn, FlatDbmarDsnParts *out) {
    const char *p;
    const char *slash;
    const char *qmark;
    const char *at;
    const char *q;
    const char *host_start;
    const char *host_end;
    const char *colon;
    size_t n;
    if (!dsn || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->port = 3306;
    if (strncmp(dsn, "mariadb://", 10) == 0) {
        p = dsn + 10;
    } else if (strncmp(dsn, "mysql://", 8) == 0) {
        p = dsn + 8;
    } else {
        return -1;
    }
    slash = strchr(p, '/');
    at = NULL;
    for (q = p; slash && q < slash; ++q) {
        if (*q == '@') {
            at = q;
        }
    }
    if (at) {
        const char *colon = strchr(p, ':');
        if (!colon || colon > at) {
            n = (size_t)(at - p);
            if (n == 0 || n >= sizeof(out->user)) {
                return -1;
            }
            memcpy(out->user, p, n);
            out->user[n] = 0;
            out->passwd[0] = 0;
        } else {
            n = (size_t)(colon - p);
            if (n == 0 || n >= sizeof(out->user)) {
                return -1;
            }
            memcpy(out->user, p, n);
            out->user[n] = 0;
            n = (size_t)(at - (colon + 1));
            if (n >= sizeof(out->passwd)) {
                return -1;
            }
            memcpy(out->passwd, colon + 1, n);
            out->passwd[n] = 0;
        }
        host_start = at + 1;
    } else {
        host_start = p;
    }
    if (!slash || slash == host_start) {
        return -1;
    }
    host_end = slash;
    qmark = strchr(host_start, '?');
    if (qmark && qmark < host_end) {
        host_end = qmark;
    }
    colon = strchr(host_start, ':');
    if (colon && colon < host_end) {
        n = (size_t)(colon - host_start);
        if (n == 0 || n >= sizeof(out->host)) {
            return -1;
        }
        memcpy(out->host, host_start, n);
        out->host[n] = 0;
        {
            char portbuf[16];
            n = (size_t)(host_end - (colon + 1));
            if (n == 0 || n >= sizeof(portbuf)) {
                return -1;
            }
            memcpy(portbuf, colon + 1, n);
            portbuf[n] = 0;
            out->port = (unsigned int)strtoul(portbuf, NULL, 10);
            if (out->port == 0) {
                return -1;
            }
        }
    } else {
        n = (size_t)(host_end - host_start);
        if (n == 0 || n >= sizeof(out->host)) {
            return -1;
        }
        memcpy(out->host, host_start, n);
        out->host[n] = 0;
    }
    p = slash + 1;
    qmark = strchr(p, '?');
    n = qmark ? (size_t)(qmark - p) : strlen(p);
    if (n == 0 || n >= sizeof(out->db)) {
        return -1;
    }
    memcpy(out->db, p, n);
    out->db[n] = 0;
    flat_dbmar_parse_dsn_query(dsn, out);
    return 0;
}

static void flat_dbmar_store_stmt_error(FlatDbmarRuntime *rt, MYSQL_STMT *stmt, MYSQL *mysql) {
    const char *msg;
    unsigned int code;
    if (!rt) {
        return;
    }
    rt->last_error_valid = 1;
    if (stmt) {
        code = mysql_stmt_errno(stmt);
        msg = mysql_stmt_error(stmt);
        if (!msg || !msg[0]) {
            msg = mysql ? mysql_error(mysql) : "statement failed";
            code = mysql ? mysql_errno(mysql) : code;
        }
    } else if (mysql) {
        code = mysql_errno(mysql);
        msg = mysql_error(mysql);
    } else {
        code = 0;
        msg = "statement failed";
    }
    rt->last_error_code = code;
    snprintf(rt->last_error_message, sizeof(rt->last_error_message), "%s", msg ? msg : "");
}

int flat_dbmar_open(FlatDbmarRuntime *rt, const char *dsn, uint32_t *out_id, char *err,
                    unsigned long err_sz) {
    int i;
    MYSQL *mysql;
    uint32_t id;
    if (!rt || !dsn || !out_id) {
        return -1;
    }
    rt->last_error_valid = 0;
    if (!flat_dbmar_dsn_valid(dsn)) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.open.dsn");
        }
        return -1;
    }
    flat_dbmar_library_init();
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        if (!rt->entries[i].mysql) {
            break;
        }
    }
    if (i == FLAT_DBMAR_MAX_CONNECTIONS) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.connections.limit");
        }
        return -1;
    }
    FlatDbmarDsnParts parts;
    if (flat_dbmar_parse_dsn(dsn, &parts) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.open.dsn");
        }
        return -1;
    }
    mysql = mysql_init(NULL);
    if (!mysql) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.open.failed");
        }
        return -1;
    }
    {
        /* Default: no TLS enforcement (Docker/local plaintext). DSN ?ssl=true enforces TLS. */
        mysql_options(mysql, MYSQL_SET_CHARSET_NAME,
                      parts.charset[0] ? parts.charset : "utf8mb4");
        mysql_options(mysql, MYSQL_OPT_SSL_ENFORCE, &parts.ssl_enforce);
        mysql_options(mysql, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &parts.ssl_verify);
        if (parts.ssl_ca[0]) {
            mysql_options(mysql, MYSQL_OPT_SSL_CA, parts.ssl_ca);
        }
        if (parts.ssl_cert[0]) {
            mysql_options(mysql, MYSQL_OPT_SSL_CERT, parts.ssl_cert);
        }
        if (parts.ssl_key[0]) {
            mysql_options(mysql, MYSQL_OPT_SSL_KEY, parts.ssl_key);
        }
    }
    if (!mysql_real_connect(mysql, parts.host, parts.user[0] ? parts.user : NULL,
                            parts.passwd[0] ? parts.passwd : NULL, parts.db, parts.port, NULL, CLIENT_MULTI_STATEMENTS)) {
        flat_dbmar_store_conn_error(rt, mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        mysql_close(mysql);
        return -1;
    }
    id = flat_dbmar_alloc_db_id(rt);
    if (!id) {
        mysql_close(mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.connections.id-exhausted");
        }
        return -1;
    }
    rt->entries[i].id = id;
    rt->entries[i].mysql = mysql;
    rt->entries[i].affected_rows = 0;
    *out_id = id;
    return 0;
}

int flat_dbmar_close(FlatDbmarRuntime *rt, uint32_t id, char *err, unsigned long err_sz) {
    int i;
    if (!rt || !id) {
        return -1;
    }
    rt->last_error_valid = 0;
    for (i = 0; i < FLAT_DBMAR_MAX_CONNECTIONS; ++i) {
        if (rt->entries[i].id == id && rt->entries[i].mysql) {
            int j;
            for (j = 0; j < FLAT_DBMAR_MAX_STATEMENTS; ++j) {
                if (rt->statements[j].stmt && rt->statements[j].db_id == id) {
                    flat_dbmar_clear_stmt_entry(rt, j);
                }
            }
            mysql_close(rt->entries[i].mysql);
            rt->entries[i].mysql = NULL;
            rt->entries[i].id = 0;
            rt->entries[i].affected_rows = 0;
            return 0;
        }
    }
    if (err && err_sz) {
        snprintf(err, err_sz, "dbmar.invalid-handle");
    }
    return -1;
}

static int flat_dbmar_sql_single_statement(const char *sql) {
    const char *p;
    int depth = 0;
    int quote = 0;
    int esc = 0;
    if (!sql || !sql[0]) {
        return 0;
    }
    for (p = sql; *p; ++p) {
        char ch = *p;
        if (quote) {
            if (esc) {
                esc = 0;
            } else if (ch == '\\') {
                esc = 1;
            } else if (ch == quote) {
                quote = 0;
            }
            continue;
        }
        if (ch == '\'' || ch == '"') {
            quote = ch;
            continue;
        }
        if (ch == '(' || ch == '[' || ch == '{') {
            depth++;
        } else if (ch == ')' || ch == ']' || ch == '}') {
            depth--;
        } else if (ch == ';' && depth == 0) {
            ++p;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
                ++p;
            }
            return *p == 0;
        }
    }
    return 1;
}

int flat_dbmar_exec(FlatDbmarRuntime *rt, uint32_t id, const char *sql, char *err,
                    unsigned long err_sz) {
    FlatDbmarEntry *entry;
    if (!rt || !sql || !sql[0]) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.exec.args");
        }
        return -1;
    }
    entry = flat_dbmar_find_db(rt, id);
    if (!entry) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.exec.args");
        }
        return -1;
    }
    if (!flat_dbmar_sql_single_statement(sql)) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.exec.multiple-statements");
        }
        return -1;
    }
    if (mysql_query(entry->mysql, sql) != 0) {
        flat_dbmar_store_conn_error(rt, entry->mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        return -1;
    }
    {
        my_ulonglong affected = mysql_affected_rows(entry->mysql);
        entry->affected_rows = affected == (my_ulonglong)-1 ? 0ULL : (uint64_t)affected;
    }
    /* exec() has no cursor API: consume and release every result before
     * returning so the connection is immediately reusable. CALL may expose
     * multiple result sets even though the SQL text is a single statement. */
    for (;;) {
        MYSQL_RES *res = mysql_store_result(entry->mysql);
        if (res) {
            mysql_free_result(res);
        } else if (mysql_field_count(entry->mysql) != 0) {
            flat_dbmar_store_conn_error(rt, entry->mysql);
            if (err && err_sz) {
                snprintf(err, err_sz, "%s", rt->last_error_message);
            }
            return -1;
        }
        {
            int next_rc = mysql_next_result(entry->mysql);
            if (next_rc < 0) break;
            if (next_rc > 0) {
                flat_dbmar_store_conn_error(rt, entry->mysql);
                if (err && err_sz) {
                    snprintf(err, err_sz, "%s", rt->last_error_message);
                }
                return -1;
            }
        }
    }
    return 0;
}

int flat_dbmar_prepare(FlatDbmarRuntime *rt, uint32_t db_id, const char *sql, uint32_t *out_id,
                         char *err, unsigned long err_sz) {
    FlatDbmarEntry *entry;
    MYSQL_STMT *stmt;
    FlatDbmarStatementEntry *slot;
    int i;
    uint32_t id;
    if (!rt || !sql || !sql[0] || !out_id) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.prepare.args");
        }
        return -1;
    }
    entry = flat_dbmar_find_db(rt, db_id);
    if (!entry) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.prepare.args");
        }
        return -1;
    }
    if (!flat_dbmar_sql_single_statement(sql)) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.prepare.multiple-statements");
        }
        return -1;
    }
    for (i = 0; i < FLAT_DBMAR_MAX_STATEMENTS; ++i) {
        if (!rt->statements[i].stmt) {
            break;
        }
    }
    if (i == FLAT_DBMAR_MAX_STATEMENTS) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.statements.limit");
        }
        return -1;
    }
    stmt = mysql_stmt_init(entry->mysql);
    if (!stmt) {
        flat_dbmar_store_conn_error(rt, entry->mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        return -1;
    }
    if (mysql_stmt_prepare(stmt, sql, (unsigned long)strlen(sql)) != 0) {
        flat_dbmar_store_stmt_error(rt, stmt, entry->mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        mysql_stmt_close(stmt);
        return -1;
    }
    slot = &rt->statements[i];
    flat_dbmar_clear_stmt_entry(rt, i);
    slot = &rt->statements[i];
    slot->stmt = stmt;
    slot->db_id = db_id;
    slot->slot_index = i;
    slot->field_count = mysql_stmt_field_count(stmt);
    slot->param_count = mysql_stmt_param_count(stmt);
    if (slot->field_count > 0) {
        slot->meta = mysql_stmt_result_metadata(stmt);
    }
    id = flat_dbmar_alloc_statement_id(rt);
    if (!id) {
        flat_dbmar_clear_stmt_entry(rt, i);
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.statements.id-exhausted");
        }
        return -1;
    }
    slot->id = id;
    slot->bind_state = calloc(1, sizeof(FlatDbmarStmtBindState));
    if (!slot->bind_state) {
        flat_dbmar_clear_stmt_entry(rt, i);
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.memory");
        }
        return -1;
    }
    {
        FlatDbmarStmtBindState *bs = (FlatDbmarStmtBindState *)slot->bind_state;
        unsigned int p;
        for (p = 0; p < slot->param_count && p < FLAT_DBMAR_MAX_PARAMS; ++p) {
            bs->binds[p].buffer_type = MYSQL_TYPE_NULL;
            bs->is_null[p] = 1;
            bs->binds[p].is_null = &bs->is_null[p];
        }
    }
    *out_id = id;
    return 0;
}

static int flat_dbmar_stmt_apply_params(FlatDbmarRuntime *rt, FlatDbmarStatementEntry *e,
                                         char *err, unsigned long err_sz) {
    FlatDbmarStmtBindState *bs;
    MYSQL *mysql;
    if (!e || e->slot_index < 0 || e->slot_index >= FLAT_DBMAR_MAX_STATEMENTS) {
        return -1;
    }
    bs = (FlatDbmarStmtBindState *)e->bind_state;
    if (!bs) {
        if (err && err_sz) { snprintf(err, err_sz, "dbmar.statement.state"); }
        return -1;
    }
    mysql = flat_dbmar_mysql_for_stmt(rt, e);
    if (e->param_count > 0) {
        if (mysql_stmt_bind_param(e->stmt, bs->binds) != 0) {
            flat_dbmar_store_stmt_error(rt, e->stmt, mysql);
            if (err && err_sz) {
                snprintf(err, err_sz, "%s", rt->last_error_message);
            }
            return -1;
        }
    }
    return 0;
}

static int flat_dbmar_stmt_ensure_executed(FlatDbmarRuntime *rt, FlatDbmarStatementEntry *e,
                                            char *err, unsigned long err_sz) {
    MYSQL *mysql;
    if (!e) {
        return -1;
    }
    if (e->executed) {
        return 0;
    }
    mysql = flat_dbmar_mysql_for_stmt(rt, e);
    if (flat_dbmar_stmt_apply_params(rt, e, err, err_sz) != 0) {
        return -1;
    }
    if (mysql_stmt_execute(e->stmt) != 0) {
        flat_dbmar_store_stmt_error(rt, e->stmt, mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        return -1;
    }
    {
        FlatDbmarEntry *db = flat_dbmar_find_db(rt, e->db_id);
        my_ulonglong affected = mysql_stmt_affected_rows(e->stmt);
        if (db) db->affected_rows = affected == (my_ulonglong)-1 ? 0ULL : (uint64_t)affected;
    }
    /* Buffer the complete result on the statement. This releases the shared
     * connection protocol while keeping this statement fetchable later. */
    if (mysql_stmt_field_count(e->stmt) > 0 && mysql_stmt_store_result(e->stmt) != 0) {
        flat_dbmar_store_stmt_error(rt, e->stmt, mysql);
        if (err && err_sz) {
            snprintf(err, err_sz, "%s", rt->last_error_message);
        }
        (void)mysql_stmt_free_result(e->stmt);
        return -1;
    }
    e->executed = 1;
    e->eof = 0;
    e->has_row = 0;
    return 0;
}

int flat_dbmar_bind(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, const FlatValue *value,
                    const FlatStringPool *pool, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e;
    FlatDbmarStmtBindState *bs;
    MYSQL_BIND *b;
    int pi;
    if (!rt || !value || index < 1) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.bind.args");
        }
        return -1;
    }
    e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e || (unsigned)index > e->param_count || index > FLAT_DBMAR_MAX_PARAMS) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.bind.args");
        }
        return -1;
    }
    bs = (FlatDbmarStmtBindState *)e->bind_state;
    if (!bs) {
        if (err && err_sz) { snprintf(err, err_sz, "dbmar.statement.state"); }
        return -1;
    }
    pi = index - 1;
    b = &bs->binds[pi];
    memset(b, 0, sizeof(*b));
    free(bs->str[pi]);
    bs->str[pi] = NULL;
    bs->is_null[pi] = 0;
    switch (value->tag) {
    case VAL_NULL:
        b->buffer_type = MYSQL_TYPE_NULL;
        bs->is_null[pi] = 1;
        b->is_null = &bs->is_null[pi];
        break;
    case VAL_BOOL:
        b->buffer_type = MYSQL_TYPE_LONGLONG;
        bs->i64[pi] = value->u.boolean ? 1 : 0;
        b->buffer = (char *)&bs->i64[pi];
        break;
    case VAL_NUMBER: {
        FlatNumStor st = flat_number_stor(value);
        if (st >= FLAT_NUM_STOR_U8 && st <= FLAT_NUM_STOR_U64) {
            b->buffer_type = MYSQL_TYPE_LONGLONG;
            b->is_unsigned = 1;
            bs->u64[pi] = value->u.number.payload.u64;
            b->buffer = (char *)&bs->u64[pi];
        } else if (st >= FLAT_NUM_STOR_S8 && st <= FLAT_NUM_STOR_S64) {
            b->buffer_type = MYSQL_TYPE_LONGLONG;
            b->is_unsigned = 0;
            bs->i64[pi] = value->u.number.payload.i64;
            b->buffer = (char *)&bs->i64[pi];
        } else {
            b->buffer_type = MYSQL_TYPE_DOUBLE;
            bs->dbl[pi] = flat_number_as_f64(value);
            b->buffer = (char *)&bs->dbl[pi];
        }
        break;
    }
    case VAL_STR_INLINE:
        bs->str[pi] = (char *)malloc(value->u.ins.len + 1);
        if (!bs->str[pi]) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.bind.string");
            }
            return -1;
        }
        memcpy(bs->str[pi], value->u.ins.bytes, value->u.ins.len);
        bs->str[pi][value->u.ins.len] = 0;
        bs->str_len[pi] = (unsigned long)value->u.ins.len;
        b->buffer_type = MYSQL_TYPE_STRING;
        b->buffer = bs->str[pi];
        b->length = &bs->str_len[pi];
        break;
    case VAL_STR_REF: {
        size_t n = 0;
        const uint8_t *p = flat_pool_read(pool, value->u.ref_id, &n);
        if (!p || n > (size_t)INT_MAX) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.bind.string");
            }
            return -1;
        }
        bs->str[pi] = (char *)malloc(n + 1);
        if (!bs->str[pi]) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.bind.string");
            }
            return -1;
        }
        memcpy(bs->str[pi], p, n);
        bs->str[pi][n] = 0;
        bs->str_len[pi] = (unsigned long)n;
        b->buffer_type = MYSQL_TYPE_STRING;
        b->buffer = bs->str[pi];
        b->length = &bs->str_len[pi];
        break;
    }
    default:
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.bind.type");
        }
        return -1;
    }
    if (e->executed) {
        mysql_stmt_reset(e->stmt);
        e->executed = 0;
        e->eof = 0;
        e->has_row = 0;
    }
    return 0;
}

static int flat_dbmar_stmt_fetch_row(FlatDbmarRuntime *rt, FlatDbmarStatementEntry *e,
                                      int *has_row, char *err, unsigned long err_sz) {
    int rc;
    MYSQL *mysql;
    if (e->eof) {
        *has_row = 0;
        return 0;
    }
    if (flat_dbmar_stmt_ensure_executed(rt, e, err, err_sz) != 0) {
        return -1;
    }
    if (e->field_count == 0) {
        *has_row = 0;
        e->eof = 1;
        return 0;
    }
    mysql = flat_dbmar_mysql_for_stmt(rt, e);
    rc = mysql_stmt_fetch(e->stmt);
    if (rc == 0) {
        e->has_row = 1;
        *has_row = 1;
        return 0;
    }
    if (rc == MYSQL_NO_DATA) {
        e->eof = 1;
        e->has_row = 0;
        *has_row = 0;
        return 0;
    }
    flat_dbmar_store_stmt_error(rt, e->stmt, mysql);
    if (err && err_sz) {
        snprintf(err, err_sz, "%s", rt->last_error_message);
    }
    return -1;
}

int flat_dbmar_step(FlatDbmarRuntime *rt, uint32_t stmt_id, int *has_row, char *err,
                    unsigned long err_sz) {
    FlatDbmarStatementEntry *e;
    if (!has_row) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.step.handle");
        }
        return -1;
    }
    e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.step.handle");
        }
        return -1;
    }
    return flat_dbmar_stmt_fetch_row(rt, e, has_row, err, err_sz);
}

static int flat_dbmar_type_is_string(enum enum_field_types t) {
    switch (t) {
    case MYSQL_TYPE_DECIMAL:
    case MYSQL_TYPE_NEWDECIMAL:
    case MYSQL_TYPE_DATE:
    case MYSQL_TYPE_DATETIME:
    case MYSQL_TYPE_TIMESTAMP:
    case MYSQL_TYPE_TIME:
    case MYSQL_TYPE_YEAR:
    case MYSQL_TYPE_JSON:
    case MYSQL_TYPE_STRING:
    case MYSQL_TYPE_VAR_STRING:
    case MYSQL_TYPE_BLOB:
    case MYSQL_TYPE_TINY_BLOB:
    case MYSQL_TYPE_MEDIUM_BLOB:
    case MYSQL_TYPE_LONG_BLOB:
    case MYSQL_TYPE_GEOMETRY:
    case MYSQL_TYPE_ENUM:
    case MYSQL_TYPE_SET:
        return 1;
    default:
        return 0;
    }
}

static int flat_dbmar_stmt_column(FlatDbmarStatementEntry *e, int index, FlatValue *out,
                                   FlatStringPool *pool, char *err, unsigned long err_sz) {
    MYSQL_BIND bind;
    unsigned long buflen = 0;
    my_bool is_null = 0;
    enum enum_field_types col_type = MYSQL_TYPE_STRING;
    unsigned char stack_buf[4096];
    MYSQL_FIELD *fields;
    if (!e || !out || !e->stmt || !e->has_row) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.index");
        }
        return -1;
    }
    if ((unsigned)index >= e->field_count) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.index");
        }
        return -1;
    }
    if (e->meta) {
        fields = mysql_fetch_fields(e->meta);
        if (fields) {
            col_type = fields[index].type;
        }
    }
    memset(&bind, 0, sizeof(bind));
    if (flat_dbmar_type_is_string(col_type)) {
        bind.buffer_type = MYSQL_TYPE_STRING;
        bind.buffer = (char *)stack_buf;
        bind.buffer_length = sizeof(stack_buf);
        bind.length = &buflen;
        bind.is_null = &is_null;
        if (mysql_stmt_fetch_column(e->stmt, &bind, (unsigned int)index, 0) != 0) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.column.data");
            }
            return -1;
        }
        if (is_null) {
            return flat_value_set_null(out);
        }
        if (buflen <= FLAT_INLINE_STR_MAX) {
            return flat_value_set_str_inline(out, (const char *)stack_buf, (size_t)buflen);
        }
        {
            uint32_t ref;
            if (flat_pool_alloc_copy(pool, stack_buf, (size_t)buflen, &ref) != 0) {
                if (err && err_sz) {
                    snprintf(err, err_sz, "dbmar.column.pool");
                }
                return -1;
            }
            if (flat_value_set_str_ref(out, ref) != 0) {
                flat_pool_release(pool, ref);
                return -1;
            }
        }
        return 0;
    }
    /* Fetch integer columns as integers. Trying MYSQL_TYPE_DOUBLE first loses
     * precision for values above 2^53 (for example 9007199254740993), even
     * when the server returned an exact BIGINT. */
    if (col_type == MYSQL_TYPE_TINY || col_type == MYSQL_TYPE_SHORT ||
        col_type == MYSQL_TYPE_LONG || col_type == MYSQL_TYPE_INT24 ||
        col_type == MYSQL_TYPE_LONGLONG || col_type == MYSQL_TYPE_YEAR ||
        col_type == MYSQL_TYPE_BIT) {
        int is_unsigned = e->meta && fields && (fields[index].flags & UNSIGNED_FLAG);
        bind.buffer_type = MYSQL_TYPE_LONGLONG;
        bind.is_unsigned = is_unsigned ? 1 : 0;
        bind.is_null = &is_null;
        if (is_unsigned) {
            unsigned long long uv = 0;
            bind.buffer = (char *)&uv;
            bind.buffer_length = sizeof(uv);
            if (mysql_stmt_fetch_column(e->stmt, &bind, (unsigned int)index, 0) != 0) {
                if (err && err_sz) snprintf(err, err_sz, "dbmar.column.data");
                return -1;
            }
            if (is_null) return flat_value_set_null(out);
            return flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_U64,
                                                  (uint64_t)uv, 0, 0.0);
        } else {
            long long iv = 0;
            bind.buffer = (char *)&iv;
            bind.buffer_length = sizeof(iv);
            if (mysql_stmt_fetch_column(e->stmt, &bind, (unsigned int)index, 0) != 0) {
                if (err && err_sz) snprintf(err, err_sz, "dbmar.column.data");
                return -1;
            }
            if (is_null) return flat_value_set_null(out);
            return flat_number_set_for_slot_kind(out, FLAT_SLOT_TYPE_S64,
                                                  0, (int64_t)iv, 0.0);
        }
    }
    {
        double dv = 0.0;
        bind.buffer_type = MYSQL_TYPE_DOUBLE;
        bind.buffer = (char *)&dv;
        bind.buffer_length = sizeof(dv);
        bind.is_null = &is_null;
        if (mysql_stmt_fetch_column(e->stmt, &bind, (unsigned int)index, 0) != 0) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.column.data");
            }
            return -1;
        }
        if (is_null) return flat_value_set_null(out);
        return flat_value_set_number(out, dv);
    }
}

int flat_dbmar_column(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                      FlatStringPool *pool, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.index");
        }
        return -1;
    }
    return flat_dbmar_stmt_column(e, index, out, pool, err, err_sz);
}

int flat_dbmar_finalize(FlatDbmarRuntime *rt, uint32_t stmt_id, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e;
    int idx;
    if (!rt) {
        return -1;
    }
    e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.invalid-statement");
        }
        return -1;
    }
    idx = e->slot_index;
    flat_dbmar_clear_stmt_entry(rt, idx);
    return 0;
}

int flat_dbmar_column_count(FlatDbmarRuntime *rt, uint32_t stmt_id, int *out_count, char *err,
                            unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e || !out_count) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.columnCount.handle");
        }
        return -1;
    }
    *out_count = (int)e->field_count;
    return 0;
}

static int flat_dbmar_stmt_column_name_raw(FlatDbmarStatementEntry *e, int index, FlatValue *out,
                                           FlatStringPool *pool, char *err, unsigned long err_sz) {
    MYSQL_FIELD *fields;
    const char *name;
    if (!e || !out || (unsigned)index >= e->field_count || !e->meta) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.name.index");
        }
        return -1;
    }
    fields = mysql_fetch_fields(e->meta);
    if (!fields) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.name.index");
        }
        return -1;
    }
    name = fields[index].name ? fields[index].name : "";
    if (strlen(name) <= FLAT_INLINE_STR_MAX) {
        return flat_value_set_str_inline(out, name, strlen(name));
    }
    {
        uint32_t ref;
        size_t n = strlen(name);
        if (flat_pool_alloc_copy(pool, name, n, &ref) != 0) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.column.name.pool");
            }
            return -1;
        }
        if (flat_value_set_str_ref(out, ref) != 0) {
            flat_pool_release(pool, ref);
            return -1;
        }
    }
    return 0;
}

int flat_dbmar_column_name(FlatDbmarRuntime *rt, uint32_t stmt_id, int index, FlatValue *out,
                           FlatStringPool *pool, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    if (!e) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.column.name.index");
        }
        return -1;
    }
    return flat_dbmar_stmt_column_name_raw(e, index, out, pool, err, err_sz);
}

int flat_dbmar_column_names(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                            FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    int n, i;
    FlatValue items[FLAT_LIST_MAX_ELEMS];
    uint32_t list_id;
    if (!e || !coll || !pool || !out) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.columnNames.handle");
        }
        return -1;
    }
    n = (int)e->field_count;
    if (n > FLAT_LIST_MAX_ELEMS) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.columnNames.limit");
        }
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (flat_dbmar_stmt_column_name_raw(e, i, &items[i], pool, err, err_sz) != 0) {
            return -1;
        }
    }
    if (flat_list_build(coll, pool, items, n, &list_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.columnNames.build");
        }
        return -1;
    }
    if (flat_value_set_list(out, list_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.columnNames.build");
        }
        return -1;
    }
    return 0;
}

int flat_dbmar_row(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                   FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    int has_row, n, i, rc;
    FlatValue items[FLAT_LIST_MAX_ELEMS];
    uint32_t list_id;
    if (!e || !coll || !pool || !out) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.row.handle");
        }
        return -1;
    }
    if (e->has_row) {
        has_row = 1;
        rc = 0;
    } else {
        rc = flat_dbmar_stmt_fetch_row(rt, e, &has_row, err, err_sz);
    }
    if (rc) {
        return -1;
    }
    if (!has_row) {
        return flat_value_set_null(out);
    }
    n = (int)e->field_count;
    if (n > FLAT_LIST_MAX_ELEMS) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.row.limit");
        }
        return -1;
    }
    for (i = 0; i < n; i++) {
        if (flat_dbmar_stmt_column(e, i, &items[i], pool, err, err_sz) != 0) {
            return -1;
        }
    }
    if (flat_list_build(coll, pool, items, n, &list_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.row.build");
        }
        return -1;
    }
    if (flat_value_set_list(out, list_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.row.build");
        }
        return -1;
    }
    return 0;
}

static void flat_dbmar_rowobj_key(FlatDbmarStatementEntry *e, int index, char key[FLAT_OBJ_KEY_MAX + 1]) {
    MYSQL_FIELD *fields;
    const char *name = "";
    if (e->meta) {
        fields = mysql_fetch_fields(e->meta);
        if (fields) {
            name = fields[index].name ? fields[index].name : "";
        }
    }
    if (name[0]) {
        size_t n = strlen(name);
        if (n > (size_t)FLAT_OBJ_KEY_MAX) {
            n = (size_t)FLAT_OBJ_KEY_MAX;
        }
        memcpy(key, name, n);
        key[n] = 0;
        return;
    }
    snprintf(key, (size_t)(FLAT_OBJ_KEY_MAX + 1), "$%d", index);
}

int flat_dbmar_row_obj(FlatDbmarRuntime *rt, uint32_t stmt_id, FlatCollectionPool *coll,
                       FlatStringPool *pool, FlatValue *out, char *err, unsigned long err_sz) {
    FlatDbmarStatementEntry *e = flat_dbmar_find_stmt(rt, stmt_id);
    int has_row, n, i, rc;
    uint32_t obj_id;
    char key[FLAT_OBJ_KEY_MAX + 1];
    FlatValue cell;
    if (!e || !coll || !pool || !out) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.rowObj.handle");
        }
        return -1;
    }
    if (e->has_row) {
        has_row = 1;
        rc = 0;
    } else {
        rc = flat_dbmar_stmt_fetch_row(rt, e, &has_row, err, err_sz);
    }
    if (rc) {
        return -1;
    }
    if (!has_row) {
        return flat_value_set_null(out);
    }
    n = (int)e->field_count;
    if (flat_obj_empty(coll, pool, &obj_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.rowObj.build");
        }
        return -1;
    }
    for (i = 0; i < n; i++) {
        flat_dbmar_rowobj_key(e, i, key);
        if (flat_dbmar_stmt_column(e, i, &cell, pool, err, err_sz) != 0) {
            return -1;
        }
        if (flat_obj_set_copy(coll, pool, obj_id, key, &cell, &obj_id) != 0) {
            if (err && err_sz) {
                snprintf(err, err_sz, "dbmar.rowObj.build");
            }
            return -1;
        }
    }
    if (flat_value_set_object(out, obj_id) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.rowObj.build");
        }
        return -1;
    }
    return 0;
}

int flat_dbmar_affected_rows(FlatDbmarRuntime *rt, uint32_t db_id, unsigned long long *out_rows,
                             char *err, unsigned long err_sz) {
    FlatDbmarEntry *e = flat_dbmar_find_db(rt, db_id);
    if (!e || !out_rows) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.affectedRows.handle");
        }
        return -1;
    }
    *out_rows = (unsigned long long)e->affected_rows;
    return 0;
}

int flat_dbmar_last_insert_id(FlatDbmarRuntime *rt, uint32_t db_id, unsigned long long *out_id,
                              char *err, unsigned long err_sz) {
    FlatDbmarEntry *e = flat_dbmar_find_db(rt, db_id);
    if (!e || !out_id) {
        if (err && err_sz) {
            snprintf(err, err_sz, "dbmar.lastInsertId.handle");
        }
        return -1;
    }
    *out_id = (unsigned long long)mysql_insert_id(e->mysql);
    return 0;
}