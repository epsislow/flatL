# Stage 1064 — DBSL result metadata and row fetch helpers

## Status

**Implemented** in the tree (runtime, natives, tests `dbsl/027`, docs). Extends the existing optional native/WASM `dbsl` module; does not change connection lifecycle, FLEditor IndexedDB project databases, or `:mem:name:` semantics.

## Goals

- Expose SQLite **result-set column metadata** after `dbsl.prepare()` on statements that return rows.
- Add ergonomic **row fetch** helpers that return FlatL **LIST** and **OBJECT** values without replacing `dbsl.step()` / `dbsl.column()`.
- Keep **identical value mapping** to today’s `dbsl.column()` for every cell.
- Ship the same surface on **Native and WASM** builds where `dbsl` is enabled.

## Non-goals

- No change to `dbsl.open`, project SQLite workspace, file-handle leases, or named-memory persistence.
- No `dbsl.fetch` alias; use `dbsl.row` / `dbsl.rowObj`.
- No separate duplicate-key error for `rowObj`; duplicate result column names use **last-wins** overwrite (see below).
- No `affectedRows` / `lastInsertId` in this stage — **Stage 1066** immediately after.
- No multi-result-set support.

## Agreed API additions

All functions require a valid prepared **statement** handle owned by the current VM.

| Function | Signature | Returns | Purpose |
|---|---|---|---|
| `dbsl.columnCount` | `dbsl.columnCount(stmt)` | NUMBER | Column count of the prepared statement’s result set. |
| `dbsl.columnName` | `dbsl.columnName(stmt, index)` | STRING | Single column name; `index` is **zero-based**. |
| `dbsl.columnNames` | `dbsl.columnNames(stmt)` | LIST of STRING | All column names in order; length equals `columnCount`. |
| `dbsl.row` | `dbsl.row(stmt)` | LIST or `null` | Advance one row; return values as a LIST, or `null` at end. |
| `dbsl.rowObj` | `dbsl.rowObj(stmt)` | OBJECT or `null` | Advance one row; return values as an OBJECT keyed by column names, or `null` at end. |

Existing APIs (`dbsl.step`, `dbsl.column`, …) remain unchanged.

## Column metadata semantics

- Metadata is read from SQLite via `sqlite3_column_count()` and `sqlite3_column_name()` on the underlying `sqlite3_stmt`.
- Safe to call **after `prepare`**, before or after row iteration. Metadata does not change for the lifetime of that prepared statement.
- **`columnCount`**: non-negative integer. For statements with no result columns (typical `INSERT`/`UPDATE`/`DELETE` without `RETURNING`), returns `0`.
- **`columnName(stmt, index)`**:
  - Valid when `0 <= index < columnCount`.
  - Invalid index → native failure with reason **`dbsl.column.name.index`** (same spirit as **`dbsl.column.index`**).
  - Returns the SQLite-reported name (alias, table column, or expression label).
- **`columnNames(stmt)`**:
  - Returns an empty LIST when `columnCount == 0`.
  - For each zero-based index `i`, the *i*-th list element equals `columnName(stmt, i)` (spec notation; see below for FlatL access).

### Synthetic names for `rowObj`

When SQLite returns **NULL or empty** name for column `i`, `rowObj` uses the synthetic key **`$<i>`** with zero-based `i` (e.g. `$0`, `$1`). Document that portable SQL should use explicit `AS` aliases when humans rely on stable object keys.

### Duplicate column names in `rowObj` (last-wins)

The same situation arises in **SQLite and MySQL/MariaDB**: a `SELECT` can expose multiple result columns with the **same display name** (joins, repeated fields, multiple `AS id`, etc.).

- **`columnNames`** returns every name in order, including repeats (e.g. `["id", "id", "id"]`).
- **`row`** returns every value in order (e.g. three distinct numbers/strings).
- **`rowObj`** builds one OBJECT key per distinct string key; when several columns share the same resolved name (after the synthetic `$i` rule), **later columns overwrite earlier ones** (**last-wins**), matching familiar MySQL client behavior.

Example (conceptual SQL):

`SELECT test.id, connector.id, userName AS id FROM …`

