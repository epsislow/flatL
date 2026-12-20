# DBMAR integration fixtures (local Docker)

Requires Docker and `docker compose`. FlatL tests use **`FLAT_DBMAR_DSN`** (not committed in `program.fl`).

## MariaDB (port 3307)

```bash
docker compose -f test/dbmar/docker-compose-mariadb.yml up -d
export FLAT_DBMAR_DSN='mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mariadb
```

Suite **`dbmar_mariadb`** / **`dbmar_mysql`** (11 cases each): connect, CRUD, bind types, counters, row metadata, UNIQUE constraint/index, datetime + `INTERVAL`, `JOIN`, invalid DSN.

Convenience (builds `flvm`/`flc` with `dbmar=1`, starts compose, runs suite):

```bash
make test-dbmar-mariadb
make test-dbmar-mysql
```

Override DSN: `make test-dbmar-mariadb DBMAR_MARIADB_DSN='mariadb://…'`.

Skip steps when iterating:

```bash
make test-dbmar-mysql DBMAR_SKIP_BUILD=1 DBMAR_SKIP_COMPOSE=1
```

(`DBMAR_SKIP_BUILD=1` assumes `bin/flvm` / `bin/flc` were already built with `dbmar=1`.)

**Docker permission denied:** your user must read `/var/run/docker.sock` (Linux/WSL: `sudo usermod -aG docker $USER`, then a new login shell). If you start compose with `sudo`, skip the Make step that calls Docker:

```bash
sudo docker compose -f test/dbmar/docker-compose-mariadb.yml up -d
make test-dbmar-mariadb DBMAR_SKIP_COMPOSE=1
```

## MySQL 8 (port 3308)

MariaDB (3307) and MySQL (3308) can run **at the same time** — different compose files, different ports.

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml up -d
# First start can take 30–60s until mysqld accepts connections.
until mysqladmin ping -h 127.0.0.1 -P 3308 -uflatl -pflatl --silent 2>/dev/null; do sleep 2; done
# (use -h 127.0.0.1 — without it, mysqladmin prefers a Unix socket)

export FLAT_DBMAR_DSN='mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4'
make flvm dbmar=1 flc dbmar=1
bin/run_tests dbmar_mysql -e
```

Use the **`mysql://`** scheme (not `mariadb://`) when running suite **`dbmar_mysql`**. Same username/password/database as MariaDB; only the port and URI scheme change.

If `mysqladmin` is not installed on the host, wait ~30s after `up -d` or run a one-off client inside the container:

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml exec mysql mysqladmin ping -h 127.0.0.1 -uflatl -pflatl
```

Or watch init until **ready for connections** appears:

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml logs -f mysql
```

From the **host** (TCP via published port 3308):

```bash
docker compose -f test/dbmar/docker-compose-mysql.yml exec mysql mysql -h 127.0.0.1 -uflatl -pflatl -e 'SELECT 1' flatl_test
```

Credentials are for local fixtures only (`flatl` / `flatl`, database `flatl_test`).

**Auth:** current `make flvm dbmar_compile=1` links **`caching_sha2_password`** into the static client (MySQL 8 default). After changing Connector/C plugin flags, wipe `external/mariadb-connector-c/build-flatl/` and rebuild `flvm`.

Optional `mysql-init-native-auth.sql` (mounted in compose) forces `mysql_native_password` for older clients; you can remove that volume mount if you only use a current FlatL build.

## Native connection manager lifecycle smoke test

The manager has a standalone C11 smoke test that exercises two independent
manager instances and concurrent calls against invalid/stale connection IDs.
It does not require a running MariaDB server. Build and run it with the same
Connector/C configuration used by the VM:

```sh
make test-dbmar-manager-lifecycle dbmar=1 dbmar_compile=0
```

