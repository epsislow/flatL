# DBMAR Remote Protocol v1

**Status:** Stage1068 contract. This document defines the first bridge protocol; it does not implement the HTTP server or WASM transport.

## 1. Transport and routing

- Base URL: `http://127.0.0.1:<port>` by default.
- Program API endpoint: `POST /v1/dbmar`.
- Admin endpoints are a separate namespace and are not part of this protocol document's program API.
- Content type: `application/json; charset=utf-8`.
- Request and response bodies are UTF-8 JSON. No newline-delimited or concatenated JSON.
- Authentication is carried in the HTTP `Authorization: Bearer <bridge-token>` header. The token is not repeated in JSON and is never returned by an endpoint.
- The bridge validates the request Origin against its configured allow-list. CORS is not authentication.
- v1 does not define WebSocket, raw TCP, compression, or batch requests.

## 2. Request envelope

Every request has this shape:

```json
{
  "version": 1,
  "requestId": "client-generated-unique-string",
  "op": "exec",
  "dbid": "connection-id",
  "statementId": null,
  "args": { "sql": "SELECT 1" }
}
```

Fields:

| Field | Required | Meaning |
|---|---:|---|
| `version` | yes | Integer protocol version; exactly `1` for this document. |
| `requestId` | yes | Non-empty opaque string, unique among in-flight requests from this client session. Echoed unchanged in the response. |
| `op` | yes | One operation from §5. Unknown operations return `protocol.unknown-operation`. |
| `dbid` | conditional | Opaque connection identifier. Required except for `open`. |
| `statementId` | conditional | Opaque prepared-statement identifier. Required only for statement operations. |
| `args` | yes | Object containing operation-specific arguments; use `{}` when empty. |

The authenticated client/session identity is derived from the authorization context, not trusted from a JSON field. `dbid` and `statementId` are scoped to that identity. IDs are opaque strings on the wire even if an implementation internally uses integers.

Unknown envelope fields are ignored in v1 for forward-compatible clients. Required fields with the wrong JSON type are rejected. The server must reject duplicate JSON object keys rather than choose an ambiguous value.

## 3. Response envelope

Success:

```json
{
  "version": 1,
  "requestId": "client-generated-unique-string",
  "ok": true,
  "result": { "affectedRows": "1", "lastInsertId": "0" }
}
```

Failure:

```json
{
  "version": 1,
  "requestId": "client-generated-unique-string",
  "ok": false,
  "error": {
    "code": "dbmar.sql-error",
    "message": "Human-readable diagnostic",
    "nativeCode": 1064,
    "retryable": false,
    "outcome": "not-applied"
  }
}
```

`requestId` is echoed whenever it could be parsed. `result` and `error` are mutually exclusive. Error `code` is stable and intended for programmatic handling; `message` is diagnostic text and must not contain credentials or DSNs. `nativeCode` is optional. `retryable` is advisory only and does not authorize automatic retries. `outcome` is one of `not-applied`, `applied`, or `unknown`; it is optional when not meaningful.

HTTP status is also meaningful: 200 for a processed operation (including SQL-level failures represented in the envelope), 400 for malformed protocol input, 401/403 for authentication/authorization failure, 404 for an unknown or inaccessible ID, 413 for a request exceeding the body limit, 429 for configured capacity/rate limits, and 5xx for bridge failure. Clients must inspect both HTTP status and the JSON envelope. Authentication failures need not echo a request ID.

## 4. Scalar value encoding

- `null`, booleans, strings, and finite floating-point values use their JSON scalar forms.
- Integer values within the interoperable JSON exact-integer range (−(2^53−1) through +(2^53−1)) may use JSON numbers.
- Signed 64-bit integers outside that range use `{"$type":"i64","value":"<base-10 integer>"}`. Unsigned 64-bit counters/IDs use `{"$type":"u64","value":"<base-10 integer>"}`. Decimal strings must be canonical: no leading `+`, no unnecessary leading zeroes, and no exponent notation.
- Non-finite floating-point values are not valid JSON values and must return a typed serialization error rather than silently changing the value.
- SQL NULL is JSON `null`.
- v1 bind values support null, boolean, number, and string. Lists, objects, files, and arbitrary binary values are not bind types in v1 unless a later protocol version explicitly adds them.
- Column values use the same scalar rules. A driver value that cannot be represented without loss must use a documented tagged representation or fail explicitly; it must not be rounded silently.

## 5. Operations

All names below are lowercase and case-sensitive. `args` must be an object.

