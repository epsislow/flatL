#include "flat_dbmar_wasm.h"
#include "flat_http_transport.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DBMAR_WASM_DEFAULT_TIMEOUT 15000L
#define DBMAR_WASM_DEFAULT_BODY (4u * 1024u * 1024u)
#define DBMAR_WASM_MAX_HANDLES 1024u

struct FlatDbmarWasm {
    char *url;
    char *token;
    char session[33];
    long timeout_ms;
    size_t max_response_bytes;
    int logged_in;
    int session_invalid;
    FlatDbmarWasmHandle handles[DBMAR_WASM_MAX_HANDLES];
    size_t handle_count;
    uint32_t next_local_id;
};

static char *dup_text(const char *s) {
    size_t n; char *p;
    if (!s) return NULL;
    n = strlen(s); p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static void set_error(FlatDbmarWasmError *e, long status, const char *message) {
    if (!e) return;
    e->http_status = status;
    snprintf(e->error, sizeof e->error, "%s", message ? message : "DBMAR WASM request failed");
}

typedef struct {
    const char *p;
    const char *end;
    unsigned depth;
} JsonScan;

static void json_ws(JsonScan *s) {
    while (s->p < s->end && (*s->p == ' ' || *s->p == '\t' ||
           *s->p == '\r' || *s->p == '\n')) ++s->p;
}

static int json_string(JsonScan *s, const char **value, size_t *value_len) {
    const char *begin;
    if (s->p >= s->end || *s->p != '"') return 0;
    begin = ++s->p;
    while (s->p < s->end) {
        unsigned char ch = (unsigned char)*s->p++;
        if (ch == '"') {
            if (value) *value = begin;
            if (value_len) *value_len = (size_t)((s->p - 1) - begin);
            return 1;
        }
        if (ch < 0x20) return 0;
        if (ch == '\\') {
            unsigned i;
            if (s->p >= s->end) return 0;
            ch = (unsigned char)*s->p++;
            if (ch == '"' || ch == '\\' || ch == '/' || ch == 'b' ||
                ch == 'f' || ch == 'n' || ch == 'r' || ch == 't') continue;
            if (ch != 'u' || (size_t)(s->end - s->p) < 4) return 0;
            for (i = 0; i < 4; ++i) {
                unsigned char h = (unsigned char)*s->p++;
                if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') ||
                      (h >= 'A' && h <= 'F'))) return 0;
            }
        }
    }
    return 0;
}

static int json_value(JsonScan *s);

static int json_compound(JsonScan *s, char open, char close) {
    if (s->p >= s->end || *s->p++ != open || ++s->depth > 64) return 0;
    json_ws(s);
    if (s->p < s->end && *s->p == close) { ++s->p; --s->depth; return 1; }
    for (;;) {
        if (open == '{') {
            if (!json_string(s, NULL, NULL)) return 0;
            json_ws(s);
            if (s->p >= s->end || *s->p++ != ':') return 0;
            json_ws(s);
        }
        if (!json_value(s)) return 0;
        json_ws(s);
        if (s->p >= s->end) return 0;
        if (*s->p == close) { ++s->p; --s->depth; return 1; }
        if (*s->p++ != ',') return 0;
        json_ws(s);
    }
}

static int json_number(JsonScan *s) {
    const char *p = s->p;
    if (p < s->end && *p == '-') ++p;
    if (p >= s->end) return 0;
    if (*p == '0') ++p;
    else {
        if (*p < '1' || *p > '9') return 0;
        while (p < s->end && *p >= '0' && *p <= '9') ++p;
    }
    if (p < s->end && *p == '.') {
        ++p; if (p >= s->end || *p < '0' || *p > '9') return 0;
        while (p < s->end && *p >= '0' && *p <= '9') ++p;
    }
    if (p < s->end && (*p == 'e' || *p == 'E')) {
        ++p; if (p < s->end && (*p == '+' || *p == '-')) ++p;
        if (p >= s->end || *p < '0' || *p > '9') return 0;
        while (p < s->end && *p >= '0' && *p <= '9') ++p;
    }
    s->p = p; return 1;
}