For the bundled Connector/C build, use `dbmar_compile=1`. The test links the
real `flat_dbmar_manager.c` and `flat_dbmar_runtime.c`; function-section garbage
collection discards unrelated runtime entry points that are not needed by this
smoke test. This is a lifecycle/synchronization smoke test, not a substitute for
end-to-end MariaDB query tests.


## Live native connection-manager integration test

With a MariaDB/MySQL test server already running and `FLAT_DBMAR_DSN` set:

```sh
make test-dbmar-manager-live dbmar=1 dbmar_compile=0
```

This opens two persistent connections through one manager, sets connection-local
session variables, prepares and steps a query on each connection, checks that
IDs from one manager are rejected by another manager, and verifies statement
invalidation after finalize/connection close. It uses the real Connector/C
runtime and must only be pointed at a disposable test database.

## DBMAR HTTP bridge transport foundation (Stage1070)

The first bridge increment adds a small C11/POSIX HTTP listener smoke target:

```sh
make test-dbmar-bridge-transport
```

The listener binds explicitly to `127.0.0.1` (never `0.0.0.0`), defaults to
port `8765`, and requires `FLAT_DBMAR_BRIDGE_TOKEN` at startup. `GET /health`
is a loopback health probe. Other paths currently demonstrate the bearer-token
boundary: unauthenticated requests receive `401`; authenticated but unimplemented
paths receive `404`. The server closes each HTTP connection after one request.

This is deliberately a transport foundation, not yet a usable DBMAR remote
backend: it does not parse JSON requests, open database connections, dispatch
manager operations, or expose admin endpoints. Those protocol handlers are
subsequent increments. The bearer token is separate from the MariaDB/MySQL DSN
credentials. Do not expose this listener beyond loopback or treat CORS as auth.

## DBMAR HTTP bridge protocol v1 (Stage1071)

The authenticated listener now accepts `POST /v1` with a JSON request body.
The supported operations in this increment are:

```json
{"op":"open","dsn":"mariadb://user:pass@127.0.0.1:3306/database"}
{"op":"exec","dbid":"<id returned by open>","sql":"CREATE TABLE ..."}
{"op":"close","dbid":"<id returned by open>"}
```

`open` returns a generation-safe manager ID as a decimal JSON string. The
connection remains open in the server's `FlatDbmarManager`; `exec` and `close`
operate on that exact ID. IDs are not credentials: every request still requires
the bridge Bearer token. The manager serializes operations and rejects stale or
foreign IDs. SQL is executed by the existing DBMAR runtime, not by a second SQL
implementation. No retry is performed after a request failure.

Build and run the transport/authentication smoke test:

```sh
make test-dbmar-bridge-transport dbmar=1 dbmar_compile=0
```

For live DBMAR validation, point `FLAT_DBMAR_DSN` at a disposable test database
and run:

```sh
make test-dbmar-bridge-live dbmar=1 dbmar_compile=0
```

The live test opens one persistent connection, creates and inserts into a
connection-local temporary table, closes the ID, and verifies that a second
close is rejected. This increment intentionally does not implement SELECT row
streaming, prepared statements, per-client ownership, or admin endpoints.

The bridge executable is force-rebuilt by the Makefile target on each test
invocation. This avoids accidentally reusing a stale `bin/dbmar_bridge_server`
left by an earlier stage when an archive is extracted over an existing working
tree and file timestamps make the old binary appear newer than its sources.
The live test also waits for the child process's own listener-ready log line
before sending protocol requests, and fails with the server log if bind/startup
fails. This prevents a different process already occupying the test port from
being mistaken for the server under test.

### Stage1071 Rev3 diagnostics

When the bridge rejects a DBMAR manager operation, the JSON response now
includes an escaped `detail` field containing the manager's diagnostic text.
The live test captures non-2xx response bodies and prints the HTTP status plus
JSON body, rather than allowing `curl -f` to hide the useful server response.
This is diagnostic output for the loopback development bridge; do not expose
sensitive DSN credentials in diagnostic strings or logs.

