#include "flat_dbmar_wasm.h"
#include "flat_dbmar_backend.h"
#include "flat_http_transport.h"
#include "flat_number.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static char last_body[512u * 1024u];
static char op_log[32][24];
static size_t op_count;
static int http_mode;
static size_t http_calls;
static unsigned prepare_reply_id;
static char prepare_reply[96];
int flat_http_perform(const FlatHttpRequest *req, FlatHttpResponse *out) {
    const char *reply = "{\"ok\":true}";
    ++http_calls;
    if (req->body_len >= sizeof last_body) return -1;
    memcpy(last_body, req->body, req->body_len); last_body[req->body_len] = 0;
    {
        const char *op = strstr(last_body, "\"op\":\"");
        if (op && op_count < sizeof op_log / sizeof op_log[0]) {
            size_t n; op += 6; n = strcspn(op, "\"");
            if (n >= sizeof op_log[0]) n = sizeof op_log[0] - 1;
            memcpy(op_log[op_count], op, n); op_log[op_count][n] = 0; ++op_count;
        }
    }
    if (http_mode == 1 && strstr(last_body, "\"op\":\"hello\"")) {
        memset(out, 0, sizeof *out); out->status = 401;
        out->body = (char *)malloc(36); assert(out->body);
        strcpy(out->body, "{\"ok\":false,\"error\":\"unauthorized\"}");
        out->body_len = strlen(out->body); return 0;
    }
    if (http_mode == 4) {
        memset(out, 0, sizeof *out); out->status = 0;
        snprintf(out->error, sizeof out->error, "connection refused"); return -1;
    }
    if (http_mode == 5 || http_mode == 6) {
        const char *bad = http_mode == 5 ? "{\"payload\":{\"ok\":true}}" : "{\"ok\":true";
        memset(out, 0, sizeof *out); out->status = 200;
        out->body = (char *)malloc(strlen(bad) + 1); assert(out->body);
        strcpy(out->body, bad); out->body_len = strlen(out->body); return 0;
    }
    if (http_mode == 2 && !strstr(last_body, "\"op\":\"hello\"")) {
        memset(out, 0, sizeof *out); out->status = 403;
        out->body = (char *)malloc(48); assert(out->body);
        strcpy(out->body, "{\"ok\":false,\"error\":\"invalid-session\"}");
        out->body_len = strlen(out->body); return 0;
    }
    if (http_mode == 3 && strstr(last_body, "\"op\":\"exec\"")) {
        memset(out, 0, sizeof *out); out->status = 400;
        out->body = (char *)malloc(112); assert(out->body);
        strcpy(out->body, "{\"ok\":false,\"error\":\"dbmar-exec-failed\",\"detail\":\"Unknown column\"}");
        out->body_len = strlen(out->body); return 0;
    }
    if ((http_mode == 7 && strstr(last_body, "\"op\":\"finalize\"")) ||
        (http_mode == 8 && strstr(last_body, "\"op\":\"close\""))) {
        memset(out, 0, sizeof *out); out->status = 500;
        out->body = (char *)malloc(48); assert(out->body);
        strcpy(out->body, "{\"ok\":false,\"error\":\"remote-cleanup-failed\"}");
        out->body_len = strlen(out->body); return 0;
    }
    if (strstr(last_body, "\"op\":\"hello\"")) reply = "{\"ok\":true,\"session\":\"0123456789abcdef0123456789abcdef\"}";
    else if (strstr(last_body, "\"op\":\"open\"")) reply = "{\"ok\":true,\"dbid\":\"18446744073709551615\"}";
    else if (strstr(last_body, "\"op\":\"prepare\"")) {
        snprintf(prepare_reply, sizeof prepare_reply, "{\"ok\":true,\"stmtid\":\"%llu\"}",
                 9223372036854775809ULL + (unsigned long long)prepare_reply_id++);
        reply = prepare_reply;
    }
    else if (strstr(last_body, "\"op\":\"step\"")) reply = "{\"ok\":true,\"hasRow\":true,\"columns\":[7]}";
    else if (strstr(last_body, "\"op\":\"columnCount\"")) reply = "{\"ok\":true,\"value\":1}";
    else if (strstr(last_body, "\"op\":\"column\"")) reply = "{\"ok\":true,\"value\":42}";
    memset(out, 0, sizeof *out); out->status = 200; out->body = (char *)malloc(strlen(reply)+1);
    assert(out->body); strcpy(out->body, reply); out->body_len = strlen(reply); return 0;
}
void flat_http_response_free(FlatHttpResponse *out) { if (out) { free(out->body); memset(out,0,sizeof *out); } }
int main(void) {
    FlatDbmarWasmError e = {0}; FlatDbmarWasm *c;
    uint32_t db = 0, st = 0, stmt = 0; char *r = NULL;
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db\n", &db, &e) == 0 && db);
    assert(strstr(last_body, "\\n"));
    assert(flat_dbmar_wasm_exec(c, db, "CREATE TABLE t(x INT)", &e) == 0);
    assert(flat_dbmar_wasm_prepare(c, db, "SELECT ?", &st, &e) == 0 && st);
    assert(flat_dbmar_wasm_bind_json(c, st, 1, "42", &e) == 0);
    assert(flat_dbmar_wasm_step(c, st, &r, &e) == 0 && strstr(r, "hasRow")); flat_dbmar_wasm_free(r);
    assert(flat_dbmar_wasm_metadata(c, st, "columnCount", 0, &r, &e) == 0 && strstr(r, "1")); flat_dbmar_wasm_free(r);
    assert(flat_dbmar_wasm_metadata(c, st, "column", 0, &r, &e) == 0 && strstr(r, "42")); flat_dbmar_wasm_free(r);
    assert(flat_dbmar_wasm_finalize(c, st, &e) == 0);
    assert(flat_dbmar_wasm_close(c, db, &e) == 0);
    {
        size_t before = http_calls;
        assert(flat_dbmar_wasm_exec(c, db, "SELECT 1", &e) != 0);
        assert(strstr(e.error, "unknown or wrong-kind"));
        assert(http_calls == before); /* closed handles fail locally */
    }
    /* A fresh connection can be opened on the same healthy session. */
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0 && db);
    assert(flat_dbmar_wasm_close(c, db, &e) == 0);
    flat_dbmar_wasm_destroy(c);

    /* Destroy must drain unfinalized statements and open connections before
     * releasing the Bridge session, even when the caller omits close(). */
    op_count = 0;
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0 && db);
    assert(flat_dbmar_wasm_prepare(c, db, "SELECT 1", &st, &e) == 0 && st);
    flat_dbmar_wasm_destroy(c);
    assert(op_count == 6);
    assert(strcmp(op_log[0], "hello") == 0);
    assert(strcmp(op_log[1], "open") == 0);
    assert(strcmp(op_log[2], "prepare") == 0);
    assert(strcmp(op_log[3], "finalize") == 0);
    assert(strcmp(op_log[4], "close") == 0);
    assert(strcmp(op_log[5], "logout") == 0);

    /* Closing a connection with live statements matches Native semantics:
     * finalize all child statements before closing the remote connection. */
    op_count = 0;
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0 && db);
    assert(flat_dbmar_wasm_prepare(c, db, "SELECT 1", &st, &e) == 0 && st);
    assert(flat_dbmar_wasm_prepare(c, db, "SELECT 2", &stmt, &e) == 0 && stmt);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_STATEMENT) == 2);
    assert(flat_dbmar_wasm_close(c, db, &e) == 0);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_STATEMENT) == 0);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_CONNECTION) == 0);
    assert(op_count == 7);
    assert(strcmp(op_log[0], "hello") == 0);
    assert(strcmp(op_log[1], "open") == 0);
    assert(strcmp(op_log[2], "prepare") == 0);
    assert(strcmp(op_log[3], "prepare") == 0);
    assert(strcmp(op_log[4], "finalize") == 0);
    assert(strcmp(op_log[5], "finalize") == 0);
    assert(strcmp(op_log[6], "close") == 0);
    flat_dbmar_wasm_destroy(c);

    /* A failed remote finalize does not retain a local statement or prevent
     * the parent connection close from being attempted. */
    http_mode = 7;
    op_count = 0;
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0);
    assert(flat_dbmar_wasm_prepare(c, db, "SELECT 1", &st, &e) == 0);
    assert(flat_dbmar_wasm_finalize(c, st, &e) != 0);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_STATEMENT) == 0);
    assert(flat_dbmar_wasm_close(c, db, &e) == 0);
    flat_dbmar_wasm_destroy(c);

    /* A failed remote connection close still invalidates its local handle. */
    http_mode = 8;
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0);
    assert(flat_dbmar_wasm_close(c, db, &e) != 0);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_CONNECTION) == 0);
    assert(flat_dbmar_wasm_close(c, db, &e) != 0);
    flat_dbmar_wasm_destroy(c);
    http_mode = 0;

    /* Invalid credentials fail at hello and preserve the HTTP status/body. */
    http_mode = 1;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "bad-token", 1000, 8192, &e);
    assert(c == NULL && e.http_status == 401 && strstr(e.error, "unauthorized"));

    /* A transport failure at hello is surfaced without a fake session. */
    http_mode = 4;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e);
    assert(c == NULL && strstr(e.error, "connection refused"));

    /* Successful HTTP status is not enough: require complete top-level JSON
     * with an explicit boolean ok:true, and enforce the configured body limit. */
    http_mode = 5;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e);
    assert(c == NULL && strstr(e.error, "invalid, incomplete, or oversized"));
    http_mode = 6;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e);
    assert(c == NULL && strstr(e.error, "invalid, incomplete, or oversized"));
    http_mode = 0;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8, &e);
    assert(c == NULL && strstr(e.error, "invalid, incomplete, or oversized"));

    /* SQL errors are returned unchanged and do not poison a valid session. */
    http_mode = 3;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    assert(flat_dbmar_wasm_open(c, "mysql://u:p@h/db", &db, &e) == 0);
    assert(flat_dbmar_wasm_exec(c, db, "SELECT missing_column", &e) != 0);
    assert(e.http_status == 400 && strstr(e.error, "dbmar-exec-failed") && strstr(e.error, "Unknown column"));
    http_mode = 0;
    assert(flat_dbmar_wasm_exec(c, db, "SELECT 1", &e) == 0);
    assert(flat_dbmar_wasm_close(c, db, &e) == 0);
    flat_dbmar_wasm_destroy(c);

    /* Expired/invalid sessions become terminal: no operation is replayed and
     * callers must create a new client to obtain a new Bridge session. */
    http_mode = 2;
    memset(&e, 0, sizeof e);
    c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 8192, &e); assert(c);
    {
        size_t before;
        assert(flat_dbmar_wasm_call(c, "{\"op\":\"ping\"}", &r, &e) != 0);
        assert(e.http_status == 403 && strstr(e.error, "invalid or expired"));
        before = http_calls;
        assert(flat_dbmar_wasm_call(c, "{\"op\":\"ping\"}", &r, &e) != 0);
        assert(http_calls == before && strstr(e.error, "create a new client"));
        assert(flat_dbmar_wasm_session(c) == NULL);
    }
    flat_dbmar_wasm_destroy(c);
    http_mode = 0;

