# Stage1085 – DBMAR FLEditor SQL Console

## Scope

Add a privileged SQL Console to Settings → DBMAR. The console selects an
existing active DBID and executes SQL on that persistent connection. It does
not open a separate connection.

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
- Dedicated admin connections are intentionally deferred to a later stage.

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
- Shell syntax check for the live integration script.
- DBMAR bridge transport test with system Connector/C.
- Live test script extended for multi-result queries, transaction commands,
  and unknown DBID rejection. It requires a disposable `FLAT_DBMAR_DSN` and
  must be run by the user in the configured MariaDB/MySQL environment.
- Bundled Connector/C build remains blocked in this environment by the
  pre-existing missing `mariadb_version.h` generated header.
