# DBSl examples

These examples use the optional SQLite native module. Build with `dbsl=1` (the native default), then compile/run an example with `bin/flc` and `bin/flvm`.

| File | Demonstrates |
|---|---|
| `01_memory_crud.fl` | In-memory database, schema, parameterized insert/query, update and delete. |
| `02_file_database.fl` | File-backed database created at a path. |
| `03_values_and_types.fl` | NULL, BOOL, INTEGER, REAL and TEXT binding/reading. |
| `04_transaction.fl` | `BEGIN`, `COMMIT` and `ROLLBACK` through `dbsl.exec`. |

All statement handles are explicitly finalized before the connection is closed.