static int json_value(JsonScan *s) {
    json_ws(s);
    if (s->p >= s->end) return 0;
    if (*s->p == '"') return json_string(s, NULL, NULL);
    if (*s->p == '{') return json_compound(s, '{', '}');
    if (*s->p == '[') return json_compound(s, '[', ']');
    if (*s->p == '-' || (*s->p >= '0' && *s->p <= '9')) return json_number(s);
    if ((size_t)(s->end - s->p) >= 4 && !memcmp(s->p, "true", 4)) { s->p += 4; return 1; }
    if ((size_t)(s->end - s->p) >= 5 && !memcmp(s->p, "false", 5)) { s->p += 5; return 1; }
    if ((size_t)(s->end - s->p) >= 4 && !memcmp(s->p, "null", 4)) { s->p += 4; return 1; }
    return 0;
}

/* Validate the complete JSON document and require a top-level boolean ok:true.
 * This deliberately rejects nested-only ok fields, trailing garbage and
 * malformed/truncated bodies before any response fields are consumed. */
static int json_response_ok(const char *json, size_t len) {
    JsonScan s;
    int found_ok = 0, ok_value = 0;
    if (!json || !len) return 0;
    s.p = json; s.end = json + len; s.depth = 0;
    json_ws(&s);
    if (s.p >= s.end || *s.p++ != '{') return 0;
    json_ws(&s);
    if (s.p < s.end && *s.p == '}') return 0;
    for (;;) {
        const char *key; size_t key_len;
        if (!json_string(&s, &key, &key_len)) return 0;
        json_ws(&s);
        if (s.p >= s.end || *s.p++ != ':') return 0;
        json_ws(&s);
        if (key_len == 2 && !memcmp(key, "ok", 2)) {
            if (found_ok || (size_t)(s.end - s.p) < 4 || memcmp(s.p, "true", 4)) {
                if (found_ok) return 0;
                ok_value = 0;
            } else ok_value = 1;
            found_ok = 1;
        }
        if (!json_value(&s)) return 0;
        json_ws(&s);
        if (s.p >= s.end) return 0;
        if (*s.p == '}') { ++s.p; break; }
        if (*s.p++ != ',') return 0;
        json_ws(&s);
    }
    json_ws(&s);
    return found_ok && ok_value && s.p == s.end;
}

static int extract_session(const char *json, char out[33]) {
    const char *p = strstr(json, "\"session\"");
    size_t i;
    if (!p) return -1;
    p = strchr(p, ':'); if (!p) return -1; ++p;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != '"') return -1;
    for (i = 0; i < 32; ++i) {
        if (!isxdigit((unsigned char)p[i])) return -1;
        out[i] = p[i];
    }
    if (p[32] != '"') return -1;
    out[32] = '\0'; return 0;
}

