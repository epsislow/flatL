#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include <pthread.h>
#include <stdint.h>
#include <inttypes.h>
#include <fcntl.h>
#include <time.h>
#include "flat_dbmar_manager.h"
#include "flat_number.h"

#define BRIDGE_MAX_HEADER 8192u
#define BRIDGE_MAX_BODY 65536u
#define BRIDGE_DEFAULT_PORT 8765u

static FlatDbmarManager g_manager;

static volatile sig_atomic_t g_stop;
static int g_server_fd = -1;
static pthread_mutex_t g_clients_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_clients_cond = PTHREAD_COND_INITIALIZER;
static unsigned g_active_clients;
#define BRIDGE_MAX_SESSIONS 64u
#define BRIDGE_MAX_OWNED_CONNECTIONS 64u
#define BRIDGE_MAX_OWNED_STATEMENTS 128u
typedef struct BridgeSession { char id[33]; int active; } BridgeSession;
typedef struct BridgeOwnedId { uint64_t id; uint64_t parent_id; uint64_t last_activity_ms; unsigned session_slot; int active; } BridgeOwnedId;
static BridgeSession g_sessions[BRIDGE_MAX_SESSIONS];
static BridgeOwnedId g_owned_connections[BRIDGE_MAX_OWNED_CONNECTIONS];
/* Dedicated administrative connections are not attached to a client session. */
static BridgeOwnedId g_admin_connections[BRIDGE_MAX_OWNED_CONNECTIONS];
static BridgeOwnedId g_owned_statements[BRIDGE_MAX_OWNED_STATEMENTS];
static pthread_mutex_t g_ownership_mutex = PTHREAD_MUTEX_INITIALIZER;
/* Serializes connection registration with administrative close-all. */
static pthread_mutex_t g_admin_bulk_mutex = PTHREAD_MUTEX_INITIALIZER;
typedef struct BridgeClient { int fd; const char *token; const char *admin_token; } BridgeClient;
static void on_signal(int sig) { (void)sig; g_stop = 1; if (g_server_fd >= 0) close(g_server_fd); }

static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t k = send(fd, p, n, 0);
        if (k < 0) { if (errno == EINTR) continue; return -1; }
        if (k == 0) return -1;
        p += (size_t)k; n -= (size_t)k;
    }
    return 0;
}

static int header_end(const char *p, size_t n) {
    size_t i;
    if (n < 4) return 0;
    for (i = 3; i < n; ++i)
        if (p[i-3] == '\r' && p[i-2] == '\n' && p[i-1] == '\r' && p[i] == '\n')
            return (int)(i + 1);
    return 0;
}

static int secure_equal(const char *a, const char *b, size_t n) {
    unsigned char diff = 0; size_t i;
    for (i = 0; i < n; ++i) diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
    return diff == 0;
}
static int token_matches(const char *headers, const char *token) {
    const char *p = headers; const size_t want = strlen(token);
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (strncasecmp(p, "Authorization:", 14) == 0) {
            const char *v = p + 14; size_t got = 0;
            while (*v == ' ' || *v == '\t') ++v;
            if (strncasecmp(v, "Bearer ", 7) != 0) return 0;
            v += 7; while (v[got] && v[got] != '\r' && v[got] != '\n') ++got;
            if (got != want) return 0;
            return secure_equal(v, token, want);
        }
    }
    return 0;
}
static int make_session_id(char out[33]) {
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[16]; size_t i; int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return -1;
    for (i = 0; i < sizeof(bytes);) {
        ssize_t n = read(fd, bytes + i, sizeof(bytes) - i);
        if (n < 0) { if (errno == EINTR) continue; close(fd); return -1; }
        if (n == 0) { close(fd); return -1; }
        i += (size_t)n;
    }
    close(fd);
    for (i = 0; i < sizeof(bytes); ++i) { out[i*2] = hex[bytes[i] >> 4]; out[i*2+1] = hex[bytes[i] & 15]; }
    out[32] = '\0'; return 0;
}
static int session_slot(const char *id) {
    unsigned i; int found = -1;
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_SESSIONS; ++i)
        if (g_sessions[i].active && secure_equal(g_sessions[i].id, id, 32)) { found = (int)i; break; }
    pthread_mutex_unlock(&g_ownership_mutex); return found;
}
static int create_session(char out[33]) {
    unsigned i; if (make_session_id(out) != 0) return -1;
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_SESSIONS; ++i) if (!g_sessions[i].active) {
        memcpy(g_sessions[i].id, out, 33); g_sessions[i].active = 1;
        pthread_mutex_unlock(&g_ownership_mutex); return (int)i;
    }
    pthread_mutex_unlock(&g_ownership_mutex); return -1;
}
static uint64_t bridge_monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000) + (uint64_t)ts.tv_nsec / UINT64_C(1000000);
}
static void owner_touch(BridgeOwnedId *items, size_t count, uint64_t id) {
    size_t i; uint64_t now = bridge_monotonic_ms();
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < count; ++i) if (items[i].active && items[i].id == id) { items[i].last_activity_ms = now; break; }
    pthread_mutex_unlock(&g_ownership_mutex);
}
static uint64_t owner_parent(BridgeOwnedId *items, size_t count, uint64_t id) {
    size_t i; uint64_t parent = 0;
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < count; ++i) if (items[i].active && items[i].id == id) { parent = items[i].parent_id; break; }
    pthread_mutex_unlock(&g_ownership_mutex); return parent;
}
static int owner_add(BridgeOwnedId *items, size_t count, uint64_t id, uint64_t parent_id,
                     unsigned owner, const char *owner_id) {
    size_t i;
    int valid;
    pthread_mutex_lock(&g_ownership_mutex);
    /*
     * Revalidate the capability while registering the resource. In particular,
     * an open request may have passed session_slot() just before a concurrent
     * logout released and reused that slot. Never attach the new resource to
     * the replacement session.
     */
    valid = owner < BRIDGE_MAX_SESSIONS && g_sessions[owner].active &&
            owner_id && strlen(owner_id) == 32 &&
            secure_equal(g_sessions[owner].id, owner_id, 32);
    if (!valid) { pthread_mutex_unlock(&g_ownership_mutex); return -1; }
    for (i = 0; i < count; ++i) if (!items[i].active) {
        items[i].id = id; items[i].parent_id = parent_id; items[i].last_activity_ms = bridge_monotonic_ms(); items[i].session_slot = owner; items[i].active = 1;
        pthread_mutex_unlock(&g_ownership_mutex); return 0;
    }
    pthread_mutex_unlock(&g_ownership_mutex); return -1;
}
static int owner_status(BridgeOwnedId *items, size_t count, uint64_t id, unsigned owner) {
    size_t i; int status = -1; pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < count; ++i) if (items[i].active && items[i].id == id) { status = items[i].session_slot == owner ? 1 : 0; break; }
    pthread_mutex_unlock(&g_ownership_mutex); return status;
}
static void owner_remove(BridgeOwnedId *items, size_t count, uint64_t id) {
    size_t i; pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < count; ++i) if (items[i].active && items[i].id == id) { items[i].active = 0; break; }
    pthread_mutex_unlock(&g_ownership_mutex);
}
static void owner_remove_connection_statements(uint64_t dbid) {
    size_t i; pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_OWNED_STATEMENTS; ++i) if (g_owned_statements[i].active && g_owned_statements[i].parent_id == dbid) g_owned_statements[i].active = 0;
    pthread_mutex_unlock(&g_ownership_mutex);
}
static int close_session_resources(unsigned owner) {
    uint64_t connections[BRIDGE_MAX_OWNED_CONNECTIONS];
    uint64_t statements[BRIDGE_MAX_OWNED_STATEMENTS];
    size_t connection_count = 0, statement_count = 0, i;
    char err[256];

    /* Serialize with open and administrative close-all. Retire the session
     * capability before doing I/O so no new resource can be attached to it. */
    pthread_mutex_lock(&g_admin_bulk_mutex);
    pthread_mutex_lock(&g_ownership_mutex);
    if (owner >= BRIDGE_MAX_SESSIONS || !g_sessions[owner].active) {
        pthread_mutex_unlock(&g_ownership_mutex);
        pthread_mutex_unlock(&g_admin_bulk_mutex);
        return -1;
    }
    g_sessions[owner].active = 0;
    memset(g_sessions[owner].id, 0, sizeof(g_sessions[owner].id));
    for (i = 0; i < BRIDGE_MAX_OWNED_STATEMENTS; ++i)
        if (g_owned_statements[i].active && g_owned_statements[i].session_slot == owner)
            statements[statement_count++] = g_owned_statements[i].id;
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i)
        if (g_owned_connections[i].active && g_owned_connections[i].session_slot == owner)
            connections[connection_count++] = g_owned_connections[i].id;
    pthread_mutex_unlock(&g_ownership_mutex);

    /* Finalize statements first, then close every connection. A failed
     * finalize must not prevent its parent connection from being closed. */
    for (i = 0; i < statement_count; ++i) {
        err[0] = '\0';
        (void)flat_dbmar_manager_finalize(&g_manager, statements[i], err, sizeof err);
        owner_remove(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, statements[i]);
    }
    for (i = 0; i < connection_count; ++i) {
        err[0] = '\0';
        (void)flat_dbmar_manager_close(&g_manager, connections[i], err, sizeof err);
        owner_remove(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, connections[i]);
        owner_remove_connection_statements(connections[i]);
    }
    pthread_mutex_unlock(&g_admin_bulk_mutex);
    return 0;
}