| Operation | `dbid` | `statementId` | Arguments | Success result |
|---|---|---|---|---|
| `open` | absent | absent | `{ "dsn": "mariadb://…" }` | `{ "dbid": "…" }` |
| `close` | required | absent | `{}` | `{ "closed": true }` |
| `exec` | required | absent | `{ "sql": "…" }` | `{ "affectedRows": "…", "lastInsertId": "…" }` |
| `prepare` | required | absent | `{ "sql": "…" }` | `{ "statementId": "…", "columnCount": 0, "parameterCount": 0 }` |
| `bind` | required | required | `{ "index": 1, "value": null }` | `{ "bound": true }` |
| `step` | required | required | `{}` | `{ "hasRow": true }` |
| `column` | required | required | `{ "index": 0 }` | `{ "value": "…" }` |
| `finalize` | required | required | `{}` | `{ "finalized": true }` |
| `columnCount` | required | required | `{}` | `{ "count": 0 }` |
| `columnName` | required | required | `{ "index": 0 }` | `{ "name": "…" }` |
| `columnNames` | required | required | `{}` | `{ "names": ["…"] }` |
| `row` | required | required | `{}` | `{ "values": ["…"] }` |
| `rowObj` | required | required | `{}` | `{ "value": { "column": "…" } }` |
| `affectedRows` | required | absent | `{}` | `{ "value": "…" }` |
| `lastInsertId` | required | absent | `{}` | `{ "value": "…" }` |

`column` uses a zero-based column index. `bind` uses the existing DBMAR one-based parameter index. `step` advances the prepared statement according to the native DBMAR behavior. `row` and `rowObj` read the current row and do not advance it independently. The final implementation must preserve the exact existing native API semantics; this table specifies only the wire mapping.

`close` invalidates the `dbid` and all statements owned by it. `finalize` invalidates only the selected statement. Repeating either operation after successful completion returns `dbmar.invalid-connection` or `dbmar.invalid-statement`; v1 does not promise idempotent close/finalize.

## 6. Ownership and authorization

- A successful `open` creates one persistent native DBMAR connection owned by the authenticated client session that opened it.
- Every operation carrying a `dbid` must verify that the authenticated session owns that connection.
- Every statement operation verifies both session ownership and that the statement belongs to the supplied `dbid`.
- Guessing an ID must never grant access. IDs are not bearer secrets.
- Admin authorization is separate and cannot be inferred from ordinary client authorization.
- `close` transitions the connection to closing, rejects new work, waits for or safely resolves in-flight work, finalizes its statements, then closes the native connection.

## 7. Ordering, transactions, and uncertain outcomes

- Requests for one `dbid` execute serially in the order accepted by the manager. This includes requests issued by the program and the Admin Query Console when it is attached to that same connection.
- Requests for different `dbid` values may execute concurrently.
- A prepared statement is bound to one `dbid` for its full lifetime.
- The bridge does not add implicit commits, rollbacks, or transaction boundaries. SQL transaction state remains on the persistent MariaDB connection.
- A client must not automatically retry a request after a transport failure. In particular, after a lost response to `exec`, `step`, or a transaction-control statement, the operation outcome may be unknown.
- The server must not claim `not-applied` if it cannot prove the SQL operation did not execute. Use `unknown` for ambiguous completion.
- `requestId` is for correlation, not an idempotency key. v1 does not define replay suppression or exactly-once execution.

## 8. Limits and validation

The bridge must enforce configured maximums for request body bytes, SQL bytes, DSN bytes, active client sessions, active connections, statements per connection/session, result rows/bytes, and operation duration. Exact defaults are implementation configuration and must be documented by the bridge; this protocol does not silently assume unbounded values.

Malformed JSON, duplicate keys, invalid UTF-8, invalid scalar tags, missing required arguments, out-of-range indices, and unsupported value types fail before calling the native DBMAR operation. Error responses must not echo full DSNs, passwords, bearer tokens, or arbitrary SQL by default.

## 9. Stable error codes

Initial code namespace:

- `protocol.invalid-json`, `protocol.invalid-envelope`, `protocol.unsupported-version`, `protocol.unknown-operation`, `protocol.invalid-argument`, `protocol.payload-too-large`, `protocol.value-not-representable`.
- `auth.missing-token`, `auth.invalid-token`, `auth.origin-denied`, `auth.forbidden`.
- `dbmar.invalid-connection`, `dbmar.invalid-statement`, `dbmar.statement-connection-mismatch`, `dbmar.capacity`, `dbmar.sql-error`, `dbmar.driver-error`.
- `manager.connection-closing`, `manager.request-timeout`, `manager.outcome-unknown`, `bridge.internal-error`.

Implementations may add codes but must not change the meaning of an existing code within protocol v1.

## 10. Versioning

A breaking envelope, ownership, scalar encoding, or operation-semantic change requires a new protocol version. Additive optional response fields and new error codes are allowed within v1. A client must reject an unsupported response version rather than guess its meaning.
