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

Without TLS query parameters, `dbmar.open` does **not** require SSL (suitable for local Docker on plain TCP). For production servers that require encryption, add query parameters:

| Parameter | Example | Effect |
|-----------|---------|--------|
| `ssl` or `tls` | `ssl=true` | `MYSQL_OPT_SSL_ENFORCE` — connection must use TLS (`true` / `1` / `yes` / `on`; `false` forces plaintext). |
| `ssl-verify` | `ssl-verify=true` | Verify server certificate (needs a trusted `ssl-ca` when enabled). |
| `ssl-ca` | `ssl-ca=/etc/ssl/certs/ca.pem` | PEM trust anchor for the server cert. |
| `ssl-cert` | `ssl-cert=/path/client.pem` | Client certificate (optional mTLS). |
| `ssl-key` | `ssl-key=/path/client-key.pem` | Client private key. |
| `charset` | `charset=utf8mb4` | `MYSQL_SET_CHARSET_NAME` (default `utf8mb4`). |

Example (TLS required, custom CA):

`mariadb://app:secret@db.example.com:3306/app?ssl=true&ssl-ca=/etc/ssl/mariadb-ca.pem`

Local fixture (unchanged):

`mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4`

## API

Same surface as [dbsl](dbsl.md), including `binds(stmt, values)` for bulk parameter binding, plus the 15 core functions: `open`, `close`, `exec`, `prepare`, `bind`, `step`, `column`, `finalize`, `columnCount`, `columnName`, `columnNames`, `row`, `rowObj`, `affectedRows`, `lastInsertId`.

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

## Authentication (MySQL 8)

MySQL 8 defaults to **`caching_sha2_password`**. When `dbmar_compile=1`, FlatL’s vendored Connector/C build links that auth plugin **statically** (same for **`sha256_password`**), so `flvm` does not need `caching_sha2_password.so` at runtime.

With **`dbmar_compile=0`** (system `libmariadb` via pkg-config), auth support follows your distro packages.

## Examples (native `flvm`)

| File | Topic |
|------|--------|
| `examples/native/dbmar/01_connect_literal_dsn.fl` | open + `SELECT 1` |
| `examples/native/dbmar/02_crud_literal_dsn.fl` | CREATE / INSERT / prepare+bind / UPDATE / DELETE |

Literal DSNs match `test/dbmar/README.md` Docker fixtures.

## Local tests

`test/dbmar/README.md` — Docker compose and `FLAT_DBMAR_DSN`.