static int perform(FlatDbmarWasm *c, const char *body, char **response,
                   FlatDbmarWasmError *error) {
    char auth[1200];
    const char *headers[2];
    FlatHttpRequest req;
    FlatHttpResponse res;
    int rc;
    if (response) *response = NULL;
    if (!c || !body || !response) { set_error(error, 0, "invalid DBMAR WASM request"); return -1; }
    if (c->session_invalid) {
        set_error(error, 403, "DBMAR Bridge session is invalid or expired");
        return -1;
    }
    if (snprintf(auth, sizeof auth, "Authorization: Bearer %s", c->token) >= (int)sizeof auth) {
        set_error(error, 0, "DBMAR Bridge token is too long"); return -1;
    }
    headers[0] = auth; headers[1] = "Content-Type: application/json";
    memset(&req, 0, sizeof req);
    req.method = "POST"; req.url = c->url; req.body = body; req.body_len = strlen(body);
    req.headers = headers; req.header_count = 2; req.timeout_ms = c->timeout_ms;
    req.max_body_bytes = c->max_response_bytes; req.max_redirects = 0;
    rc = flat_http_perform(&req, &res);
    if (rc != 0) {
        set_error(error, res.status, res.error[0] ? res.error : "DBMAR Bridge transport failed");
        flat_http_response_free(&res); return -1;
    }
    if (!res.body || !res.body_len || res.body_len > c->max_response_bytes ||
        strlen(res.body) != res.body_len ||
        res.status < 200 || res.status >= 300 ||
        !json_response_ok(res.body, res.body_len)) {
        if (res.status == 403 && res.body && strstr(res.body, "\"invalid-session\"")) {
            /* A dead Bridge session cannot be repaired by replaying an operation.
             * Do not silently re-authenticate or send later requests with it. */
            c->session_invalid = 1;
            c->logged_in = 0;
            set_error(error, res.status, "DBMAR Bridge session is invalid or expired");
        } else if (res.status >= 200 && res.status < 300 &&
                   (!res.body || !res.body_len || res.body_len > c->max_response_bytes ||
                    strlen(res.body) != res.body_len || !json_response_ok(res.body, res.body_len))) {
            set_error(error, res.status, "DBMAR Bridge returned an invalid, incomplete, or oversized JSON response");
        } else {
            set_error(error, res.status, res.body && res.body[0] ? res.body : "DBMAR Bridge rejected request");
        }
        flat_http_response_free(&res); return -1;
    }
    *response = dup_text(res.body ? res.body : "{}");
    if (!*response) { set_error(error, res.status, "out of memory copying DBMAR Bridge response"); flat_http_response_free(&res); return -1; }
    flat_http_response_free(&res);
    if (error) { error->http_status = 0; error->error[0] = '\0'; }
    return 0;
}

FlatDbmarWasm *flat_dbmar_wasm_create(const char *bridge_url, const char *token,
                                      long timeout_ms, size_t max_response_bytes,
                                      FlatDbmarWasmError *error) {
    FlatDbmarWasm *c; char *reply = NULL; size_t n; char *url;
    static const char hello[] = "{\"op\":\"hello\"}";
    if (!bridge_url || !*bridge_url || !token || !*token) {
        set_error(error, 0, "DBMAR_BRIDGE_URL and DBMAR token are required"); return NULL;
    }
    n = strlen(bridge_url); while (n && bridge_url[n - 1] == '/') --n;
    url = (char *)malloc(n + 4); if (!url) { set_error(error, 0, "out of memory"); return NULL; }
    memcpy(url, bridge_url, n); memcpy(url + n, "/v1", 4);
    c = (FlatDbmarWasm *)calloc(1, sizeof *c);
    if (!c) { free(url); set_error(error, 0, "out of memory"); return NULL; }
    c->url = url; c->token = dup_text(token); c->next_local_id = 1;
    c->timeout_ms = timeout_ms > 0 ? timeout_ms : DBMAR_WASM_DEFAULT_TIMEOUT;
    c->max_response_bytes = max_response_bytes ? max_response_bytes : DBMAR_WASM_DEFAULT_BODY;
    if (!c->token || perform(c, hello, &reply, error) != 0 || extract_session(reply, c->session) != 0) {
        if (reply) free(reply);
        if (error && !error->error[0]) set_error(error, 0, "invalid hello response from DBMAR Bridge");
        free(c->url); free(c->token); free(c); return NULL;
    }
    c->logged_in = 1; free(reply);
    return c;
}

int flat_dbmar_wasm_call(FlatDbmarWasm *c, const char *operation_json,
                         char **response_json, FlatDbmarWasmError *error) {
    char *body; size_t n; const char *close;
    if (!c || !operation_json || !response_json || operation_json[0] != '{') {
        set_error(error, 0, "operation must be a JSON object"); return -1;
    }
    if (!c->logged_in || c->session_invalid) {
        set_error(error, 403, "DBMAR Bridge session is not active; create a new client to reconnect");
        return -1;
    }
    if (strstr(operation_json, "\"session\"")) {
        set_error(error, 0, "operation_json must not provide its own session"); return -1;
    }
    if (strncmp(operation_json, "{\"op\":\"hello\"", 12) == 0) {
        set_error(error, 0, "hello is performed when the connector is created"); return -1;
    }
    close = strrchr(operation_json, '}');
    if (!close) { set_error(error, 0, "unterminated operation JSON"); return -1; }
    n = (size_t)(close - operation_json) + 1;
    body = (char *)malloc(n + 80); if (!body) { set_error(error, 0, "out of memory"); return -1; }
    memcpy(body, operation_json, n - 1);
    snprintf(body + n - 1, 80, ",\"session\":\"%s\"}", c->session);
    { int rc = perform(c, body, response_json, error); free(body); return rc; }
}