static const char *g_admin_origin = NULL;
static _Thread_local char g_reply_cors_origin[256];

static int allowed_cors_headers(const char *value) {
    char copy[256], *save = NULL, *part;
    if (!value || !*value) return 1;
    if (strlen(value) >= sizeof(copy)) return 0;
    memcpy(copy, value, strlen(value) + 1);
    for (part = strtok_r(copy, ",", &save); part; part = strtok_r(NULL, ",", &save)) {
        while (*part == ' ' || *part == '\t') ++part;
        { size_t n = strlen(part); while (n && (part[n - 1] == ' ' || part[n - 1] == '\t')) part[--n] = '\0'; }
        if (strcasecmp(part, "authorization") != 0 && strcasecmp(part, "content-type") != 0 && strcasecmp(part, "x-dbmar-confirm") != 0) return 0;
    }
    return 1;
}

static int header_value(const char *headers, const char *name, char *out, size_t cap) {
    char needle[96]; const char *p; size_t n;
    if (snprintf(needle, sizeof(needle), "\r\n%s:", name) >= (int)sizeof(needle)) return -1;
    p = headers;
    while (*p && strncasecmp(p, needle, strlen(needle)) != 0) ++p;
    if (!*p) p = NULL;
    if (!p) return 0;
    p += strlen(needle); while (*p == ' ' || *p == '\t') ++p;
    n = 0; while (p[n] && p[n] != '\r' && p[n] != '\n') ++n;
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) --n;
    if (n + 1 > cap) return -1;
    memcpy(out, p, n); out[n] = '\0'; return 1;
}

static void reply(int fd, int status, const char *reason, const char *body) {
    char h[768];
    int n = snprintf(h, sizeof(h),
        "HTTP/1.1 %d %s\r\nContent-Type: application/json; charset=utf-8\r\n"
        "Content-Length: %zu\r\nConnection: close\r\nCache-Control: no-store\r\n%s%s%s\r\n",
        status, reason, strlen(body),
        g_reply_cors_origin[0] ? "Access-Control-Allow-Origin: " : "",
        g_reply_cors_origin[0] ? g_reply_cors_origin : "",
        g_reply_cors_origin[0] ? "\r\nVary: Origin\r\n" : "");
    if (n > 0 && (size_t)n < sizeof(h)) {
        (void)send_all(fd, h, (size_t)n);
        (void)send_all(fd, body, strlen(body));
    }
}

static int json_string(const char *json, const char *key, char *out, size_t cap) {
    char needle[80]; const char *p; size_t n = 0;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != '"') return -1;
    while (*p && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        int escaped = 0;
        if (c == '\\') {
            escaped = 1;
            c = (unsigned char)*p++;
            if (c == 'n') c = '\n'; else if (c == 'r') c = '\r'; else if (c == 't') c = '\t';
            else if (c != '"' && c != '\\' && c != '/') return -1;
        }
        /* JSON forbids literal control bytes, but escaped SQL whitespace
         * (\\n, \\r, \\t) is valid and must survive decoding. */
        if ((!escaped && c < 0x20) || n + 1 >= cap) return -1;
        out[n++] = (char)c;
    }
    if (*p != '"') return -1;
    out[n] = '\0'; return 0;
}

static int json_int(const char *json, const char *key, int *out) {
    char needle[80]; const char *p; char *end; long v;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    errno = 0; v = strtol(p, &end, 10);
    if (errno || end == p || v < 1 || v > 256) return -1;
    *out = (int)v; return 0;
}

/* DBMAR column indexes are zero-based; bind indexes remain one-based. */
static int json_column_index(const char *json, const char *key, int *out) {
    char needle[80]; const char *p; char *end; long v;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    errno = 0; v = strtol(p, &end, 10);
    if (errno || end == p || v < 0 || v > 255) return -1;
    *out = (int)v; return 0;
}

/* Parse DBMAR bind numbers without routing integer tokens through double.
 * Native FlatValue whole numbers retain their signed/unsigned 64-bit payload;
 * the general JSON parser intentionally converts JSON numbers to f64 and would
 * lose integer precision above 2^53. Decimal/exponent tokens keep that parser's
 * existing decimal semantics. */
