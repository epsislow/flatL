# Stage1091 — DBMAR Env key aliases and auth diagnostics

## Changes
- DBMAR Settings reads Env values afresh from the same FLEditor Env preferences store.
- Manual non-empty inputs retain precedence over Env values.
- Env lookup is case-insensitive and trims whitespace.
- Bridge URL accepts `DBMAR_BRIDGE_URL` and `FLAT_DBMAR_BRIDGE_URL`.
- Admin token accepts `DBMAR_ADMIN_TOKEN` and `FLAT_DBMAR_BRIDGE_ADMIN_TOKEN`.
- Dedicated admin DSN accepts `DBMAR_DSN` and `FLAT_DBMAR_DSN`.
- Authentication errors identify the selected source (manual input or Env key) without revealing the token and remind the user to match the server's `FLAT_DBMAR_BRIDGE_ADMIN_TOKEN`.

## Validation
- JavaScript syntax check and source-level inspection.
- Runtime verification remains required in Termux/browser because the bridge token is supplied by the user's running server process.