→ `row()` yields three values; `rowObj()` yields a single field `id` whose value is the **third** column (`userName` alias). Use **`row`** when you need all positional values.

Key comparison is **case-sensitive** (exact bytes from SQLite). `Id` and `id` are different keys.

## Row fetch semantics (`row` / `rowObj`)

Both functions perform **exactly one** internal `sqlite3_step()`:

1. **`SQLITE_ROW`**: build and return LIST or OBJECT from the **current** row.
2. **`SQLITE_DONE`**: return **`null`** (normal end of result set; not a panic).
3. Any other SQLite result → same panic / external-error path as **`dbsl.step`** today (`sqlite3` provider, primary/extended codes).

### Value mapping (per cell)

Same table as `dbsl.column()`:

| SQLite class | FlatL value |
|---|---|
| `NULL` | `null` |
| `INTEGER` | NUMBER |
| `REAL` | NUMBER |
| `TEXT` | binary-safe STRING |
| `BLOB` | binary-safe STRING |

### LIST shape (`row`)

- Length = `columnCount` at the time of the call.
- For each zero-based `i`, the *i*-th list element equals what `dbsl.column(stmt, i)` would return on the current row.

### OBJECT shape (`rowObj`)

- One field per column index `i`.
- Key = resolved column name (synthetic `$i` when needed).
- Value for that key equals the *i*-th cell of the positional row (same mapping as `dbsl.row` for that step).

### Spec notation vs FlatL syntax

FlatL has **no** `value[index]` subscript on LIST/OBJECT returns. Invariants below are **pseudocode**; in real programs use **`list.get`** / **`obj.get`** (declare `use native list` / `use native obj` as needed):

| Spec (not valid FlatL) | FlatL |
|---|---|
| `columnNames(stmt)[i]` | `dbsl.columnName(stmt, i)` or `list.get(names, i)` when `names = dbsl.columnNames(stmt)` |
| `row(stmt)[i]` | `dbsl.column(stmt, i)` on the current row after `step`, or `list.get(cells, i)` when `cells = dbsl.row(stmt)` and `cells != null` |
| `rowObj(stmt).name` | `obj.get(row, 'name')` when `row = dbsl.rowObj(stmt)` and `row != null` |

### Interaction with manual cursor use

- **Recommended**: use either the **classic** path (`step` + `column`) or the **row** path (`row` / `rowObj`) on a given statement, not interleaved. If interleaved, behavior follows SQLite statement position after whichever call last stepped.
- `row` / `rowObj` **do not** read a row without stepping; they always advance first.

## Resolved defaults (Stage 1064 decisions)

| Topic | Decision |
|---|---|
| `column` after `row` / `rowObj` | **Allowed** on the same row without another `step` (redundant if LIST/OBJECT already held). |
| Re-run same prepared `SELECT` after EOF | **No** `sqlite3_reset` in `dbsl`; prepare again or use a new statement. |
| `rowObj` duplicate display names | **Last-wins** overwrite; not an error. |
| `columnName` for empty SQLite name | Return **`""`** (or whatever SQLite reports); synthetic **`$i`** keys apply only in **`rowObj`**. |
| LIST/OBJECT size | Subject to normal FlatL VM limits (below); **no change** to those caps in DBSL work. |

### FlatL collection limits relevant to `row` / `rowObj`

Rows do not bypass language limits. Building a LIST or OBJECT uses the same caps as everywhere else ([LANGUAGE_TYPES.md](../doc_src/LANGUAGE_TYPES.md)):

| Limit | Value | Effect on DBSL |
|---|---|---|
| `FLAT_LIST_MAX_ELEMS` | **1024** | `row` / `columnNames` panic **`list.elems`** if the result has more than 1024 columns. |
| `FLAT_OBJ_MAX_KEYS` | **128** | After last-wins, `rowObj` panics **`object.full`** only if distinct keys exceed 128 (rare; duplicate names reduce key count). |
| `FLAT_OBJ_KEY_MAX` | **127** bytes | Very long column names may fail object field insertion. |
| `FLAT_COLL_MAX_LISTS` / `FLAT_COLL_MAX_OBJECTS` | 2048 / 256 live values | Many large rows retained at once can hit **`list.full`** / **`object.full`**. |
| String pool | 64 MiB total (typical) | Huge TEXT/BLOB cells in one row can hit **`pool.full`**. |