static int json_parse_bind_value(const char *raw, FlatValue *out,
                                 FlatStringPool *pool, FlatCollectionPool *coll) {
    const char *p = raw, *digits;
    char *end = NULL;
    if (!raw || !*raw || !out) return -1;
    /* Textual bind values (notably DECIMAL) must remain strings so the
     * DBMAR layer can bind them without a binary-double conversion. */
    if (*p == '"') return flat_json_parse(raw, out, pool, coll);
    if (*p == '-') ++p;
    digits = p;
    if (*p == '0') ++p;
    else if (*p >= '1' && *p <= '9') {
        do { ++p; } while (*p >= '0' && *p <= '9');
    }
    if (p > digits && *p == '\0') {
        if (*raw == '-') {
            long long v;
            errno = 0; v = strtoll(raw, &end, 10);
            if (errno || end == raw || *end) return -1;
            flat_number_set_whole_i64(out, (int64_t)v);
        } else {
            unsigned long long v;
            errno = 0; v = strtoull(raw, &end, 10);
            if (errno || end == raw || *end) return -1;
            flat_number_set_whole_u64(out, (uint64_t)v);
        }
        return 0;
    }
    /* Reject malformed integer-looking tokens (including leading zeroes),
     * while leaving valid decimal/exponent tokens to the standard parser. */
    if ((*raw == '-' || (*raw >= '0' && *raw <= '9')) &&
        (p == digits || (*p >= '0' && *p <= '9' && *digits == '0'))) return -1;
    return flat_json_parse(raw, out, pool, coll);
}

/* Copy one JSON value (string, scalar, array, or object) without reparsing its contents. */
static int json_raw_value(const char *json, const char *key, char *out, size_t cap) {
    char needle[80]; const char *p, *start; size_t n; int quoted = 0, escaped = 0, depth = 0;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    start = p;
    if (*p == '"') {
        ++p;
        while (*p) { if (escaped) escaped = 0; else if (*p == '\\') escaped = 1; else if (*p == '"') { ++p; break; } ++p; }
        if (p[-1] != '"') return -1;
    } else if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        do { if (*p == '"' && !escaped) quoted = !quoted;
             if (!quoted) { if (*p == '{' || *p == '[') ++depth; else if (*p == '}' || *p == ']') --depth; }
             if (*p == '\\' && quoted && !escaped) escaped = 1; else escaped = 0;
             ++p;
        } while (*p && depth > 0);
        (void)close;
        if (depth != 0) return -1;
    } else {
        while (*p && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\r' && *p != '\n' && *p != '\t') ++p;
    }
    n = (size_t)(p - start); if (!n || n + 1 > cap) return -1;
    memcpy(out, start, n); out[n] = '\0'; return 0;
}

static int json_u64(const char *json, const char *key, uint64_t *out) {
    char needle[80]; const char *p; char *end; unsigned long long v;
    if (snprintf(needle, sizeof(needle), "\"%s\"", key) >= (int)sizeof(needle)) return -1;
    p = strstr(json, needle); if (!p) return -1; p += strlen(needle);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p < '0' || *p > '9') return -1;
    errno = 0; v = strtoull(p, &end, 10); if (errno || end == p) return -1;
    *out = (uint64_t)v; return 0;
}

static void reply_json(int fd, int status, const char *reason, const char *body) {
    reply(fd, status, reason, body);
}

static void reply_error_detail(int fd, int status, const char *reason,
                               const char *code, const char *detail) {
    char body[3072];
    size_t used = 0;
    int n = snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\",\"detail\":\"", code);
    const unsigned char *p = (const unsigned char *)(detail ? detail : "");
    if (n < 0 || (size_t)n >= sizeof(body)) return;
    used = (size_t)n;
    while (*p && used + 8 < sizeof(body)) {
        unsigned char c = *p++;
        if (c == '"' || c == '\\') {
            body[used++] = '\\'; body[used++] = (char)c;
        } else if (c == '\n') {
            body[used++] = '\\'; body[used++] = 'n';
        } else if (c == '\r') {
            body[used++] = '\\'; body[used++] = 'r';
        } else if (c == '\t') {
            body[used++] = '\\'; body[used++] = 't';
        } else if (c < 0x20) {
            int k = snprintf(body + used, sizeof(body) - used, "\\u%04x", (unsigned)c);
            if (k < 0 || (size_t)k >= sizeof(body) - used) break;
            used += (size_t)k;
        } else {
            body[used++] = (char)c;
        }
    }
    if (used + 3 >= sizeof(body)) return;
    body[used++] = '"'; body[used++] = '}'; body[used] = '\0';
    reply(fd, status, reason, body);
}

static void admin_counts(unsigned *sessions, unsigned *connections, unsigned *statements) {
    unsigned i;
    *sessions = *connections = *statements = 0;
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_SESSIONS; ++i) if (g_sessions[i].active) ++*sessions;
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) { if (g_owned_connections[i].active) ++*connections; if (g_admin_connections[i].active) ++*connections; }
    for (i = 0; i < BRIDGE_MAX_OWNED_STATEMENTS; ++i) if (g_owned_statements[i].active) ++*statements;
    pthread_mutex_unlock(&g_ownership_mutex);
}

static void admin_connections(int fd) {
    char response[32768]; size_t used = 0; unsigned i, j; int first = 1; uint64_t now = bridge_monotonic_ms();
    used += (size_t)snprintf(response + used, sizeof(response) - used, "{\"ok\":true,\"connections\":[");
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) {
        unsigned stmt_count = 0;
        if (!g_owned_connections[i].active) continue;
        for (j = 0; j < BRIDGE_MAX_OWNED_STATEMENTS; ++j)
            if (g_owned_statements[j].active && g_owned_statements[j].parent_id == g_owned_connections[i].id) ++stmt_count;
        if (used + 192 >= sizeof(response)) break;
        used += (size_t)snprintf(response + used, sizeof(response) - used,
            "%s{\"dbid\":\"%" PRIu64 "\",\"type\":\"shared\",\"activeStatements\":%u,\"idleForMs\":%" PRIu64 "}",
            first ? "" : ",", g_owned_connections[i].id, stmt_count,
            g_owned_connections[i].last_activity_ms && now >= g_owned_connections[i].last_activity_ms ? now - g_owned_connections[i].last_activity_ms : 0);
        first = 0;
    }
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) {
        if (!g_admin_connections[i].active) continue;
        if (used + 192 >= sizeof(response)) break;
        used += (size_t)snprintf(response + used, sizeof(response) - used,
            "%s{\"dbid\":\"%" PRIu64 "\",\"type\":\"admin\",\"activeStatements\":0,\"idleForMs\":%" PRIu64 "}",
            first ? "" : ",", g_admin_connections[i].id,
            g_admin_connections[i].last_activity_ms && now >= g_admin_connections[i].last_activity_ms ? now - g_admin_connections[i].last_activity_ms : 0);
        first = 0;
    }
    pthread_mutex_unlock(&g_ownership_mutex);
    if (used + 3 >= sizeof(response)) { reply(fd, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"admin-response-too-large\"}"); return; }
    response[used++] = ']'; response[used++] = '}'; response[used] = '\0';
    reply(fd, 200, "OK", response);
}

