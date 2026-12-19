# Stage1084 — FLEditor DBMAR connection actions

## Scope

Add safe administration actions to Settings → DBMAR using the existing authenticated admin endpoints. No new server-side connection lifecycle semantics are introduced.

## Changes

- Add a Details action for each connection using `GET /admin/connections/{dbid}`.
- Add a Close action using `POST /admin/connections/{dbid}/close`, with a browser confirmation.
- Add Close all connections using `POST /admin/connections/close-all`, the required `X-DBMAR-Confirm: CLOSE-ALL` header, and a browser confirmation explaining that all client sessions are affected.
- Refresh the status, counters, and connection list after successful close actions.
- Extend the exact-origin CORS preflight allowlist to include `X-DBMAR-Confirm`, required by the browser for close-all.
- Keep the admin token in page memory only. Do not expose DSNs, passwords, session capabilities, or SQL text.

## Validation

- `node --check docs/fleditor_site/js/fleditor-settings.js` passed.
- `make test-dbmar-bridge-transport dbmar=1 dbmar_compile=0` passed, including CORS preflight for `authorization, x-dbmar-confirm` and rejection of an untrusted header/origin.
- Bundled Connector/C (`dbmar_compile=1`) could not compile in this environment because the bundled external tree lacks generated `mariadb_version.h`; this is an environment/source-bundle limitation, not a Stage1084 code failure.
- Live MariaDB integration and real Android browser testing were not run in this environment.

## Safety notes

Closing one connection invalidates its active prepared statements. Close-all affects every active connection across client sessions. Both operations require the separate admin token; close-all additionally requires the explicit confirmation header and UI confirmation.