void flat_dbmar_wasm_destroy(FlatDbmarWasm *c) {
    char body[96]; char *reply = NULL; FlatDbmarWasmError ignored;
    if (!c) return;

    /* A session cannot be released while it owns remote resources. Drain
     * statements first, then connections, and only then send logout. This is
     * best-effort: continue local teardown even if the Bridge is unreachable. */
    while (c->handle_count) {
        size_t i;
        uint32_t local = 0;
        FlatDbmarWasmHandleKind kind = FLAT_DBMAR_WASM_HANDLE_CONNECTION;
        for (i = 0; i < c->handle_count; ++i) {
            if (c->handles[i].kind == FLAT_DBMAR_WASM_HANDLE_STATEMENT) {
                local = c->handles[i].local_id;
                kind = FLAT_DBMAR_WASM_HANDLE_STATEMENT;
                break;
            }
        }
        if (!local) local = c->handles[0].local_id;
        if (kind == FLAT_DBMAR_WASM_HANDLE_STATEMENT) {
            if (flat_dbmar_wasm_finalize(c, local, &ignored) != 0)
                (void)flat_dbmar_wasm_handle_remove(c, local, kind, &ignored);
        } else {
            if (flat_dbmar_wasm_close(c, local, &ignored) != 0)
                (void)flat_dbmar_wasm_handle_remove(c, local, kind, &ignored);
        }
    }
    if (c->logged_in) {
        snprintf(body, sizeof body, "{\"op\":\"logout\",\"session\":\"%s\"}", c->session);
        (void)perform(c, body, &reply, &ignored); free(reply);
        c->logged_in = 0;
    }
    free(c->url); free(c->token); free(c);
}
void flat_dbmar_wasm_free(void *memory) { free(memory); }
const char *flat_dbmar_wasm_session(const FlatDbmarWasm *c) { return c && c->logged_in ? c->session : NULL; }


static int valid_remote_id(const char *s) {
    size_t i, n;
    if (!s || !(n = strlen(s)) || n >= sizeof(((FlatDbmarWasmHandle *)0)->remote_id)) return 0;
    for (i = 0; i < n; ++i) if (s[i] < '0' || s[i] > '9') return 0;
    /* Reject zero: Bridge manager IDs are generation-safe positive handles. */
    for (i = 0; i < n && s[i] == '0'; ++i) { }
    return i != n;
}

static size_t find_handle(const FlatDbmarWasm *c, uint32_t id) {
    size_t i;
    if (!c || !id) return (size_t)-1;
    for (i = 0; i < c->handle_count; ++i)
        if (c->handles[i].local_id == id) return i;
    return (size_t)-1;
}