static void admin_connection_detail(int fd, const char *path) {
    const char prefix[] = "/admin/connections/";
    const char *p = path + sizeof(prefix) - 1;
    char number[32], response[256];
    size_t n = strlen(p), i, j;
    char *end = NULL;
    unsigned long long parsed;
    unsigned stmt_count = 0;
    uint64_t idle_for_ms = 0;
    int found = 0, owner_active = 0, is_admin = 0;
    unsigned owner_slot = 0;

    if (strncmp(path, prefix, sizeof(prefix) - 1) != 0 || n == 0 || strchr(p, '/') != NULL || n >= sizeof(number)) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    memcpy(number, p, n); number[n] = '\0';
    errno = 0; parsed = strtoull(number, &end, 10);
    if (errno || end == number || *end || parsed == 0) {
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-dbid\"}"); return;
    }

    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) {
        if (g_owned_connections[i].active && g_owned_connections[i].id == (uint64_t)parsed) {
            found = 1;
            owner_slot = g_owned_connections[i].session_slot;
            owner_active = owner_slot < BRIDGE_MAX_SESSIONS && g_sessions[owner_slot].active;
            if (g_owned_connections[i].last_activity_ms) { uint64_t now = bridge_monotonic_ms(); if (now >= g_owned_connections[i].last_activity_ms) idle_for_ms = now - g_owned_connections[i].last_activity_ms; }
            break;
        }
    }
    if (!found) {
        for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) {
            if (g_admin_connections[i].active && g_admin_connections[i].id == (uint64_t)parsed) {
                found = 1; owner_active = 0; is_admin = 1;
                if (g_admin_connections[i].last_activity_ms) { uint64_t now = bridge_monotonic_ms(); if (now >= g_admin_connections[i].last_activity_ms) idle_for_ms = now - g_admin_connections[i].last_activity_ms; }
                break;
            }
        }
    }
    if (found) {
        for (j = 0; j < BRIDGE_MAX_OWNED_STATEMENTS; ++j)
            if (g_owned_statements[j].active && g_owned_statements[j].parent_id == (uint64_t)parsed) ++stmt_count;
    }
    pthread_mutex_unlock(&g_ownership_mutex);

    if (!found) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"connection-not-found\"}"); return;
    }
    snprintf(response, sizeof(response),
        "{\"ok\":true,\"connection\":{\"dbid\":\"%" PRIu64 "\",\"type\":\"%s\",\"state\":\"active\",\"ownerSessionActive\":%s,\"activeStatements\":%u,\"idleForMs\":%" PRIu64 "}}",
        (uint64_t)parsed, is_admin ? "admin" : "shared", owner_active ? "true" : "false", stmt_count, idle_for_ms);
    reply(fd, 200, "OK", response);
}

static void admin_remove_connection(uint64_t id) {
    size_t i;
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i)
        if (g_owned_connections[i].active && g_owned_connections[i].id == id) {
            g_owned_connections[i].active = 0;
            break;
        }
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i)
        if (g_admin_connections[i].active && g_admin_connections[i].id == id) g_admin_connections[i].active = 0;
    for (i = 0; i < BRIDGE_MAX_OWNED_STATEMENTS; ++i)
        if (g_owned_statements[i].active && g_owned_statements[i].parent_id == id)
            g_owned_statements[i].active = 0;
    pthread_mutex_unlock(&g_ownership_mutex);
}

static void admin_close_connection(int fd, const char *path) {
    const char prefix[] = "/admin/connections/";
    const char suffix[] = "/close";
    const char *p = path + sizeof(prefix) - 1;
    char number[32], err[512] = {0};
    size_t n;
    char *end = NULL;
    unsigned long long parsed;
    if (strncmp(path, prefix, sizeof(prefix) - 1) != 0) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    n = strlen(p);
    if (n <= sizeof(suffix) - 1 || strcmp(p + n - (sizeof(suffix) - 1), suffix) != 0) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    n -= sizeof(suffix) - 1;
    if (n == 0 || n >= sizeof(number)) {
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-dbid\"}"); return;
    }
    memcpy(number, p, n); number[n] = '\0';
    errno = 0; parsed = strtoull(number, &end, 10);
    if (errno || end == number || *end || parsed == 0) {
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-dbid\"}"); return;
    }
    pthread_mutex_lock(&g_admin_bulk_mutex);
    if (flat_dbmar_manager_close(&g_manager, (uint64_t)parsed, err, sizeof(err)) != 0) {
        pthread_mutex_unlock(&g_admin_bulk_mutex);
        reply_error_detail(fd, 404, "Not Found", "admin-close-failed", err); return;
    }
    admin_remove_connection((uint64_t)parsed);
    pthread_mutex_unlock(&g_admin_bulk_mutex);
    reply(fd, 200, "OK", "{\"ok\":true,\"closed\":true}");
}


static void admin_create_connection(int fd, const char *headers, int header_end_pos, size_t header_used) {
    char body[BRIDGE_MAX_BODY + 1], dsn[BRIDGE_MAX_BODY + 1], err[1024] = {0}, response[160];
    char *cl = strstr(headers, "\r\nContent-Length:");
    size_t content_len = 0, body_len = 0; uint64_t id = 0; unsigned i; int rc;
    if (!cl) { reply(fd, 411, "Length Required", "{\"ok\":false,\"error\":\"content-length-required\"}"); return; }
    cl += 17; while (*cl == ' ' || *cl == '\t') ++cl;
    { char *ep; unsigned long v = strtoul(cl, &ep, 10); if (ep == cl || v > BRIDGE_MAX_BODY) { reply(fd, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"body-too-large\"}"); return; } content_len = (size_t)v; }
    { size_t already = header_used - (size_t)header_end_pos; if (already > content_len) already = content_len;
      if (already) memcpy(body, headers + header_end_pos, already);
      body_len = already;
      while (body_len < content_len) { ssize_t n = recv(fd, body + body_len, content_len - body_len, 0); if (n < 0) { if (errno == EINTR) continue; return; } if (!n) return; body_len += (size_t)n; }
      body[body_len] = '\0'; }
    if (json_string(body, "dsn", dsn, sizeof(dsn)) != 0 || !dsn[0]) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dsn\"}"); return; }
    pthread_mutex_lock(&g_admin_bulk_mutex);
    pthread_mutex_lock(&g_ownership_mutex);
    for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS && g_admin_connections[i].active; ++i) { }
    pthread_mutex_unlock(&g_ownership_mutex);
    if (i == BRIDGE_MAX_OWNED_CONNECTIONS) { pthread_mutex_unlock(&g_admin_bulk_mutex); reply(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"admin-connection-capacity\"}"); return; }
    rc = flat_dbmar_manager_open(&g_manager, dsn, &id, err, sizeof(err));
    if (rc != 0) { pthread_mutex_unlock(&g_admin_bulk_mutex); reply_error_detail(fd, 400, "Bad Request", "admin-open-failed", err); return; }
    pthread_mutex_lock(&g_ownership_mutex);
    g_admin_connections[i].id = id; g_admin_connections[i].parent_id = 0;
    g_admin_connections[i].last_activity_ms = bridge_monotonic_ms(); g_admin_connections[i].session_slot = 0; g_admin_connections[i].active = 1;
    pthread_mutex_unlock(&g_ownership_mutex);
    pthread_mutex_unlock(&g_admin_bulk_mutex);
    snprintf(response, sizeof(response), "{\"ok\":true,\"dbid\":\"%" PRIu64 "\",\"type\":\"admin\"}", id);
    reply(fd, 200, "OK", response);
}