#if defined(FLAT_WITH_DBMAR_WASM) && FLAT_WITH_DBMAR_WASM
    /* Exercise the backend contract used by the VM, not only the raw client. */
    {
        FlatDbmarBackend backend = {0};
        uint32_t backend_db = 0;
        char error[256] = {0};

        assert(flat_dbmar_backend_wasm_init(&backend, "http://bridge", "token",
                                            error, sizeof error) == 0);
        assert(flat_dbmar_backend_valid(&backend));
        assert(backend.ops->open(backend.state, "mysql://u:p@h/db", &backend_db,
                                 error, sizeof error) == 0);
        assert(backend_db != 0);
        assert(backend.ops->exec(backend.state, backend_db, "CREATE TABLE t2(x INT)",
                                 error, sizeof error) == 0);
        assert(backend.ops->close(backend.state, backend_db,
                                  error, sizeof error) == 0);
        backend.ops->destroy(backend.state);
    }
    {
        FlatDbmarBackend backend = {0};
        FlatStringPool *pool = flat_pool_create();
        FlatValue value;
        uint32_t backend_db = 0, backend_stmt = 0, string_id = 0;
        char *large = (char *)malloc(70001);
        char error[256] = {0};
        assert(pool && large);
        memset(large, 'x', 70000); large[70000] = 0;
        assert(flat_pool_alloc_copy(pool, large, 70000, &string_id) == 0);
        free(large);
        assert(flat_value_set_str_ref(&value, string_id) == 0);
        assert(flat_dbmar_backend_wasm_init(&backend, "http://bridge", "token",
                                            error, sizeof error) == 0);
        assert(backend.ops->open(backend.state, "mysql://u:p@h/db", &backend_db,
                                 error, sizeof error) == 0);
        assert(backend.ops->prepare(backend.state, backend_db, "SELECT ?", &backend_stmt,
                                    error, sizeof error) == 0);
        assert(backend.ops->bind(backend.state, backend_stmt, 1, &value, pool,
                                 error, sizeof error) == 0);
        assert(strlen(last_body) > 70000);
        assert(strstr(last_body, "\"op\":\"bind\""));
        /* Scalar JSON transport must preserve NULL, booleans and exact whole
         * integer tokens before the Bridge parses them into FlatValue. */
        assert(flat_value_set_null(&value) == 0);
        assert(backend.ops->bind(backend.state, backend_stmt, 1, &value, pool,
                                 error, sizeof error) == 0);
        assert(strstr(last_body, "\"value\":null"));
        assert(flat_value_set_bool(&value, 1) == 0);
        assert(backend.ops->bind(backend.state, backend_stmt, 1, &value, pool,
                                 error, sizeof error) == 0);
        assert(strstr(last_body, "\"value\":true"));
        flat_number_set_whole_i64(&value, INT64_C(9007199254740993));
        assert(backend.ops->bind(backend.state, backend_stmt, 1, &value, pool,
                                 error, sizeof error) == 0);
        assert(strstr(last_body, "\"value\":9007199254740993"));
        assert(backend.ops->finalize(backend.state, backend_stmt, error, sizeof error) == 0);
        assert(backend.ops->close(backend.state, backend_db, error, sizeof error) == 0);
        backend.ops->destroy(backend.state);
        flat_pool_destroy(pool);
    }
    {
        FlatDbmarBackend backend = {0};
        uint32_t backend_db = 0;
        char error[256] = {0};

        assert(flat_dbmar_backend_wasm_init(&backend, NULL, NULL,
                                            error, sizeof error) == 0);
        assert(flat_dbmar_backend_valid(&backend));
        assert(backend.ops->open(backend.state, "mysql://u:p@h/db", &backend_db,
                                 error, sizeof error) != 0);
        assert(strstr(error, "DBMAR_BRIDGE_URL") != NULL);
        backend.ops->destroy(backend.state);
    }
#endif
    return 0;
}