### Stage1071 Rev4 – expected invalid-handle response

The live protocol test now distinguishes successful requests from the deliberate
negative lifecycle check. The first `close` must return HTTP 200; the second
`close` for the same `dbid` must return HTTP 400 with
`error=dbmar-close-failed` and `detail=dbmar.invalid-handle`. The test helper
accepts only the explicitly requested status for that request, so unexpected
HTTP errors remain failures and the response body remains visible.


## Prepared statements over the HTTP bridge (Stage1072)

Protocol v1 supports `prepare`, `bind`, `step`, and `finalize` in addition to
`open`, `exec`, and `close`. A prepared statement is owned by the connection
identified at prepare time. The manager validates the generation-safe statement
ID and serializes each operation. `bind` accepts JSON scalar values (`null`,
boolean, number, or string) at a 1-based parameter index. `step` returns
`hasRow` and a `columns` array for the current row; a subsequent call reports
`hasRow:false` at end of results. `finalize` releases the statement. Closing its
connection also invalidates any remaining statements.

The live test exercises `SELECT ?`, binds integer `42`, verifies one returned
row and end-of-results, then finalizes the statement before closing the
connection. Complex JSON values are not supported as SQL bind parameters.


## Stage1073 – concurrent HTTP clients and connection lifecycle

The HTTP accept loop dispatches each accepted client to a worker thread. The
shared manager is still the sole owner of DBMAR connection and statement state;
its mutex serializes manager calls. The live test exercises two distinct
connections concurrently, verifies MariaDB session-variable isolation, and
checks that closing a connection invalidates a statement that was still active
on that connection. Server shutdown drains active workers before manager
destruction.


## Stage1074 – bridge client ownership

The authenticated `hello` operation creates a random 128-bit session capability:

```json
{"op":"hello"}
```

The response contains a 32-character lowercase hexadecimal `session` value.
Every subsequent `/v1` operation must include that value. A connection opened
by a session is owned by that session; its `dbid` cannot be used or closed by a
different session. Prepared statements inherit the owner of their parent
connection and cannot be bound, stepped, or finalized by another session.
Closing a connection removes its statement ownership entries. `logout` releases
a session only when it has no active connections or statements. The bridge
still requires the configured Bearer token on every request; the session value
is an additional per-client capability, not a replacement for HTTP
authentication. Session capabilities must be kept secret by the client.


### Stage1074 Rev2 ownership/lifecycle correction

Ownership checks now distinguish a live resource owned by another session
(HTTP 403) from a stale or already-closed ID (delegated to
`FlatDbmarManager`, preserving its HTTP 400 `dbmar.invalid-handle` response).
The live test keeps its second connection open until the cross-session
ownership assertions have run, so those checks exercise a real foreign-owned
connection and statement rather than an already-closed ID.

## Stage1075 – session lifecycle and registration revalidation

Session logout returns HTTP 409 while the session still owns a live connection
or statement; the session remains usable and can close its resources before
retrying logout. After successful logout, the released 128-bit capability is
rejected even after a later `hello` allocates a session.

Resource registration now revalidates the original session capability while
holding the ownership mutex. This closes the open/logout race where an `open`
request could resolve a session slot, pause while another request logged that
session out, and then accidentally register its new connection against a
replacement session that reused the slot. If revalidation fails, the newly
opened manager connection is closed and the request returns the existing
capacity-style failure rather than transferring ownership.

### Stage1076 – authenticated read-only administration

The loopback bridge exposes three bearer-authenticated read-only endpoints:

- `GET /admin/status`: bridge readiness plus active session, connection, and statement counts.
- `GET /admin/connections`: active connection IDs and the number of active statements owned by each connection.
- `GET /admin/stats`: aggregate session, connection, and statement counts.

These endpoints require a separate `Authorization: Bearer ...` token configured with `FLAT_DBMAR_BRIDGE_ADMIN_TOKEN`; the `/v1` client token is not accepted. They do not expose DSNs, passwords, session capabilities, or SQL text, and they do not mutate connections or transactions. `/health` remains a minimal unauthenticated liveness endpoint.

