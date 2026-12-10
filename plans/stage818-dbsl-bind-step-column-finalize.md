# Stage 818 — DBSl Bind, Step, Column & Finalize

## Scope

Extend the native SQLite module with prepared-statement parameter binding, row stepping, column extraction, and explicit statement finalization.

## API

- `dbsl.bind(stmt, index, value)`: one-based SQLite parameter index; supports FlatL null, bool, number, and string.
- `dbsl.step(stmt)`: returns true for `SQLITE_ROW`, false for `SQLITE_DONE`.
- `dbsl.column(stmt, index)`: zero-based column index; maps SQLite NULL, INTEGER, REAL, TEXT, and BLOB to existing FlatL values. TEXT and BLOB are binary-safe strings.
- `dbsl.finalize(stmt)`: releases the prepared statement and returns true.

## Lifecycle

Statements remain owned by their VM and connection. `dbsl.close(db)` continues to rely on SQLite's busy protection when a statement remains active. VM teardown finalizes outstanding statements before closing connections.

## Verification

- `make -B flc`: passed.
- FLC compilation of DBSl test programs 004 and 005: passed.
- FLC compilation of `examples/native/dbsl_prepared.fl`: passed.
- C syntax-only compilation of `mod_dbsl.c`, `flat_dbsl_runtime.c`, `native_registry.c`, and `native_dispatch.c`: passed.
- `make flvm jwt=0` was attempted twice and exceeded the available 200-second execution window; therefore VM execution tests were not run in this environment.
- No full test suite was run.
