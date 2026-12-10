# Stage 819 — DBSl test hardening

## Goal

Harden the native SQLite driver before adding more database APIs. Keep SQL schema
management in SQL (`dbsl.exec`) and validate the actual behavior of table
creation, constraints, parameter binding, row iteration, and statement lifecycle.

## Added coverage

- `006_create_crud`: CREATE TABLE with primary key/autoincrement, NOT NULL,
  UNIQUE, DEFAULT, CHECK, then INSERT/SELECT/UPDATE/DELETE.
- `007_bind_types`: integer, real, boolean, quoted text, empty string, and NULL
  parameters.
- `008_blob_columns`: read a BLOB containing zero and non-text bytes as a
  binary-safe FlatL string.
- `009_select_rows`: multiple rows and columns through repeated `step` calls.
- `010_null_defaults`: SQLite DEFAULT and NULL behavior.
- `011_constraint_error`: UNIQUE constraint violation.
- `012_prepare_multiple`: reject multiple statements in `prepare`.
- `013_close_active`: reject closing a connection with an active statement.
- `014_step_done`: repeated `step` after completion remains false.
- `015_finalize_twice`: reject reusing a finalized statement handle.
- `016_bind_strings`: quoted text, long text beyond the inline string size, and Unicode.
- `017_schema_constraints`: foreign-key schema, join, DROP TABLE, and recreation.

## API decisions

- No `dbsl.createTable` helper: table creation and schema changes remain SQL.
- `dbsl.exec` handles DDL and non-row SQL; `dbsl.prepare` handles one statement.
- No new FlatL types or implicit ORM layer.
- BLOB reading is tested independently from TEXT binding. The current public
  `bind` contract binds FlatL strings as SQLite TEXT; no BLOB bind API is added.

## Verification

- `make -B flc` passed.
- FLC compilation passed for all new DBSl cases 006–015.
- `make flvm` did not complete within the available 200-second build window;
  runtime execution of the new cases is therefore not claimed. Run targeted
  cases on the user's native environment after rebuilding `flvm`.
- No full test suite was run.