### Stage1077 – separate admin authentication and connection close

Set `FLAT_DBMAR_BRIDGE_ADMIN_TOKEN` to a secret distinct from
`FLAT_DBMAR_BRIDGE_TOKEN`. All `/admin/*` routes require this admin token;
normal client credentials are rejected. If no admin token is configured, the
admin API responds with `503` and remains unavailable.


The admin API also supports `POST /admin/connections/{dbid}/close`. This
operation closes the selected manager connection regardless of its owning
client session, then removes the bridge's connection and child-statement
ownership records. The owning session remains active and can log out once its
other resources have been released. The operation returns `404` when the
manager no longer recognizes the connection ID. It does not accept a DSN,
SQL statement, or client session capability.


### Stage1078 – administrative close-all with explicit confirmation

The admin API supports `POST /admin/connections/close-all`. The request must
include `X-DBMAR-Confirm: CLOSE-ALL`; otherwise the bridge returns HTTP 400
with `confirmation-required` and leaves all connections untouched. The response
reports the number of connections closed. This operation closes every active
manager connection and invalidates all associated prepared statements, while
leaving the HTTP bridge and client sessions running. It does not stop MariaDB.

The manager performs the close sweep while holding its manager mutex, so a
concurrent manager open or statement operation cannot interleave with the
sweep. The bridge also serializes connection registration against close-all,
preventing a just-opened connection from escaping the administrative sweep or
being left without an ownership record. This is a destructive operation:
active transactions may be rolled back by MariaDB when their connections close.


### Stage1080 – connection activity tracking

The admin connection list and detail endpoint expose `idleForMs`, the elapsed
monotonic time since the last successful DBMAR operation associated with the
connection. The timer starts when the connection is registered and is refreshed
after successful `exec`, `prepare`, `bind`, `step`, and `finalize` operations.
Statement operations refresh the activity time of their parent connection.
The value is an elapsed duration, not a wall-clock timestamp, and is intended
for display/sorting in the admin UI. This stage does not expire or close idle
connections automatically. Failed requests and administrative inspection do
not refresh activity.

### FLEditor Settings → DBMAR (Stage1081)

FLEditor now includes an initial read-only DBMAR administration panel under
Settings → DBMAR. Enter the bridge URL and the separate admin bearer token,
then choose **Connect / Refresh**. The panel displays bridge session,
connection, and statement counts plus each active connection's ID, statement
count, and idle duration. The URL preference may be saved locally; the admin
token is kept only in the page's JavaScript memory and is not written to
localStorage or sessionStorage. Use **Clear token** to discard it.

The panel calls `GET /admin/status`, `GET /admin/connections`, and
`GET /admin/stats`. It is read-only in this stage: it does not close
connections or execute SQL. For cross-origin browser access, configure the
exact FLEditor origin with `FLAT_DBMAR_BRIDGE_ADMIN_ORIGIN` (scheme, hostname,
and port, without a path), for example `https://fleditor.example.test`. The
bridge adds CORS headers only for that exact origin on `/admin/*` and handles
OPTIONS preflight. It never emits wildcard CORS. Requests without an Origin
header remain usable by command-line clients; browser admin requests still
require the separate admin bearer token. CORS is not authentication.

The browser may additionally enforce local-network access restrictions and
mixed-content rules. In particular, an HTTPS-hosted FLEditor may be unable to
fetch an HTTP bridge URL depending on browser policy. Validate from the actual
Android browser and hosting origin.

### Bridge bind address and port (Stage1082)

The listener address and port can be configured independently:

```sh
export FLAT_DBMAR_BRIDGE_BIND=127.0.0.1
export FLAT_DBMAR_BRIDGE_PORT=8765
```