static void admin_query(int fd, const char *path, const char *headers, int header_end_pos,
                        size_t header_used) {
    const char prefix[] = "/admin/connections/", suffix[] = "/query";
    const char *p = path + sizeof(prefix) - 1; size_t pn = strlen(p), content_len = 0, body_len = 0;
    char number[32], body[BRIDGE_MAX_BODY + 1], sql[BRIDGE_MAX_BODY + 1], err[1024] = {0};
    char *cl = strstr(headers, "\r\nContent-Length:"); char *response;
    uint64_t id; char *endp; unsigned long long parsed; int max_rows = 100;
    const size_t response_cap = 1024u * 1024u;
    if (pn <= sizeof(suffix)-1 || strcmp(p + pn - (sizeof(suffix)-1), suffix) != 0) {
        reply(fd,404,"Not Found","{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    pn -= sizeof(suffix)-1;
    if (!pn || pn >= sizeof(number)) { reply(fd,400,"Bad Request","{\"ok\":false,\"error\":\"invalid-dbid\"}"); return; }
    memcpy(number,p,pn); number[pn]='\0'; errno=0; parsed=strtoull(number,&endp,10);
    if (errno || endp==number || *endp || !parsed) { reply(fd,400,"Bad Request","{\"ok\":false,\"error\":\"invalid-dbid\"}"); return; }
    id=(uint64_t)parsed;
    if (!cl) { reply(fd,411,"Length Required","{\"ok\":false,\"error\":\"content-length-required\"}"); return; }
    cl += 17; while (*cl==' ' || *cl=='\t') ++cl;
    { char *ep; unsigned long v=strtoul(cl,&ep,10); if(ep==cl || v>BRIDGE_MAX_BODY) { reply(fd,413,"Payload Too Large","{\"ok\":false,\"error\":\"body-too-large\"}"); return; } content_len=(size_t)v; }
    { size_t already=header_used-(size_t)header_end_pos; if(already>content_len) already=content_len;
      if (already) memcpy(body, headers + header_end_pos, already);
      body_len = already;
      while(body_len<content_len) { ssize_t n=recv(fd,body+body_len,content_len-body_len,0); if(n<0){if(errno==EINTR)continue;return;} if(!n)return; body_len+=(size_t)n; }
      body[body_len]='\0'; }
    if (json_string(body,"sql",sql,sizeof(sql))!=0 || !sql[0]) { reply(fd,400,"Bad Request","{\"ok\":false,\"error\":\"missing-sql\"}"); return; }
    if (strstr(body,"\"maxRows\"") && json_int(body,"maxRows",&max_rows)!=0) { reply(fd,400,"Bad Request","{\"ok\":false,\"error\":\"invalid-maxRows\"}"); return; }
    response=(char*)malloc(response_cap);
    if(!response) { reply(fd,503,"Service Unavailable","{\"ok\":false,\"error\":\"out-of-memory\"}"); return; }
    if(flat_dbmar_manager_query_json(&g_manager,id,sql,(unsigned int)max_rows,response,response_cap,err,sizeof(err))!=0) {
        free(response); reply_error_detail(fd,400,"Bad Request","dbmar-query-failed",err); return;
    }
    owner_touch(g_owned_connections,BRIDGE_MAX_OWNED_CONNECTIONS,id);
    owner_touch(g_admin_connections,BRIDGE_MAX_OWNED_CONNECTIONS,id);
    reply(fd,200,"OK",response); free(response);
}

static int admin_confirmation_matches(const char *headers) {
    const char *p = headers;
    while ((p = strstr(p, "\r\n")) != NULL) {
        p += 2;
        if (strncasecmp(p, "X-DBMAR-Confirm:", 16) == 0) {
            const char *v = p + 16;
            while (*v == ' ' || *v == '\t') ++v;
            return strncmp(v, "CLOSE-ALL", 9) == 0 && (v[9] == '\r' || v[9] == '\0');
        }
    }
    return 0;
}

static void admin_close_all(int fd, const char *headers) {
    unsigned int closed = 0;
    char err[512] = {0}, response[160];
    if (!admin_confirmation_matches(headers)) {
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"confirmation-required\",\"required\":\"CLOSE-ALL\"}");
        return;
    }
    pthread_mutex_lock(&g_admin_bulk_mutex);
    if (flat_dbmar_manager_close_all(&g_manager, &closed, err, sizeof(err)) != 0) {
        pthread_mutex_unlock(&g_admin_bulk_mutex);
        reply_error_detail(fd, 500, "Internal Server Error", "admin-close-all-failed", err);
        return;
    }
    pthread_mutex_lock(&g_ownership_mutex);
    {
        unsigned int i;
        for (i = 0; i < BRIDGE_MAX_OWNED_CONNECTIONS; ++i) { g_owned_connections[i].active = 0; g_admin_connections[i].active = 0; }
        for (i = 0; i < BRIDGE_MAX_OWNED_STATEMENTS; ++i) g_owned_statements[i].active = 0;
    }
    pthread_mutex_unlock(&g_ownership_mutex);
    pthread_mutex_unlock(&g_admin_bulk_mutex);
    snprintf(response, sizeof(response), "{\"ok\":true,\"closed\":%u}", closed);
    reply(fd, 200, "OK", response);
}

static void handle_client(int fd, const char *token, const char *admin_token) {
    char headers[BRIDGE_MAX_HEADER + 1], body[BRIDGE_MAX_BODY + 1];
    size_t used = 0, body_len = 0; int end = 0; char method[8] = {0}, path[128] = {0};
    size_t content_len = 0; const char *cl;
    while (used < BRIDGE_MAX_HEADER && !end) {
        ssize_t n = recv(fd, headers + used, BRIDGE_MAX_HEADER - used, 0);
        if (n < 0) { if (errno == EINTR) continue; return; }
        if (n == 0) return;
        used += (size_t)n; headers[used] = '\0'; end = header_end(headers, used);
    }
    g_reply_cors_origin[0] = '\0';
    if (!end) { reply(fd, 431, "Request Header Fields Too Large", "{\"ok\":false,\"error\":\"headers-too-large\"}"); return; }
    if (sscanf(headers, "%7s %127s", method, path) != 2) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"bad-request\"}"); return; }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/health") == 0) {
        reply(fd, 200, "OK", "{\"service\":\"dbmar-bridge\",\"protocol\":1,\"state\":\"ready\"}"); return;
    }
    if (strncmp(path, "/admin/", 7) == 0) {
        char origin[256] = {0}, requested_method[32] = {0}, requested_headers[256] = {0};
        int have_origin = header_value(headers, "Origin", origin, sizeof(origin));
        if (have_origin < 0 || (have_origin > 0 && (!g_admin_origin || strcmp(origin, g_admin_origin) != 0))) {
            reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"origin-not-allowed\"}"); return;
        }
        if (have_origin > 0) memcpy(g_reply_cors_origin, origin, strlen(origin) + 1);
        if (strcmp(method, "OPTIONS") == 0) {
            int hm = header_value(headers, "Access-Control-Request-Method", requested_method, sizeof(requested_method));
            int hh = header_value(headers, "Access-Control-Request-Headers", requested_headers, sizeof(requested_headers));
            if (have_origin <= 0 || hm <= 0 || (strcmp(requested_method, "GET") != 0 && strcmp(requested_method, "POST") != 0) ||
                (hh > 0 && !allowed_cors_headers(requested_headers))) {
                reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"preflight-not-allowed\"}"); return;
            }
            { char response[768]; int rn = snprintf(response, sizeof(response), "HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: %s\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\nAccess-Control-Allow-Headers: Authorization, Content-Type, X-DBMAR-Confirm\r\nAccess-Control-Max-Age: 600\r\nVary: Origin\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", origin);
              if (rn > 0 && (size_t)rn < sizeof(response)) {
                  (void)send_all(fd, response, (size_t)rn);
              }
              return;
            }
        }
        if (strcmp(method, "OPTIONS") == 0) { reply(fd, 405, "Method Not Allowed", "{\"ok\":false,\"error\":\"method-not-allowed\"}"); return; }
        if (!admin_token || !*admin_token) {
            reply(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"admin-auth-not-configured\"}"); return;
        }
        if (!token_matches(headers, admin_token)) {
            reply(fd, 401, "Unauthorized", "{\"ok\":false,\"error\":\"admin-unauthorized\"}"); return;
        }
    } else if (!token_matches(headers, token)) {
        reply(fd, 401, "Unauthorized", "{\"ok\":false,\"error\":\"unauthorized\"}"); return;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/admin/status") == 0) {
        unsigned sessions, connections, statements; char status[256];
        admin_counts(&sessions, &connections, &statements);
        snprintf(status, sizeof(status), "{\"ok\":true,\"state\":\"ready\",\"activeSessions\":%u,\"activeConnections\":%u,\"activeStatements\":%u}", sessions, connections, statements);
        reply(fd, 200, "OK", status); return;
    }
    if (strcmp(method, "POST") == 0 && strcmp(path, "/admin/connections/admin") == 0) { admin_create_connection(fd, headers, end, used); return; }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/admin/connections") == 0) { admin_connections(fd); return; }
    if (strcmp(method, "GET") == 0 && strncmp(path, "/admin/connections/", 19) == 0) { admin_connection_detail(fd, path); return; }
    if (strcmp(method, "POST") == 0 && strncmp(path, "/admin/connections/", 19) == 0 && strstr(path, "/query") != NULL) { admin_query(fd, path, headers, end, used); return; }
    if (strcmp(method, "POST") == 0 && strcmp(path, "/admin/connections/close-all") == 0) { admin_close_all(fd, headers); return; }
    if (strcmp(method, "POST") == 0 && strncmp(path, "/admin/connections/", 19) == 0) {
        admin_close_connection(fd, path); return;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/admin/stats") == 0) {
        unsigned sessions, connections, statements; char stats[256];
        admin_counts(&sessions, &connections, &statements);
        snprintf(stats, sizeof(stats), "{\"ok\":true,\"sessions\":%u,\"connections\":%u,\"statements\":%u}", sessions, connections, statements);
        reply(fd, 200, "OK", stats); return;
    }
    if (strcmp(method, "POST") != 0 || strcmp(path, "/v1") != 0) {
        reply(fd, 404, "Not Found", "{\"ok\":false,\"error\":\"not-found\"}"); return;
    }
    cl = headers;
    while (*cl && strncasecmp(cl, "\r\nContent-Length:", 17) != 0) ++cl;
    if (!*cl) cl = NULL;
    if (!cl) { reply(fd, 411, "Length Required", "{\"ok\":false,\"error\":\"content-length-required\"}"); return; }
    cl += 17; while (*cl == ' ' || *cl == '\t') ++cl;
    { char *ep; unsigned long v = strtoul(cl, &ep, 10); if (ep == cl || v > BRIDGE_MAX_BODY) { reply(fd, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"body-too-large\"}"); return; } content_len = (size_t)v; }
    /* Preserve any body bytes already read after the header terminator. */
    {
        size_t already = used - (size_t)end;
        if (already > content_len) already = content_len;
        if (already) memcpy(body, headers + end, already);
        body_len = already;
        while (body_len < content_len) {
            ssize_t n = recv(fd, body + body_len, content_len - body_len, 0);
            if (n < 0) { if (errno == EINTR) continue; return; }
            if (n == 0) return;
            body_len += (size_t)n;
        }
        body[body_len] = '\0';
    }
    {
        char op[16], value[BRIDGE_MAX_BODY + 1], err[1024] = {0}, out[1400];
        uint64_t id; int rc;
        unsigned owner;
        char session[64];
        if (json_string(body, "op", op, sizeof(op)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-json-op\"}"); return; }
        if (strcmp(op, "hello") == 0) {
            char sid[33], hello[128];
            if (create_session(sid) < 0) { reply(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"session-capacity\"}"); return; }
            snprintf(hello, sizeof(hello), "{\"ok\":true,\"session\":\"%s\"}", sid);
            reply(fd, 200, "OK", hello); return;
        }
        if (json_string(body, "session", session, sizeof(session)) != 0 || strlen(session) != 32 || (owner = (unsigned)session_slot(session)) >= BRIDGE_MAX_SESSIONS) {
            reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid-session\"}"); return;
        }
        if (strcmp(op, "logout") == 0) {
            if (close_session_resources(owner) != 0) { reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"invalid-session\"}"); return; }
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        if (strcmp(op, "open") == 0) {
            if (json_string(body, "dsn", value, sizeof(value)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dsn\"}"); return; }
            pthread_mutex_lock(&g_admin_bulk_mutex);
            rc = flat_dbmar_manager_open(&g_manager, value, &id, err, sizeof(err));
            if (rc != 0) { pthread_mutex_unlock(&g_admin_bulk_mutex); reply_error_detail(fd, 400, "Bad Request", "dbmar-open-failed", err); return; }
            if (owner_add(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id, 0, owner, session) != 0) {
                (void)flat_dbmar_manager_close(&g_manager, id, err, sizeof(err));
                pthread_mutex_unlock(&g_admin_bulk_mutex);
                reply(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"connection-owner-capacity\"}"); return;
            }
            pthread_mutex_unlock(&g_admin_bulk_mutex);
            snprintf(out, sizeof(out), "{\"ok\":true,\"dbid\":\"%" PRIu64 "\"}", id); reply_json(fd, 200, "OK", out); return;
        }
        if (strcmp(op, "close") == 0) {
            if (json_u64(body, "dbid", &id) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dbid\"}"); return; }
            if (owner_status(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id, owner) == 0) { reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            rc = flat_dbmar_manager_close(&g_manager, id, err, sizeof(err));
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-close-failed", err); return; }
            owner_remove(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id);
            owner_remove_connection_statements(id);
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        if (strcmp(op, "exec") == 0) {
            if (json_u64(body, "dbid", &id) != 0 || json_string(body, "sql", value, sizeof(value)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dbid-or-sql\"}"); return; }
            if (!(owner_status(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id, owner) == 1)) { reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            rc = flat_dbmar_manager_exec(&g_manager, id, value, err, sizeof(err));
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-exec-failed", err); return; }
            owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id);
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        if (strcmp(op, "prepare") == 0) {
            uint64_t sid = 0;
            if (json_u64(body, "dbid", &id) != 0 || json_string(body, "sql", value, sizeof(value)) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-dbid-or-sql\"}"); return; }
            if (!(owner_status(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id, owner) == 1)) { reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            rc = flat_dbmar_manager_prepare(&g_manager, id, value, &sid, err, sizeof(err));
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-prepare-failed", err); return; }
            owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id);
            if (owner_add(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid, id, owner, session) != 0) {
                (void)flat_dbmar_manager_finalize(&g_manager, sid, err, sizeof(err));
                reply(fd, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"statement-owner-capacity\"}"); return;
            }
            snprintf(out, sizeof(out), "{\"ok\":true,\"stmtid\":\"%" PRIu64 "\"}", sid); reply(fd, 200, "OK", out); return;
        }
        if (strcmp(op, "bind") == 0) {
            uint64_t sid, parent_id; int index; char raw[BRIDGE_MAX_BODY + 1];
            FlatStringPool *pool = flat_pool_create(); FlatCollectionPool *coll = flat_coll_create(); FlatValue v;
            if (!pool || !coll || json_u64(body, "stmtid", &sid) != 0 || json_int(body, "index", &index) != 0 || json_raw_value(body, "value", raw, sizeof(raw)) != 0 || json_parse_bind_value(raw, &v, pool, coll) != 0) {
                if (pool) flat_pool_destroy(pool);
                if (coll) flat_coll_destroy(coll);
                reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-bind-request\"}"); return;
            }
            if (owner_status(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid, owner) == 0) { flat_pool_destroy(pool); flat_coll_destroy(coll); reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            parent_id = owner_parent(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid);
            rc = flat_dbmar_manager_bind(&g_manager, sid, index, &v, pool, err, sizeof(err));
            flat_pool_destroy(pool); flat_coll_destroy(coll);
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-bind-failed", err); return; }
            if (parent_id) owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, parent_id);
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        if (strcmp(op, "step") == 0) {
            uint64_t sid, parent_id; int has_row = 0, count = 0, i; size_t used_out = 0;
            char response[BRIDGE_MAX_BODY + 1]; FlatStringPool *pool = flat_pool_create();
            if (!pool || json_u64(body, "stmtid", &sid) != 0) { if (pool) flat_pool_destroy(pool); reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-stmtid\"}"); return; }
            if (owner_status(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid, owner) == 0) { flat_pool_destroy(pool); reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            parent_id = owner_parent(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid);
            rc = flat_dbmar_manager_step(&g_manager, sid, &has_row, err, sizeof(err));
            if (rc == 0 && has_row) rc = flat_dbmar_manager_column_count(&g_manager, sid, &count, err, sizeof(err));
            if (rc != 0) { flat_pool_destroy(pool); reply_error_detail(fd, 400, "Bad Request", "dbmar-step-failed", err); return; }
            used_out = (size_t)snprintf(response, sizeof(response), "{\"ok\":true,\"hasRow\":%s,\"columns\":[", has_row ? "true" : "false");
            for (i = 0; has_row && i < count; ++i) {
                FlatValue col; char json_col[8192];
                if (flat_dbmar_manager_column(&g_manager, sid, i, &col, pool, err, sizeof(err)) != 0 || flat_json_stringify(&col, pool, NULL, json_col, sizeof(json_col)) != 0) { rc = -1; break; }
                if (i) response[used_out++] = ',';
                { size_t len = strlen(json_col); if (used_out + len + 4 >= sizeof(response)) { rc = -1; break; } memcpy(response + used_out, json_col, len); used_out += len; }
            }
            flat_pool_destroy(pool);
            if (rc != 0 || used_out + 3 >= sizeof(response)) { reply(fd, 500, "Internal Server Error", "{\"ok\":false,\"error\":\"row-serialization-failed\"}"); return; }
            if (parent_id) owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, parent_id);
            response[used_out++] = ']'; response[used_out++] = '}'; response[used_out] = '\0'; reply(fd, 200, "OK", response); return;
        }
        /* Stage1093: expose the remaining DBMAR metadata/counter operations.
         * Values are serialized with FlatL's JSON codec so the WASM client
         * receives the same scalar/array representation as Native DBMAR. */
        if (strcmp(op, "columnCount") == 0 || strcmp(op, "column") == 0 ||
            strcmp(op, "columnName") == 0 || strcmp(op, "columnNames") == 0 ||
            strcmp(op, "row") == 0 || strcmp(op, "rowObj") == 0) {
            uint64_t sid; int index = 0, count = 0; FlatStringPool *pool = flat_pool_create();
            FlatCollectionPool *coll = flat_coll_create(); FlatValue result; char json[BRIDGE_MAX_BODY + 1];
            if (!pool || !coll || json_u64(body, "stmtid", &sid) != 0 ||
                ((strcmp(op, "column") == 0 || strcmp(op, "columnName") == 0) &&
                 json_column_index(body, "index", &index) != 0)) {
                if (pool) flat_pool_destroy(pool);
                if (coll) flat_coll_destroy(coll);
                reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid-statement-request\"}"); return;
            }
            if (owner_status(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid, owner) == 0) {
                flat_pool_destroy(pool); flat_coll_destroy(coll);
                reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return;
            }
            if (strcmp(op, "columnCount") == 0) rc = flat_dbmar_manager_column_count(&g_manager, sid, &count, err, sizeof(err));
            else if (strcmp(op, "column") == 0) rc = flat_dbmar_manager_column(&g_manager, sid, index, &result, pool, err, sizeof(err));
            else if (strcmp(op, "columnName") == 0) rc = flat_dbmar_manager_column_name(&g_manager, sid, index, &result, pool, err, sizeof(err));
            else if (strcmp(op, "columnNames") == 0) rc = flat_dbmar_manager_column_names(&g_manager, sid, coll, pool, &result, err, sizeof(err));
            else if (strcmp(op, "row") == 0) rc = flat_dbmar_manager_row(&g_manager, sid, coll, pool, &result, err, sizeof(err));
            else rc = flat_dbmar_manager_row_obj(&g_manager, sid, coll, pool, &result, err, sizeof(err));
            if (rc == 0 && strcmp(op, "columnCount") == 0) snprintf(json, sizeof(json), "{\"ok\":true,\"value\":%d}", count);
            else if (rc == 0 && flat_json_stringify(&result, pool, coll, json, sizeof(json)) == 0) {
                size_t value_len = strlen(json);
                static const char prefix[] = "{\"ok\":true,\"value\":";
                if (sizeof(prefix) - 1 + value_len + 1 >= sizeof(json)) rc = -1;
                else {
                    memmove(json + sizeof(prefix) - 1, json, value_len + 1);
                    memcpy(json, prefix, sizeof(prefix) - 1);
                    json[sizeof(prefix) - 1 + value_len] = '}';
                    json[sizeof(prefix) + value_len] = '\0';
                }
            } else rc = -1;
            flat_pool_destroy(pool); flat_coll_destroy(coll);
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-metadata-failed", err); return; }
            owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS,
                        owner_parent(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid));
            reply_json(fd, 200, "OK", json); return;
        }
        if (strcmp(op, "affectedRows") == 0 || strcmp(op, "lastInsertId") == 0) {
            unsigned long long number = 0;
            if (json_u64(body, "dbid", &id) != 0 ||
                owner_status(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, id, owner) != 1) {
                reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return;
            }
            if (strcmp(op, "affectedRows") == 0) rc = flat_dbmar_manager_affected_rows(&g_manager, id, &number, err, sizeof(err));
            else rc = flat_dbmar_manager_last_insert_id(&g_manager, id, &number, err, sizeof(err));
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-counter-failed", err); return; }
            snprintf(out, sizeof(out), "{\"ok\":true,\"value\":\"%llu\"}", number);
            reply(fd, 200, "OK", out); return;
        }
        if (strcmp(op, "finalize") == 0) {
            uint64_t sid, parent_id;
            if (json_u64(body, "stmtid", &sid) != 0) { reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing-stmtid\"}"); return; }
            if (owner_status(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid, owner) == 0) { reply(fd, 403, "Forbidden", "{\"ok\":false,\"error\":\"not-owner\"}"); return; }
            parent_id = owner_parent(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid);
            rc = flat_dbmar_manager_finalize(&g_manager, sid, err, sizeof(err));
            if (rc != 0) { reply_error_detail(fd, 400, "Bad Request", "dbmar-finalize-failed", err); return; }
            owner_remove(g_owned_statements, BRIDGE_MAX_OWNED_STATEMENTS, sid);
            if (parent_id) owner_touch(g_owned_connections, BRIDGE_MAX_OWNED_CONNECTIONS, parent_id);
            reply(fd, 200, "OK", "{\"ok\":true}"); return;
        }
        reply(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"unknown-operation\"}");
    }
}