int flat_dbmar_wasm_handle_add(FlatDbmarWasm *c, FlatDbmarWasmHandleKind kind,
                               uint32_t parent, const char *remote,
                               uint32_t *local, FlatDbmarWasmError *error) {
    size_t i;
    uint32_t candidate;
    if (!c || !local || !valid_remote_id(remote) ||
        (kind != FLAT_DBMAR_WASM_HANDLE_CONNECTION && kind != FLAT_DBMAR_WASM_HANDLE_STATEMENT) ||
        ((kind == FLAT_DBMAR_WASM_HANDLE_CONNECTION) != (parent == 0))) {
        set_error(error, 0, "invalid DBMAR WASM handle registration"); return -1;
    }
    if (kind == FLAT_DBMAR_WASM_HANDLE_STATEMENT) {
        size_t p = find_handle(c, parent);
        if (p == (size_t)-1 || c->handles[p].kind != FLAT_DBMAR_WASM_HANDLE_CONNECTION) {
            set_error(error, 0, "statement owner connection handle is invalid"); return -1;
        }
    }
    for (i = 0; i < c->handle_count; ++i) {
        if (c->handles[i].kind == kind && strcmp(c->handles[i].remote_id, remote) == 0) {
            set_error(error, 0, "duplicate remote DBMAR handle"); return -1;
        }
    }
    if (c->handle_count >= DBMAR_WASM_MAX_HANDLES) {
        set_error(error, 0, "DBMAR WASM handle capacity reached"); return -1;
    }
    candidate = c->next_local_id;
    if (!candidate) candidate = 1;
    for (;;) {
        if (find_handle(c, candidate) == (size_t)-1) break;
        ++candidate; if (!candidate) candidate = 1;
        if (candidate == c->next_local_id) { set_error(error, 0, "DBMAR WASM local handle space exhausted"); return -1; }
    }
    c->next_local_id = candidate + 1; if (!c->next_local_id) c->next_local_id = 1;
    c->handles[c->handle_count].local_id = candidate;
    c->handles[c->handle_count].parent_local_id = parent;
    c->handles[c->handle_count].kind = kind;
    snprintf(c->handles[c->handle_count].remote_id, sizeof c->handles[c->handle_count].remote_id, "%s", remote);
    ++c->handle_count; *local = candidate;
    if (error) { error->http_status = 0; error->error[0] = 0; }
    return 0;
}

int flat_dbmar_wasm_handle_get(FlatDbmarWasm *c, uint32_t id,
                               FlatDbmarWasmHandleKind kind,
                               FlatDbmarWasmHandle *out, FlatDbmarWasmError *error) {
    size_t i = find_handle(c, id);
    if (i == (size_t)-1 || c->handles[i].kind != kind || !out) {
        set_error(error, 0, "unknown or wrong-kind DBMAR WASM handle"); return -1;
    }
    *out = c->handles[i];
    if (error) { error->http_status = 0; error->error[0] = 0; }
    return 0;
}

int flat_dbmar_wasm_handle_remove(FlatDbmarWasm *c, uint32_t id,
                                  FlatDbmarWasmHandleKind kind, FlatDbmarWasmError *error) {
    size_t i, j;
    i = find_handle(c, id);
    if (i == (size_t)-1 || c->handles[i].kind != kind) {
        set_error(error, 0, "unknown or wrong-kind DBMAR WASM handle"); return -1;
    }
    if (kind == FLAT_DBMAR_WASM_HANDLE_CONNECTION) {
        for (j = 0; j < c->handle_count; ++j) {
            if (c->handles[j].kind == FLAT_DBMAR_WASM_HANDLE_STATEMENT &&
                c->handles[j].parent_local_id == id) {
                set_error(error, 0, "connection still owns DBMAR statements"); return -1;
            }
        }
    }
    if (i + 1 < c->handle_count)
        memmove(&c->handles[i], &c->handles[i + 1], (c->handle_count - i - 1) * sizeof c->handles[0]);
    --c->handle_count;
    if (error) { error->http_status = 0; error->error[0] = 0; }
    return 0;
}

size_t flat_dbmar_wasm_handle_count(const FlatDbmarWasm *c, FlatDbmarWasmHandleKind kind) {
    size_t i, count = 0;
    if (!c) return 0;
    for (i = 0; i < c->handle_count; ++i) if (c->handles[i].kind == kind) ++count;
    return count;
}

