# Stage1085 – DBMAR FLEditor SQL Console

## Scope

Add a privileged SQL Console to Settings → DBMAR. The console selects an
existing active DBID and executes SQL on that persistent connection. It also
allows the administrator to create dedicated persistent connections that are
owned by the admin console and independent of FlatL program sessions.

## Decisions

- Full SQL behavior: do not filter SQL by statement category. Server/account
  privileges determine what is permitted.
- Transaction-control commands are allowed and intentionally affect the
  owning program's connection and transaction state.
- No automatic COMMIT, ROLLBACK, reconnect, or retry.
- Multi-statement requests and multiple result sets are supported through
  Connector/C `CLIENT_MULTI_STATEMENTS` and `mysql_next_result()` draining.
- Result rows are capped per result set (1–256, default 100); excess rows are
  drained and marked truncated. The SQL itself is not limited by this display
  cap. The HTTP JSON response is bounded to 1 MiB.
- The manager mutex serializes console SQL with program operations on the
  same DBID.
- If response serialization fails after a streaming result has been started,
  consume the current result and all remaining result sets before returning;
  the persistent connection must be ready for the next command.
- Support two connection ownership classes in the admin panel:
  - `shared`: an existing DBID owned by a FlatL client session; console SQL
    intentionally changes the owning program's live connection/session state.
  - `admin`: a dedicated DBID opened by the admin console; it is not attached
    to a client session and has independent session variables and transactions.
- Both classes use the same manager/runtime connection pool, DBID namespace,
  SQL execution path, and server-side account privileges.
- Dedicated connections are created with the admin-only endpoint
  `POST /admin/connections/admin` and JSON `{ "dsn": "..." }`. The DSN is
  never returned by list/detail endpoints or logged by the bridge.
- Closing a dedicated connection does not affect a FlatL program. Closing a
  shared connection invalidates its active prepared statements and affects
  its owning program. `close-all` closes both classes.
- Client-session operations cannot access dedicated admin DBIDs because they
  are not registered as client-owned capabilities.

## Protocol

`POST /admin/connections/{dbid}/query`

```json
{"sql":"SELECT 1; SELECT 2","maxRows":100}
```

The endpoint requires the existing admin bearer token and normal admin CORS
policy. It returns an array of result sets. Column names and cell values are
strings, SQL NULL is JSON null, and non-result statements report affected rows
and last insert ID.

## Validation

- JavaScript syntax check.
- Shell syntax checks for the transport and live integration scripts.
- DBMAR bridge transport test with system Connector/C (including admin-only
  authentication and rejection of an empty dedicated DSN).
- Manager lifecycle smoke test with system Connector/C.
- Live MariaDB/MySQL integration is environment-dependent and remains to be
  run against a disposable configured database.
- Live test script extended for multi-result queries, transaction commands,
  unknown DBID rejection, dedicated admin connection create/list/detail/query/
  close, session-variable isolation from a shared connection, and close-all
  across both ownership classes. It requires a disposable `FLAT_DBMAR_DSN` and
  must be run by the user in the configured MariaDB/MySQL environment.
- Bundled Connector/C build remains blocked in this environment by the
  pre-existing missing `mariadb_version.h` generated header.