static void *client_worker(void *arg) {
    BridgeClient *client = (BridgeClient *)arg;
    int fd = client->fd;
    const char *token = client->token;
    const char *admin_token = client->admin_token;
    free(client);
    handle_client(fd, token, admin_token);
    close(fd);
    pthread_mutex_lock(&g_clients_mutex);
    if (g_active_clients) --g_active_clients;
    pthread_cond_broadcast(&g_clients_cond);
    pthread_mutex_unlock(&g_clients_mutex);
    return NULL;
}

int main(int argc, char **argv) {
    unsigned long port = BRIDGE_DEFAULT_PORT;
    const char *bind_host = getenv("FLAT_DBMAR_BRIDGE_BIND");
    const char *port_env = getenv("FLAT_DBMAR_BRIDGE_PORT");
    g_admin_origin = getenv("FLAT_DBMAR_BRIDGE_ADMIN_ORIGIN");
    const char *token = getenv("FLAT_DBMAR_BRIDGE_TOKEN");
    const char *admin_token = getenv("FLAT_DBMAR_BRIDGE_ADMIN_TOKEN");
    int server = -1, one = 1, bound = 0;
    struct addrinfo hints, *addresses = NULL, *ai;
    char service[16];
    if (argc > 2 || !token || !*token) {
        fprintf(stderr, "usage: FLAT_DBMAR_BRIDGE_TOKEN=<secret> FLAT_DBMAR_BRIDGE_ADMIN_TOKEN=<secret> FLAT_DBMAR_BRIDGE_BIND=<address> FLAT_DBMAR_BRIDGE_PORT=<port> %s [port]\n", argv[0]); return 2;
    }
    if (!bind_host || !*bind_host) bind_host = "127.0.0.1";
    if (port_env && *port_env) { char *end = NULL; unsigned long v = strtoul(port_env, &end, 10); if (!end || *end || v < 1 || v > 65535) { fprintf(stderr, "invalid FLAT_DBMAR_BRIDGE_PORT\n"); return 2; } port = v; }
    /* Preserve the original positional-port override for existing scripts. */
    if (argc == 2) { char *end = NULL; port = strtoul(argv[1], &end, 10); if (!end || *end || port < 1 || port > 65535) { fprintf(stderr, "invalid port\n"); return 2; } }
    if (flat_dbmar_manager_init(&g_manager) != 0) { fprintf(stderr, "DBMAR manager init failed\n"); return 1; }
    signal(SIGINT, on_signal); signal(SIGTERM, on_signal); signal(SIGPIPE, SIG_IGN);
    memset(&hints, 0, sizeof(hints)); hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM; hints.ai_flags = AI_PASSIVE;
    snprintf(service, sizeof(service), "%lu", port);
    if (getaddrinfo(bind_host, service, &hints, &addresses) != 0) { fprintf(stderr, "unable to resolve bridge bind address: %s\n", bind_host); flat_dbmar_manager_destroy(&g_manager); return 1; }
    for (ai = addresses; ai; ai = ai->ai_next) {
        server = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (server < 0) continue;
        (void)setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(server, ai->ai_addr, ai->ai_addrlen) == 0) { bound = 1; break; }
        close(server); server = -1;
    }
    freeaddrinfo(addresses);
    if (!bound || listen(server, 16) != 0) { perror("bind/listen"); if (server >= 0) close(server); flat_dbmar_manager_destroy(&g_manager); return 1; }
    g_server_fd = server;
    printf("DBMAR bridge listening on %s:%lu (protocol v1)\n", bind_host, port); fflush(stdout);
    while (!g_stop) {
        int client = accept(server, NULL, NULL);
        if (client < 0) { if (errno == EINTR) continue; if (g_stop) break; perror("accept"); break; }
        BridgeClient *ctx = (BridgeClient *)malloc(sizeof(*ctx));
        pthread_t thread;
        if (!ctx) { close(client); continue; }
        ctx->fd = client; ctx->token = token; ctx->admin_token = admin_token;
        pthread_mutex_lock(&g_clients_mutex); ++g_active_clients; pthread_mutex_unlock(&g_clients_mutex);
        if (pthread_create(&thread, NULL, client_worker, ctx) != 0) {
            close(client); free(ctx);
            pthread_mutex_lock(&g_clients_mutex); --g_active_clients; pthread_cond_broadcast(&g_clients_cond); pthread_mutex_unlock(&g_clients_mutex);
            continue;
        }
        (void)pthread_detach(thread);
    }
    g_server_fd = -1; close(server);
    pthread_mutex_lock(&g_clients_mutex);
    while (g_active_clients) pthread_cond_wait(&g_clients_cond, &g_clients_mutex);
    pthread_mutex_unlock(&g_clients_mutex);
    flat_dbmar_manager_destroy(&g_manager); return 0;
}
