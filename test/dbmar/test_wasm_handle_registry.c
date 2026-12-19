#include "flat_dbmar_wasm.h"
#include "flat_http_transport.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

int flat_http_perform(const FlatHttpRequest *req, FlatHttpResponse *out) {
    const char *reply = "{\"ok\":true,\"session\":\"0123456789abcdef0123456789abcdef\"}";
    (void)req; memset(out, 0, sizeof *out); out->status = 200;
    out->body = (char *)malloc(strlen(reply) + 1); assert(out->body);
    strcpy(out->body, reply); out->body_len = strlen(reply); return 0;
}
void flat_http_response_free(FlatHttpResponse *out) { if (out) { free(out->body); memset(out, 0, sizeof *out); } }

int main(void) {
    FlatDbmarWasmError error = {0}; FlatDbmarWasmHandle h;
    FlatDbmarWasm *c = flat_dbmar_wasm_create("http://bridge", "token", 1000, 4096, &error);
    uint32_t db, stmt;
    assert(c);
    assert(flat_dbmar_wasm_handle_add(c, FLAT_DBMAR_WASM_HANDLE_CONNECTION, 0,
                                      "18446744073709551615", &db, &error) == 0);
    assert(db != 0);
    assert(flat_dbmar_wasm_handle_add(c, FLAT_DBMAR_WASM_HANDLE_STATEMENT, db,
                                      "9223372036854775809", &stmt, &error) == 0);
    assert(flat_dbmar_wasm_handle_get(c, stmt, FLAT_DBMAR_WASM_HANDLE_STATEMENT, &h, &error) == 0);
    assert(strcmp(h.remote_id, "9223372036854775809") == 0 && h.parent_local_id == db);
    assert(flat_dbmar_wasm_handle_remove(c, db, FLAT_DBMAR_WASM_HANDLE_CONNECTION, &error) != 0);
    assert(flat_dbmar_wasm_handle_remove(c, stmt, FLAT_DBMAR_WASM_HANDLE_CONNECTION, &error) != 0);
    assert(flat_dbmar_wasm_handle_remove(c, stmt, FLAT_DBMAR_WASM_HANDLE_STATEMENT, &error) == 0);
    assert(flat_dbmar_wasm_handle_remove(c, db, FLAT_DBMAR_WASM_HANDLE_CONNECTION, &error) == 0);
    assert(flat_dbmar_wasm_handle_count(c, FLAT_DBMAR_WASM_HANDLE_CONNECTION) == 0);
    flat_dbmar_wasm_destroy(c);
    return 0;
}