`FLAT_DBMAR_BRIDGE_BIND` accepts an IP address or a hostname resolvable by the
operating system. The default remains `127.0.0.1`. `FLAT_DBMAR_BRIDGE_PORT`
accepts `1` through `65535`; the default remains `8765`. The legacy positional
`[port]` argument, when supplied, overrides `FLAT_DBMAR_BRIDGE_PORT`.

For LAN access, bind to the machine's LAN address (for example
`192.168.1.50`) or deliberately to `0.0.0.0` for all IPv4 interfaces. Binding
to a non-loopback address exposes the HTTP listener to that network: configure
firewall rules and keep both bearer tokens strong. The bind address is not a
substitute for authentication. An address such as `0.0.0.0` is a server bind
setting, not a URL that should be entered in FLEditor; use the machine's
reachable LAN IP or hostname in the FLEditor Bridge URL.


### FLEditor DBMAR admin actions (Stage1084)

The Settings → DBMAR panel can inspect one connection with `GET
/admin/connections/{dbid}`, close one connection with `POST
/admin/connections/{dbid}/close`, or close all connections with `POST
/admin/connections/close-all` and `X-DBMAR-Confirm: CLOSE-ALL`. The UI asks
for confirmation before either destructive action. Closing a connection also
invalidate its prepared statements; close-all affects every active client
session. The browser preflight allowlist includes the `X-DBMAR-Confirm` header
when an exact admin Origin is configured.


### Stage1085 – FLEditor SQL Console

Settings → DBMAR now includes an SQL Console. Select **SQL Console** beside
an active DBID, enter one or more SQL statements, choose a per-result row cap
(1–256), and execute. The request is sent to the authenticated admin endpoint
`POST /admin/connections/{dbid}/query` with JSON `{ "sql": "...",
"maxRows": 100 }`. The endpoint executes on the selected existing manager
connection, under the manager mutex; it does not open a second connection.

The bridge enables Connector/C multi-statements on DBMAR connections so the
console can execute batches and return multiple result sets. Result-set
columns and rows are returned, with SQL NULL represented as JSON `null` and
other values represented as strings. Non-result statements report
`affectedRows` and `lastInsertId`. Rows beyond the configured cap are drained
from the client result and marked `truncated`; this does not limit the SQL
operation itself. The response is bounded to 1 MiB. SQL errors are returned as
admin query errors rather than being silently retried.

The console intentionally permits transaction-control and data/schema-changing
SQL. `COMMIT`, `ROLLBACK`, `START TRANSACTION`, DDL, DML, and multi-statement
batches operate on the selected live connection and therefore affect the
program that owns it. No transaction is committed or rolled back automatically.
The MariaDB/MySQL account's own privileges remain authoritative. This is a
privileged admin operation; the UI displays a shared-connection warning.

The SQL Console does not yet create dedicated admin connections; that remains
future work. Live MariaDB integration coverage is included in
`test_bridge_live.sh`: multi-result SELECT, transaction-control batch, and
unknown-DBID handling.


### Dedicated administrative connections and SQL Console (Stage1085)

The admin API can open an independent persistent DBID with
`POST /admin/connections/admin` and JSON `{ "dsn": "mysql://..." }`. These
connections are owned by the admin console rather than a `/v1` client session.
They use the same full SQL Console endpoint as shared connections, but their
session variables and transaction state are independent of every FlatL program.
The DSN is accepted only on create and is not returned by list/detail responses.
The admin panel labels connection types as `shared` and `admin`; close-all
closes both types.

### Stage1093 — Native DBMAR metadata and counters over `/v1`

The authenticated client protocol now exposes the remaining row/metadata
helpers needed by the planned WASM connector:

```json
{"op":"columnCount","stmtid":"<stmtid>"}
{"op":"columnName","stmtid":"<stmtid>","index":0}
{"op":"columnNames","stmtid":"<stmtid>"}
{"op":"row","stmtid":"<stmtid>"}
{"op":"rowObj","stmtid":"<stmtid>"}
{"op":"affectedRows","dbid":"<dbid>"}
{"op":"lastInsertId","dbid":"<dbid>"}
```

