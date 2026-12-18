# DBMAR examples (native `flvm` only)

These samples are listed in the FLEditor examples tree for learning and copy-paste, but they **do not run in the browser WASM playground**. Module `dbmar` uses MariaDB Connector/C and needs a native `bin/flvm` built with `make flvm dbmar=1`.

**Contrast with `dbsl/`:** the `dbsl` playground samples compile SQLite into WASM and run entirely in the browser. For remote SQL in the editor, use **`dbsl`** (file or `:memory:` in WASM) or HTTP to your own backend—not `dbmar.open` from WASM.

| File | Topic |
|------|--------|
| `connect_select1.fl` | `open` + `SELECT 1` (MariaDB :3307) |
| `connect_crud.fl` | prepare, `bind`, `step`, `column` |
| `crud_literal_dsn.fl` | full CRUD + parameterized insert |
| `bind_types.fl` | BOOL / NULL / TEXT bind round-trip |
| `rowobj_while.fl` | `bind` + `while` seed; `rowObj` + `while` scan |
| `binds_list.fl` | `dbmar.binds(stmt, LIST)` insert + query |
| `row_metadata.fl` | `columnCount` / `columnNames`, `row`, `rowObj` last-wins |
| `mysql_dsn.fl` | same smoke test on MySQL Docker :3308 |

## Run locally

1. Start a fixture from `test/dbmar/README.md` (Docker MariaDB on port **3307** or MySQL on **3308**).
2. `make flvm dbmar=1 flc dbmar=1`
3. `bin/flvm docs/fleditor_site/examples/dbmar/<sample>.fl`

Literal DSN strings match the local Docker credentials (`flatl` / `flatl`, database `flatl_test`).