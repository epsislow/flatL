#ifndef FLAT_DBMAR_WASM_H
#define FLAT_DBMAR_WASM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatDbmarWasm FlatDbmarWasm;

typedef struct {
    long http_status;
    char error[256];
} FlatDbmarWasmError;

/* Creates an authenticated Bridge client and opens a Bridge session via hello.
 * bridge_url is the base URL (for example http://127.0.0.1:9000).
 */
FlatDbmarWasm *flat_dbmar_wasm_create(const char *bridge_url,
                                      const char *token,
                                      long timeout_ms,
                                      size_t max_response_bytes,
                                      FlatDbmarWasmError *error);

/* Sends one operation to POST /v1. The session field is added automatically
 * (except for hello/logout). operation_json is a JSON object containing the
 * operation-specific fields, for example {"op":"open","dsn":"..."}.
 * The caller owns *response_json and must free it with flat_dbmar_wasm_free().
 * HTTP 4xx/5xx and Bridge {"ok":false} responses return -1. An
 * invalid-session response permanently invalidates this client; callers must
 * create a new client/session rather than retrying operations on the old one.
 */
int flat_dbmar_wasm_call(FlatDbmarWasm *client,
                         const char *operation_json,
                         char **response_json,
                         FlatDbmarWasmError *error);

/* Best-effort teardown: finalize registered statements, close registered
 * connections, then logout. Local memory is released even if Bridge cleanup
 * requests fail (for example, because the transport is already unavailable). */
void flat_dbmar_wasm_destroy(FlatDbmarWasm *client);
void flat_dbmar_wasm_free(void *memory);
const char *flat_dbmar_wasm_session(const FlatDbmarWasm *client);

/* Local handle registry. Remote Bridge identifiers are retained as decimal
 * strings so values above INT32_MAX (and the full uint64 range) are never
 * narrowed through JavaScript/IEEE-754 numbers. */
typedef enum {
    FLAT_DBMAR_WASM_HANDLE_CONNECTION = 1,
    FLAT_DBMAR_WASM_HANDLE_STATEMENT = 2
} FlatDbmarWasmHandleKind;

typedef struct {
    uint32_t local_id;
    uint32_t parent_local_id; /* zero for connections; owning connection for statements */
    FlatDbmarWasmHandleKind kind;
    char remote_id[32];
} FlatDbmarWasmHandle;

/* Register a validated decimal remote ID and receive a nonzero local handle. */
int flat_dbmar_wasm_handle_add(FlatDbmarWasm *client,
                               FlatDbmarWasmHandleKind kind,
                               uint32_t parent_local_id,
                               const char *remote_id,
                               uint32_t *local_id,
                               FlatDbmarWasmError *error);
/* Resolve a local handle. expected_kind must match exactly. */
int flat_dbmar_wasm_handle_get(FlatDbmarWasm *client, uint32_t local_id,
                               FlatDbmarWasmHandleKind expected_kind,
                               FlatDbmarWasmHandle *out,
                               FlatDbmarWasmError *error);
/* Remove a handle. A connection cannot be removed while it owns statements. */
int flat_dbmar_wasm_handle_remove(FlatDbmarWasm *client, uint32_t local_id,
                                  FlatDbmarWasmHandleKind expected_kind,
                                  FlatDbmarWasmError *error);
size_t flat_dbmar_wasm_handle_count(const FlatDbmarWasm *client,
                                    FlatDbmarWasmHandleKind kind);

/* Typed DBMAR operations. Public handles are local uint32_t values. Any
 * returned response_json is caller-owned and freed with flat_dbmar_wasm_free(). */
int flat_dbmar_wasm_open(FlatDbmarWasm *, const char *dsn, uint32_t *connection, FlatDbmarWasmError *);
int flat_dbmar_wasm_close(FlatDbmarWasm *, uint32_t connection, FlatDbmarWasmError *);
int flat_dbmar_wasm_exec(FlatDbmarWasm *, uint32_t connection, const char *sql, FlatDbmarWasmError *);
int flat_dbmar_wasm_prepare(FlatDbmarWasm *, uint32_t connection, const char *sql, uint32_t *statement, FlatDbmarWasmError *);
/* value_json is one complete JSON value; bind indexes are one-based. */
int flat_dbmar_wasm_bind_json(FlatDbmarWasm *, uint32_t statement, int index, const char *value_json, FlatDbmarWasmError *);
int flat_dbmar_wasm_step(FlatDbmarWasm *, uint32_t statement, char **response_json, FlatDbmarWasmError *);
int flat_dbmar_wasm_metadata(FlatDbmarWasm *, uint32_t statement, const char *operation, int index, char **response_json, FlatDbmarWasmError *);
int flat_dbmar_wasm_finalize(FlatDbmarWasm *, uint32_t statement, FlatDbmarWasmError *);
int flat_dbmar_wasm_counter(FlatDbmarWasm *, uint32_t connection, const char *operation, char **response_json, FlatDbmarWasmError *);


#ifdef __cplusplus
}
#endif
#endif