/* Stage1097 typed API adapter. Keep remote IDs as decimal text end-to-end. */
static char *json_quote(const char *s) {
    size_t i, n = 2; char *out, *p;
    if (!s) return NULL;
    for (i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        n += (c == '"' || c == '\\' || c == '\b' || c == '\f' || c == '\n' || c == '\r' || c == '\t') ? 2 : (c < 0x20 ? 6 : 1);
    }
    out = (char *)malloc(n + 1); if (!out) return NULL;
    p = out; *p++ = '"';
    for (i = 0; s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { *p++ = '\\'; *p++ = (char)c; }
        else if (c == '\b') { *p++='\\'; *p++='b'; }
        else if (c == '\f') { *p++='\\'; *p++='f'; }
        else if (c == '\n') { *p++='\\'; *p++='n'; }
        else if (c == '\r') { *p++='\\'; *p++='r'; }
        else if (c == '\t') { *p++='\\'; *p++='t'; }
        else if (c < 0x20) { snprintf(p, 7, "\\u%04x", c); p += 6; }
        else *p++ = (char)c;
    }
    *p++ = '"'; *p = 0; return out;
}
static int response_remote_id(const char *json, const char *key, char out[32]) {
    char needle[40]; const char *p; size_t n = 0;
    snprintf(needle, sizeof needle, "\"%s\"", key); p = strstr(json, needle);
    if (!p || !(p = strchr(p, ':'))) return -1;
    ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p++ != '"') return -1;
    while (*p >= '0' && *p <= '9' && n < 31) out[n++] = *p++;
    if (!n || *p != '"') return -1;
    out[n] = 0;
    return 0;
}
static int callf(FlatDbmarWasm *c, FlatDbmarWasmError *e, char **reply,
                 const char *fmt, const char *id, const char *quoted) {
    int n; char *body;
    if (reply) *reply = NULL;
    n = snprintf(NULL, 0, fmt, id ? id : "", quoted ? quoted : "");
    if (n < 0) { set_error(e, 0, "cannot format DBMAR Bridge request"); return -1; }
    body = (char *)malloc((size_t)n + 1); if (!body) { set_error(e, 0, "out of memory"); return -1; }
    snprintf(body, (size_t)n + 1, fmt, id ? id : "", quoted ? quoted : "");
    { int rc = flat_dbmar_wasm_call(c, body, reply, e); free(body); return rc; }
}
int flat_dbmar_wasm_open(FlatDbmarWasm *c, const char *dsn, uint32_t *connection, FlatDbmarWasmError *e) {
    char *q = json_quote(dsn), *r = NULL, remote[32]; uint32_t local; int rc;
    if (!q || !connection) { free(q); set_error(e, 0, "invalid DBMAR open arguments"); return -1; }
    { int n = snprintf(NULL, 0, "{\"op\":\"open\",\"dsn\":%s}", q);
      char *body = n >= 0 ? (char *)malloc((size_t)n + 1) : NULL;
      if (!body) { free(q); set_error(e, 0, "out of memory"); return -1; }
      snprintf(body, (size_t)n + 1, "{\"op\":\"open\",\"dsn\":%s}", q);
      rc = flat_dbmar_wasm_call(c, body, &r, e); free(body); }
    free(q);
    if (rc == 0 && response_remote_id(r, "dbid", remote) != 0) { set_error(e, 0, "Bridge open response has no valid dbid"); rc = -1; }
    if (rc == 0) rc = flat_dbmar_wasm_handle_add(c, FLAT_DBMAR_WASM_HANDLE_CONNECTION, 0, remote, &local, e);
    if (rc == 0) *connection = local;
    free(r);
    return rc;
}
int flat_dbmar_wasm_close(FlatDbmarWasm *c, uint32_t id, FlatDbmarWasmError *e) {
    FlatDbmarWasmHandle h;
    FlatDbmarWasmError first_error;
    char *r = NULL;
    int failed = 0;

    if (flat_dbmar_wasm_handle_get(c, id, FLAT_DBMAR_WASM_HANDLE_CONNECTION, &h, e) != 0)
        return -1;
    memset(&first_error, 0, sizeof first_error);

    /* Native close releases every child locally even when an individual
     * remote finalize fails. Continue draining all children and always try
     * the connection close; logout is the final Bridge-side safety net. */
    for (;;) {
        uint32_t child = 0;
        size_t i;
        FlatDbmarWasmError child_error;
        for (i = 0; i < c->handle_count; ++i) {
            if (c->handles[i].kind == FLAT_DBMAR_WASM_HANDLE_STATEMENT &&
                c->handles[i].parent_local_id == id) {
                child = c->handles[i].local_id;
                break;
            }
        }
        if (!child) break;
        memset(&child_error, 0, sizeof child_error);
        if (flat_dbmar_wasm_finalize(c, child, &child_error) != 0 && !failed) {
            first_error = child_error;
            failed = 1;
        }
        /* Defensive progress guarantee if local registry removal itself fails. */
        if (find_handle(c, child) != (size_t)-1)
            (void)flat_dbmar_wasm_handle_remove(c, child, FLAT_DBMAR_WASM_HANDLE_STATEMENT, NULL);
    }

    {
        FlatDbmarWasmError close_error;
        memset(&close_error, 0, sizeof close_error);
        if (callf(c, &close_error, &r, "{\"op\":\"close\",\"dbid\":%s}", h.remote_id, NULL) != 0 && !failed) {
            first_error = close_error;
            failed = 1;
        }
        free(r);
    }
    /* Local connection identity is invalidated regardless of Bridge outcome. */
    if (flat_dbmar_wasm_handle_remove(c, id, FLAT_DBMAR_WASM_HANDLE_CONNECTION, NULL) != 0) {
        if (!failed) set_error(&first_error, 0, "failed to release local DBMAR connection handle");
        failed = 1;
    }
    if (failed) {
        if (e) *e = first_error;
        return -1;
    }
    if (e) { e->http_status = 0; e->error[0] = 0; }
    return 0;
}
int flat_dbmar_wasm_exec(FlatDbmarWasm *c, uint32_t id, const char *sql, FlatDbmarWasmError *e) {
    FlatDbmarWasmHandle h; char *q, *body, *r = NULL; int n, rc;
    if (flat_dbmar_wasm_handle_get(c,id,FLAT_DBMAR_WASM_HANDLE_CONNECTION,&h,e)!=0) return -1;
    q=json_quote(sql); if(!q) return -1;
    n=snprintf(NULL,0,"{\"op\":\"exec\",\"dbid\":%s,\"sql\":%s}",h.remote_id,q);
    body=(char*)malloc((size_t)n+1); if(!body){free(q);return -1;} snprintf(body,(size_t)n+1,"{\"op\":\"exec\",\"dbid\":%s,\"sql\":%s}",h.remote_id,q); free(q);
    rc=flat_dbmar_wasm_call(c,body,&r,e); free(body); free(r); return rc;
}
int flat_dbmar_wasm_prepare(FlatDbmarWasm *c,uint32_t id,const char *sql,uint32_t *stmt,FlatDbmarWasmError *e) {
    FlatDbmarWasmHandle h; char *q,*body,*r=NULL,remote[32]; int n,rc; uint32_t local;
    if(!stmt || flat_dbmar_wasm_handle_get(c,id,FLAT_DBMAR_WASM_HANDLE_CONNECTION,&h,e)!=0)return -1;
    q=json_quote(sql); if(!q)return -1;
    n=snprintf(NULL,0,"{\"op\":\"prepare\",\"dbid\":%s,\"sql\":%s}",h.remote_id,q);
    body=(char*)malloc((size_t)n+1); if(!body){free(q);return -1;} snprintf(body,(size_t)n+1,"{\"op\":\"prepare\",\"dbid\":%s,\"sql\":%s}",h.remote_id,q);free(q);
    rc=flat_dbmar_wasm_call(c,body,&r,e);free(body);
    if(rc==0 && response_remote_id(r,"stmtid",remote)!=0){set_error(e,0,"Bridge prepare response has no valid stmtid");rc=-1;}
    if(rc==0 && flat_dbmar_wasm_handle_add(c,FLAT_DBMAR_WASM_HANDLE_STATEMENT,id,remote,&local,e)!=0)rc=-1;
    if(rc==0)*stmt=local;
    free(r);
    return rc;
}
int flat_dbmar_wasm_bind_json(FlatDbmarWasm *c,uint32_t id,int index,const char *value,FlatDbmarWasmError *e) {
    FlatDbmarWasmHandle h; char *body,*r=NULL; int n,rc;
    if(index<1 || !value || flat_dbmar_wasm_handle_get(c,id,FLAT_DBMAR_WASM_HANDLE_STATEMENT,&h,e)!=0)return -1;
    n=snprintf(NULL,0,"{\"op\":\"bind\",\"stmtid\":%s,\"index\":%d,\"value\":%s}",h.remote_id,index,value);
    body=(char*)malloc((size_t)n+1);if(!body)return -1;snprintf(body,(size_t)n+1,"{\"op\":\"bind\",\"stmtid\":%s,\"index\":%d,\"value\":%s}",h.remote_id,index,value);
    rc=flat_dbmar_wasm_call(c,body,&r,e);free(body);free(r);return rc;
}
static int statement_call(FlatDbmarWasm *c,uint32_t id,const char *op,int index,int with_index,char **reply,FlatDbmarWasmError *e) {
    FlatDbmarWasmHandle h; char body[160];
    if(flat_dbmar_wasm_handle_get(c,id,FLAT_DBMAR_WASM_HANDLE_STATEMENT,&h,e)!=0)return -1;
    if(with_index)snprintf(body,sizeof body,"{\"op\":\"%s\",\"stmtid\":%s,\"index\":%d}",op,h.remote_id,index);
    else snprintf(body,sizeof body,"{\"op\":\"%s\",\"stmtid\":%s}",op,h.remote_id);
    return flat_dbmar_wasm_call(c,body,reply,e);
}
int flat_dbmar_wasm_step(FlatDbmarWasm *c,uint32_t id,char **r,FlatDbmarWasmError *e){return statement_call(c,id,"step",0,0,r,e);}
int flat_dbmar_wasm_metadata(FlatDbmarWasm *c,uint32_t id,const char *op,int index,char **r,FlatDbmarWasmError *e) {
    if(!op || (strcmp(op,"columnCount")&&strcmp(op,"column")&&strcmp(op,"columnName")&&strcmp(op,"columnNames")&&strcmp(op,"row")&&strcmp(op,"rowObj"))){set_error(e,0,"unsupported DBMAR metadata operation");return -1;}
    return statement_call(c,id,op,index,strcmp(op,"column")==0 || strcmp(op,"columnName")==0,r,e);
}
int flat_dbmar_wasm_finalize(FlatDbmarWasm *c,uint32_t id,FlatDbmarWasmError *e){
    char *r=NULL;
    FlatDbmarWasmError remote_error;
    int rc;
    memset(&remote_error, 0, sizeof remote_error);
    rc=statement_call(c,id,"finalize",0,0,&r,&remote_error);
    free(r);
    /* Match Native mysql_stmt_close semantics: local state is retired even
     * when the remote close reports an error. */
    if(flat_dbmar_wasm_handle_remove(c,id,FLAT_DBMAR_WASM_HANDLE_STATEMENT,NULL)!=0 && rc==0){
        set_error(e,0,"failed to release local DBMAR statement handle");
        return -1;
    }
    if(rc!=0){if(e)*e=remote_error;return -1;}
    if(e){e->http_status=0;e->error[0]=0;}
    return 0;
}
int flat_dbmar_wasm_counter(FlatDbmarWasm *c,uint32_t id,const char *op,char **r,FlatDbmarWasmError *e){FlatDbmarWasmHandle h;char body[160];if(!op||(strcmp(op,"affectedRows")&&strcmp(op,"lastInsertId"))){set_error(e,0,"unsupported DBMAR counter operation");return -1;}if(flat_dbmar_wasm_handle_get(c,id,FLAT_DBMAR_WASM_HANDLE_CONNECTION,&h,e)!=0)return -1;snprintf(body,sizeof body,"{\"op\":\"%s\",\"dbid\":%s}",op,h.remote_id);return flat_dbmar_wasm_call(c,body,r,e);}
