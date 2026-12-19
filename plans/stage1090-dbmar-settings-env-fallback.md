# Stage1090 — DBMAR Settings Input Override / Env Fallback

## Goal

Allow Settings → DBMAR to read its configuration from the FLEditor project Env tab while preserving manual per-field overrides.

## Environment keys

- `DBMAR_BRIDGE_URL` — DBMAR Bridge base URL.
- `DBMAR_ADMIN_TOKEN` — admin bearer token (mark Secret in Env).
- `DBMAR_DSN` — DSN used to create a dedicated admin connection (mark Secret in Env).

## Precedence

Each setting is resolved independently:

1. A non-empty, trimmed value in its DBMAR Settings input wins.
2. If the input is empty, the matching Env entry is used.
3. If both are empty, Bridge URL falls back to `http://127.0.0.1:8765`; token and DSN remain unavailable and produce explicit guidance.

Whitespace-only input is treated as empty. Env entries are read from the current FLEditor Env preferences and are not rewritten or copied into the DBMAR inputs.

## Security and lifecycle

- Admin token and DSN inputs remain password fields.
- The token is not persisted to browser storage.
- The DSN is sent only to the authenticated bridge when creating the dedicated admin connection.
- Clearing the manual token input does not delete the Env entry; the Env fallback remains active.
- A manually entered Bridge URL continues to use the existing local-storage override. Clearing that input removes the stored override so Env fallback can take effect.

## Validation

- JavaScript syntax check for `docs/fleditor_site/js/fleditor-settings.js`.
- Manual FLEditor verification should cover each field independently: manual override, Env fallback, and whitespace-only input.
