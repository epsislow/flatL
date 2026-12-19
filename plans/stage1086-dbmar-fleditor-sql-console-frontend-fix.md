# Stage1086 – DBMAR FLEditor SQL Console frontend request fix

## Scope

- Fix the FLEditor DBMAR SQL Console frontend request path after live verification proved the DBMAR bridge endpoint accepts the same DBID and SQL JSON payload when called directly with curl.
- Advance the `fleditor-settings.js` cache-busting query version so browsers cannot keep using the previous DBMAR settings script.
- Snapshot the textarea value as a string and build an explicit `{ sql, maxRows }` request object before dispatch.
- Add a focused Node smoke test for the textarea/request contract and expose it as `make fleditor-dbmar-sql-smoke`.

## Non-goals

- No DBMAR bridge, manager, MariaDB connector, transaction, durability, or SQL execution semantics changes.
- No automatic commit/rollback or retry behavior.
- No changes to the shared PROGRAM vs dedicated ADMIN connection ownership model.

## Validation

- `node --check docs/fleditor_site/js/fleditor-settings.js`
- `node test/fleditor/dbmar_sql_console_smoke.js`

Live browser validation remains required: hard-refresh FLEditor, select the existing dedicated DBID, and execute SQL from the textarea. Verify that result sets appear in the UI.
