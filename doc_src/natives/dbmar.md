# Native dbmar — MariaDB / MySQL

`dbmar` connects FlatL to **MariaDB** and **MySQL** servers using MariaDB Connector/C. The API mirrors **`dbsl`** (15 functions); only `open` uses a **DSN/URI** instead of a file path.

**Native only** — not available in FLEditor WASM builds.

```flatl
use native dbmar
```

Build: `make flvm dbmar=1` (default `dbmar=0`; bundled connector with `dbmar_compile=1`).

## DSN

`dbmar.open(dsn)` accepts:

| Server | Scheme | Example |
|--------|--------|---------|
| MariaDB | `mariadb://` | `mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4` |
| MySQL 8 | `mysql://` | `mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4` |

Filesystem paths, `:memory:`, and project paths are rejected (`dbmar.open.dsn`).

Docker fixtures on `127.0.0.1` use **plain TCP** (no TLS on the server). `dbmar.open` turns off TLS enforcement by default so Connector/C does not require SSL when the listener is plaintext.

## API

Same 15 functions as [dbsl](dbsl.md): `open`, `close`, `exec`, `prepare`, `bind`, `step`, `column`, `finalize`, `columnCount`, `columnName`, `columnNames`, `row`, `rowObj`, `affectedRows`, `lastInsertId`.

- `bind` indices are **one-based**; `column` / `columnName` are **zero-based**.
- `row` / `rowObj` perform an internal `step`; **`null` at EOF**.
- `rowObj` duplicate column names: **last-wins**; empty names use `$0`, `$1`, … in `rowObj` only.
- `dbmar.close(db)` closes one connection only; it does **not** call global `mysql_library_end()`.

## Column types (server → FlatL)

| Wire / server type | FlatL |
|--------------------|--------|
| NULL | `null` |
| Integer family, FLOAT, DOUBLE | NUMBER |
| DECIMAL / NUMERIC | STRING |
| DATE, TIME, DATETIME, TIMESTAMP | STRING |
| TEXT, CHAR, BLOB, JSON | STRING (JSON as text) |

## External errors

Server failures set `panicExt*` with source **`mariadb`**. FlatL argument/handle errors use `dbmar.*` reasons only.

See [External errors — `panicExt*`](../PANIC_EXTERNAL_ERRORS.md).

## Local tests

`test/dbmar/README.md` — Docker compose and `FLAT_DBMAR_DSN`.