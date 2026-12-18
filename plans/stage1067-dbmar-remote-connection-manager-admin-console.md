# Stage 1067 — DBMAR Remote Connection Manager & Admin Console

## Status

**Planned — architecture approved; implementation not started.** This initiative follows [Stage 1065 — DBMAR MariaDB/MySQL client module](stage1065-dbmar-mariadb-mysql-client-module.md) and reuses the existing DBMAR native runtime. Stage 1065's v1 non-goal excluding WASM integration is superseded by this follow-on initiative; native DBMAR behavior and its public API remain compatible.

## Objective

Allow FlatL programs running in FLEditor WASM to use a MariaDB/MySQL server reachable from the local Termux environment, while preserving the existing DBMAR API and DSN format. Add a native connection-management service and an administrative console in FLEditor under **Settings → DBMAR**.

The same `.fl` source should use the same `dbmar.open(DSN)` call in native and WASM environments. The transport/backend differs; the FlatL-facing API and SQL semantics do not.

## Approved architecture

### 1. One logical DBMAR connection per `dbmar.open()`

Every successful `dbmar.open(DSN)` creates one independent logical connection and returns a unique connection ID (`dbid`). The native service owns the actual DBMAR runtime handle and MariaDB Connector/C connection for that ID.

Core mapping:

`dbid → DBMAR runtime connection handle → persistent MariaDB connection`

All later operations for that `dbid` are dispatched to the same connection. The service must not open a new MariaDB connection per HTTP request.

The manager supports multiple simultaneous connections, including connections to different databases and connections opened by different FlatL programs or FLEditor clients.

### 2. Components

- **DBMAR Native Runtime:** existing `flat_dbmar_runtime.c` and `mod_dbmar.c`; remains the SQL implementation and source of native DBMAR semantics.
- **DBMAR Connection Manager:** owns connection IDs, runtime handles, statement ownership, per-connection operation serialization, lifecycle, timeout, and cleanup.
- **Flat DBMAR Bridge:** standalone C11 Termux service exposing the remote protocol and dispatching requests into the native DBMAR runtime/manager.
- **WASM DBMAR backend:** implements the existing DBMAR native-module contract by making asynchronous browser requests to the local bridge. It must not expose a second user-facing API.
- **DBMAR Admin API:** separately authorized status, connection inspection, statistics, and administrative close operations.
- **FLEditor Settings → DBMAR:** server status, active connections, and SQL Query Console.

### 3. Transport

The first version uses **HTTP + JSON** between FLEditor WASM and the Termux bridge.

- No raw TCP client from browser WASM.
- No WebSocket in the first version.
- Keep the transport boundary replaceable so WebSocket could be added later without changing the DBMAR FlatL API or Connection Manager semantics.
- The bridge listens on `127.0.0.1` by default.
- Browser access to localhost must account for Origin, CORS, HTTPS/mixed-content, and browser local-network access policies. These constraints must be tested in the actual Android/FLEditor hosting configuration before choosing the final deployment UX.

### 4. DSN and credentials

`dbmar.open(DSN)` keeps the existing MariaDB/MySQL URI format, including username, password, host, port, database, charset, and supported TLS options.

The WASM backend sends the DSN to the authenticated bridge when opening a connection. The bridge passes it to the existing native DBMAR open path. The password must never be returned in admin listings, exposed in connection metadata, or written to logs. Bridge authentication is separate from MariaDB credentials.

### 5. Connection and statement identity

- Connection IDs are unique for the lifetime of the service and must not be quickly recycled in a way that permits stale IDs to address a new connection. Use a generation-safe or sufficiently strong ID design.
- Each prepared statement belongs to exactly one `dbid`.
- A statement ID must not be usable through a different connection or client authorization context.
- Closing a connection finalizes all statements owned by it.
- IDs are identifiers, not authorization credentials. Every request is also bound to an authenticated client/session.

### 6. Transactions, locks, and concurrency

Transactions and locks remain real MariaDB behavior; they are not simulated in JavaScript or in the bridge.

- A `dbid` maps to one persistent MariaDB connection for its entire lifetime.
- `BEGIN`, `COMMIT`, `ROLLBACK`, `SELECT ... FOR UPDATE`, isolation levels, and server-side locks operate on that same connection.
- Operations targeting the same `dbid` are serialized to protect connection and prepared-statement state.
- Different `dbid` connections can make progress concurrently.
- The bridge must not auto-commit or auto-rollback after ordinary requests.
- No automatic retry of operations with uncertain outcomes, especially `COMMIT`.
- On explicit close, expiry, or client abandonment, the manager stops new work, resolves/finishes in-flight work according to the lifecycle policy, finalizes statements, rolls back an active transaction when safe, and closes the connection.
- A lost HTTP response after a statement or `COMMIT` may leave an unknown outcome; protocol responses and documentation must make this distinguishable from a definite failure.

### 7. HTTP protocol surface

The exact JSON envelope and error schema are to be specified in the protocol implementation stage. The initial operation set must cover the existing DBMAR surface:

- open / close;
- exec;
- prepare / bind / step / column / finalize;
- columnCount / columnName / columnNames / row / rowObj;
- affectedRows / lastInsertId.

The protocol must carry request IDs, client/session authorization, `dbid`, statement IDs where applicable, operation arguments, and structured success/error results. It must enforce payload and result limits and provide bounded timeouts.

### 8. Admin API

Admin endpoints are separate from the program-facing DBMAR operations and require administrator authorization.

Initial logical operations:

