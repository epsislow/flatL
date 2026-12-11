# External errors — `panicExt*`

Native modules sometimes wrap an external dependency (SQLite, a network library, an operating-system API, or a UI backend). A short native panic reason identifies the failing FlatL operation, while the external error carries the dependency's full diagnostic message and optional numeric codes.

The external error is owned by the current VM (task-local). Its message is dynamically allocated, so it is not restricted by the 64-byte `panic_detail` field. A new external error replaces the previous one. Successful native calls do not clear it; a new VM/task starts without an external error.

## Accessors

These are global panic accessors and require no `use native` declaration:

| Function | Result | Meaning |
|---|---|---|
| `panicIsExt()` | BOOL | `true` when an external error is currently available. |
| `panicExtError()` | STRING or `null` | Full external diagnostic message. |
| `panicExtErrCode()` | NUMBER or `null` | Primary provider error code, when available. |
| `panicExtErrCode2()` | NUMBER or `null` | Secondary/extended provider code, when available. |
| `panicExtErrSource()` | STRING or `null` | Provider identifier, such as `sqlite3` or `libcurl`. |

`null` means that the corresponding value is unavailable. This is intentionally different from numeric code `0`. The error remains available inside a `~` handler because `~` converts the native failure into logical failure and transfers control to its `#or` handler; it does not discard the diagnostic.

## Example

```flatl
use native dbsl

#main
  db = dbsl.open(':memory:')
  dbsl.exec(db, 'CREATE TABLE users (email TEXT UNIQUE)')
  dbsl.exec(db, \"INSERT INTO users VALUES ('same@example.test')\")
  ~ dbsl.exec(db, \"INSERT INTO users VALUES ('same@example.test')\")
    panicIsExt() -> isExt
    panicExtError() -> errorText
    panicExtErrCode() -> errorCode
    panicExtErrCode2() -> errorCode2
    panicExtErrSource() -> errorSource
    io.outln(isExt)
    io.outln(errorCode2)
    io.outln(errorSource)
    io.outln(errorText)
  dbsl.close(db)
  OK
```

For the current DBSl `exec` integration, a SQLite UNIQUE constraint violation exposes the primary result code (`19`) and extended result code (`2067`), with source `sqlite3` and the SQLite diagnostic text. The same accessors are provider-neutral; another native module can populate the message, source, and whichever codes its dependency supplies. Native HTTP transport failures from libcurl expose source `libcurl`, the libcurl `CURLcode` as the primary code, and libcurl’s diagnostic message. HTTP 4xx/5xx responses are not external errors.

## Unhandled PANIC output

When an external error accompanies an unhandled PANIC, the runtime appends its provider, available code, and message to the normal panic report. For example:

```text
PANIC: dbsl.exec
[sqlite3 code 2067] UNIQUE constraint failed: users.email
```

The ordinary `panicReason()` and `panicLoc()` facilities remain separate: they describe the FlatL panic reason and source location, not the external dependency diagnostic.