A normal query (tens of columns, modest cell size) stays far below these caps. “No limit” in the sense of SQL does not apply: the VM enforces the same bounds as `list.pack` or JSON arrays.

### Example (canonical FlatL)

```flatl
use native dbsl
use native list
use native obj

#main
  db = dbsl.open(':memory:')
  dbsl.exec(db, 'CREATE TABLE users (id INTEGER, name TEXT, active INTEGER)')
  dbsl.exec(db, 'INSERT INTO users VALUES (12, ''Bob'', 1)')

  q = dbsl.prepare(db, 'SELECT id, name, active FROM users')
  names = dbsl.columnNames(q)
  dbsl.columnName(q, 0) -> c0
  list.get(names, 1) -> c1

  while true
    row = dbsl.rowObj(q)
    if row == null
      break
    obj.get(row, 'name') -> name
    io.outln(name)
  dbsl.finalize(q)
  dbsl.close(db)
  OK
```

Positional row LIST (separate statement or second pass), same connection:

```flatl
  q2 = dbsl.prepare(db, 'SELECT id, name FROM users')
  while true
    cells = dbsl.row(q2)
    if cells == null
      break
    list.get(cells, 0) -> id
    list.get(cells, 1) -> name
  dbsl.finalize(q2)
```

## Error handling

- FlatL handle / argument errors → existing `dbsl.*` panic reasons; not labeled as SQLite errors.
- SQLite failures on step inside `row` / `rowObj` → populate generic external error (`sqlite3`) like `dbsl.step`.
- `~` modifier and `panicExt*` accessors behave like existing `dbsl` SQL operations.

## Implementation outline

1. **`src/lib/flat_dbsl_runtime.c`**: helpers for column metadata, row materialization (reuse `flat_dbsl_column` logic or shared static extractor), LIST build via `flat_list_build`, OBJECT build via `flat_obj_build` / `flat_obj_set_copy` patterns used elsewhere (e.g. DBLM).
2. **`src/lib/mod_dbsl.c`**: native entry points and panic reasons.
3. **`include/flat_native.h`**: new `FLAT_NATIVE_DBSL_*` IDs.
4. **`src/lib/native_registry.c`**, **`src/lib/native_dispatch.c`**: register and dispatch.
5. **Docs**: `doc_src/natives/dbsl.md`, API table in `doc_src/natives/README.md` (WASM row unchanged: still partial for project DB features, but these APIs work wherever `dbsl` works).
6. **Examples**: extend `examples/native/dbsl_prepared.fl` or add `examples/native/dbsl_row_metadata.fl`; optional `examples/wasm/dbsl_row.fl` if trivial.
7. **Tests** (`test/cases/dbsl/`, `case.toml` with `mods = "dbsl"`):
   - `columnCount` / `columnName` / `columnNames` on `SELECT` with aliases.
   - `columnName` invalid index → failure.
   - `row` ordering and types (NULL, bool-as-int, text, blob).
   - `row` returns `null` when exhausted.
   - `rowObj` last-wins when `columnNames` contains repeated names (e.g. three `id` columns).
   - `rowObj` keys match final object after last-wins (modulo synthetic `$i` cases).
   - `row` / `rowObj` SQLite error surfaces external error (e.g. constraint via stepped statement).

## Verification

- `make rebuild dbsl=1` (native).
- `make -f Makefile.wasm dbsl=1` when WASM coverage is required.
- `bin/run_tests` DBSL cases for new programs.
- `make docs` after `doc_src` updates.

## Follow-on

- **[Stage 1066 — DBSL `affectedRows` and `lastInsertId`](stage1066-dbsl-affected-rows-last-insert-id.md)** — next implementation stage after 1064.
- **[Stage 1065 — DBMAR](stage1065-dbmar-mariadb-mysql-client-module.md)** — after 1064 (and 1066 for full SQL parity shape); reuses metadata + row API from 1064 and insert/affected helpers from 1066.