- `GET /admin/status` — server state and uptime;
- `GET /admin/connections` — active connection list;
- `GET /admin/connections/{id}` — connection details;
- `POST /admin/connections/{id}/close` — close one connection;
- `POST /admin/connections/close-all` — close all connections, requiring explicit confirmation;
- `GET /admin/stats` — connection and statement counts and other safe aggregate statistics.

Connection metadata may include `dbid`, database, username (never password), owning client/program label when available, opened/last-active timestamps, state, transaction-active indicator, and prepared-statement count. SQL text and DSN secrets are not exposed by default.

Administrative close must go through the Connection Manager, not directly close a raw handle. It marks the connection `CLOSING`, rejects new operations, handles in-flight work, finalizes statements, rolls back an active transaction, closes the MariaDB connection, and removes the entry.

### 9. FLEditor Settings → DBMAR

Provide three compact sections/tabs:

**Server**
- bridge connectivity/status;
- host and port;
- uptime;
- configured limits;
- aggregate statistics.

**Connections**
- active connection list and details;
- `dbid`, database, username, owning program/client when known;
- opened time, last activity, connection state;
- active transaction and statement count;
- close-one and close-all actions with suitable confirmation.

**Query Console**
- select an existing active `dbid`;
- compact SQL editor and Run action;
- tabular result with column names and rows;
- affected-row / insert-ID metadata where applicable;
- execution duration, row count, and SQL error display;
- configurable result row cap and bounded execution time;
- cancellation only where the underlying operation can be safely cancelled.

The Query Console executes on the selected existing connection. It must not silently open another connection, and it must not automatically commit or roll back. Therefore, a console query on a connection currently used by a FlatL program runs in that connection's existing transaction context. Since both clients share the same `dbid`, their operations are serialized by the Connection Manager. The UI must clearly identify that the selected connection is shared with a running program.

Destructive-query confirmation may be configurable, but it is not a substitute for database permissions or transaction safety.

## Security requirements

- Bind to loopback (`127.0.0.1`) by default; no LAN exposure by default.
- Use a strong random bridge token, separate from the DSN credentials.
- Separate normal client authorization from Admin API authorization.
- Bind IDs and requests to authenticated client/session context.
- Validate Origin and browser request policy; do not rely on CORS alone as authentication.
- Never log DSNs, passwords, tokens, or credential-bearing URLs.
- Bound request size, result size, active sessions, idle lifetime, and execution time.
- Treat browser disconnects and lost responses as transport events, not proof that SQL did not execute.

## Implementation stages

The initiative is deliberately split into small, testable stages. Do not attempt the full bridge, WASM backend, and UI in one change.

1. **Stage 1068 — DBMAR remote protocol and manager contract:** define request/response envelopes, error mapping, ID ownership, lifecycle states, per-`dbid` serialization, and protocol test vectors. Audit the existing runtime's fixed limits and thread-safety before adding server concurrency.
2. **Stage 1069 — Native Connection Manager foundation:** extract or wrap the existing DBMAR runtime ownership behind a manager API; add generation-safe IDs, statement ownership checks, per-connection synchronization, and native unit tests without HTTP.
3. **Stage 1070 — Termux bridge server foundation:** implement the C11 loopback HTTP server, startup/shutdown, token authentication, bounded request parsing, health/status endpoint, and build integration. No SQL dispatch yet.
4. **Stage 1071 — Remote DBMAR core operations:** implement open/close/exec and structured errors through the manager; test multiple simultaneous DBIDs and different DSNs.
5. **Stage 1072 — Prepared statements and result protocol:** implement prepare/bind/step/column/finalize, metadata and row helpers, counters, ownership checks, and result limits.
6. **Stage 1073 — Transaction, concurrency, and disconnect correctness:** validate transaction continuity, `FOR UPDATE`, per-DBID serialization, cross-DBID concurrency, uncertain outcomes, close/expiry rollback, and cleanup.
7. **Stage 1074 — WASM DBMAR transport backend:** preserve the public API and DSN while adding the browser HTTP bridge backend and correct asynchronous integration with the WASM runtime.
8. **Stage 1075 — Admin API and observability:** connection listing/details, stats, close-one, close-all, authorization, and lifecycle reporting.
9. **Stage 1076 — FLEditor Settings → DBMAR:** Server, Connections, and Query Console UI; shared-connection warning; bounded tabular results and close confirmations.
10. **Stage 1077 — End-to-end Termux/FLEditor validation:** run unchanged `.fl` programs in native and WASM modes; test multiple programs/connections, transactions, prepared statements, admin close, Query Console, security boundaries, browser-origin behavior, and recovery from disconnects.

Stage numbers may be adjusted only if the repository's stage history requires it; do not skip or reuse a stage number.

## Acceptance criteria

- An unchanged FlatL program uses the same `dbmar.open(DSN)` API in native and FLEditor WASM environments.
- Every open has an independent `dbid` mapped to one persistent MariaDB connection.
- Multiple connections and programs can operate concurrently without cross-session statement or transaction leakage.
- Transactions and MariaDB locks retain their native semantics.
- The full existing DBMAR API surface is available through the remote backend.
- Settings → DBMAR can inspect and safely close connections.
- Query Console can execute on a selected existing `dbid` and display bounded results without changing transaction semantics.
- Native DBMAR behavior and existing builds/tests remain unchanged.
- Termux and actual Android browser/FLEditor deployment constraints are verified, not assumed.

## Non-goals for the first release

- Raw TCP transport from browser WASM.
- WebSocket transport (may be considered later as an alternative transport).
- Connection pooling or transparent connection multiplexing: each `dbid` owns one persistent connection.
- Remote/LAN exposure by default.
- A general-purpose SQL administration tool or replacement for MariaDB administration.
- Changes to MariaDB SQL semantics or a second SQL execution engine.
