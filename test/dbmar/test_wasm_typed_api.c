#include "flat_dbmar_wasm.h"
#include "flat_dbmar_backend.h"
#include "flat_http_transport.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static char last_body[8192];
static char op_log[32][24];
static size_t op_count;
int flat_http_perform(const FlatHttpRequest *req, FlatHttpResponse *out) {
    const char *reply = "{\"ok\":true}";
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
    if (strstr(last_body, "\"op\":\"hello\"")) reply = "{\"ok\":true,\"session\":\"0123456789abcdef0123456789abcdef\"}";
    else if (strstr(last_body, "\"op\":\"open\"")) reply = "{\"ok\":true,\"dbid\":\"18446744073709551615\"}";
    else if (strstr(last_body, "\"op\":\"prepare\"")) reply = "{\"ok\":true,\"stmtid\":\"9223372036854775809\"}";
    else if (strstr(last_body, "\"op\":\"step\"")) reply = "{\"ok\":true,\"hasRow\":true,\"columns\":[7]}";
    else if (strstr(last_body, "\"op\":\"columnCount\"")) reply = "{\"ok\":true,\"value\":1}";
    else if (strstr(last_body, "\"op\":\"column\"")) reply = "{\"ok\":true,\"value\":42}";
    memset(out, 0, sizeof *out); out->status = 200; out->body = (char *)malloc(strlen(reply)+1);
    assert(out->body); strcpy(out->body, reply); out->body_len = strlen(reply); return 0;
}
void flat_http_response_free(FlatHttpResponse *out) { if (out) { free(out->body); memset(out,0,sizeof *out); } }
int main(void) {
    FlatDbmarWasmError e = {0}; FlatDbmarWasm *c;
    uint32_t db = 0, st = 0; char *r = NULL;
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
