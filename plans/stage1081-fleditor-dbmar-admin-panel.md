# Stage1081 – FLEditor DBMAR Admin Panel

## Scope

Add the first read-only DBMAR administration view to FLEditor Settings.

## UI

- Add a DBMAR item to Settings navigation.
- Allow entering the bridge base URL and separate admin bearer token.
- Save only the bridge URL preference; keep the admin token in JavaScript
  memory only and provide a clear-token action.
- Fetch `/admin/status`, `/admin/connections`, and `/admin/stats` on demand.
- Display active sessions, connections, statements, and connection rows with
  dbid, active statement count, and idle duration.
- Use textContent for all server-supplied values.

## Security and limitations

- Read-only: no connection close controls and no SQL console in this stage.
- Never persist or log the admin token.
- The current bridge does not yet implement CORS/OPTIONS. Cross-origin browser
  requests can therefore be blocked; do not solve this with wildcard CORS.
  A narrowly scoped Origin allowlist or same-origin proxy must be designed and
  tested before relying on this panel in a hosted FLEditor deployment.
- Browser local-network permission policies may additionally affect access to
  `127.0.0.1`.

## Validation

- JavaScript syntax checked with `node --check`.
- Review DOM IDs and API response fields against the existing admin API.
- Live browser-to-bridge test remains required after secure CORS/proxy support.