Each request also includes the authenticated `session`. Metadata and row
operations return their FlatValue as `value`, serialized with FlatL's JSON
codec. `affectedRows` and `lastInsertId` return decimal strings to preserve the
full 64-bit value across JavaScript JSON handling. Statement and connection
ownership checks are the same as for the existing protocol operations.

### Stage1097 – typed WASM connector API tests

`test_wasm_typed_api.c` exercises the typed C API and the backend adapter against a stub HTTP transport. It checks DSN JSON escaping, open/prepare remote-ID mapping, bind/step/metadata, finalize and close, backend init/validation/open/exec/close and missing-environment failure. It also verifies that client destruction drains unfinalized statements, closes open connections, and logs out in that order. This is a host unit test of request construction and handle lifecycle; it is not a live Bridge/MariaDB or browser-WASM test. The backend adapter regression also verifies that a 70,000-byte scalar string bind is serialized without the former fixed 64 KiB ceiling.

### Stage 1103 — WASM backend prepared statements

The WASM backend adapter now forwards the prepared-statement and result-reading operations (`prepare`, scalar `bind`, `step`, `column`, `finalize`, metadata, `row`, `rowObj`) and connection counters through the typed Bridge client. Structured list/object bind values remain unsupported because the backend-neutral bind callback currently does not receive a collection pool. A strict host C syntax check is part of this stage; Emscripten/browser end-to-end validation still requires the user's Emscripten and Bridge/MariaDB environment.


### Stage1107 — DBMAR WASM error and session recovery

The typed-client stub test additionally covers failed authentication at `hello`
(HTTP 401), Bridge transport failure during session creation, SQL/Bridge error
propagation (HTTP 400 with both error code and detail), and recovery after a
SQL error without discarding a healthy session. It verifies that operations on
a locally closed handle fail without another HTTP request and that a fresh
connection can be opened on the same healthy session.

An explicit Bridge `invalid-session` response (HTTP 403) permanently marks the
client session invalid. Further operations fail locally; the connector does
not replay the failed operation, automatically re-authenticate, or fall back
to the Native backend. The caller must create a new backend/client to obtain a
new Bridge session. This behavior is intentionally distinct from SQL errors,
which do not poison a healthy Bridge session.

### Stage1110: Native-aligned WASM close and session shutdown

The WASM client retires local statement and connection handles even when a
remote `finalize` or `close` request fails. Closing a connection attempts all
child finalizers and then the connection close; the first remote error is
returned to the caller, but it does not leave stale local handles. Client
shutdown remains best-effort and always attempts Bridge `logout` after local
resource cleanup. Bridge `logout` now invalidates the session and best-effort
finalizes/closes every statement and connection owned by that session. TTL or
heartbeat cleanup is intentionally not part of this stage.

Stage1113 preserves exact signed/unsigned whole-number payloads in the Bridge
`bind` request path. The general FlatL JSON parser represents JSON numeric
literals as f64, which can round integer values above 2^53. The DBMAR Bridge
now parses integer bind tokens directly into FlatL's signed/unsigned 64-bit
whole-number representation; decimal and exponent tokens continue through the
existing JSON parser. The live Bridge test binds `9007199254740993` and checks
that the returned SQL value retains the exact integer.

Stage1114 preserves FlatL whole-number payloads through general JSON parsing and
stringification and the FLJ1 direct JSON serializer. Integer JSON tokens are
stored as exact S64/U64 values when in range; decimal/exponent tokens retain
F64 semantics, and integer overflow is rejected rather than rounded. Native
DBMAR unsigned integer binds now set `MYSQL_BIND.is_unsigned` and use a U64
backing buffer. The live Bridge regression additionally checks `UINT64_MAX`
through `CAST(? AS UNSIGNED)`.
