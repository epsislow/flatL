# Native module `file`

**File handles** and byte/line I/O. **Core** — always linked into `flvm` / `flatl` (like **`io`** / **`mem`**). An open file is a **NUMBER** resource id (the slot index for that open file, same idea as a **VCX** context id from **`vcx.create`**). You may bind **`fp:u32`** or another numeric type; invalid or closed ids panic on use. The runtime has **64 handle slots**; a slot may be reused after close, so do not persist a handle id beyond its open lifetime. Stream I/O: [io.md](./io.md).

**Availability:** native ✅ · WASM **partial** — ordinary FlEditor paths resolve in project **MEMFS** (`/fleditor`), not the host OS disk. In FLEditor builds with DBSL enabled, explicitly tagged SQLite project assets are additionally accessible through `file.*` using the private SQLite workspace. Matrix: [README.md § WASM](./README.md#wasm-availability).

Paths are STRING (inline or REF). Tests often use **`cd {tmp}`** in `case.toml` so relative paths resolve next to the compiled `.fb`.

Recoverable failures use **PANIC** with reason **`file.<fn>.…`** (or **`io.eof`** / **`pool.full`**) unless the line has **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

Common suffixes: **`.path`** (path not STRING), **`.open`** (host open failed), **`.id`** (bad/closed handle), **`.args`** (arity/type), **`.range`** (negative length or invalid truncate length), **`.io`** (stdio seek/write/flush), **`.memory`** (alloc), **`.busy`** (CSV retains the handle, or an SQLite project asset is currently leased by DBSL/another file handle).

## Opening

| Call | Mode | Panic (no modifier) |
|------|------|---------------------|
| `file.readCtx(path)` | Read existing file | **`file.readCtx.path`** / **`file.readCtx.open`** / **`file.readCtx.busy`** |
| `file.createCtx(path)` | Create / truncate (`w+`) | **`file.createCtx.path`** / **`file.createCtx.open`** / **`file.createCtx.busy`** |
| `file.writeCtx(path)` | Read/write existing, seek to 0 | **`file.writeCtx.path`** / **`file.writeCtx.open`** / **`file.writeCtx.busy`** |
| `file.appendCtx(path)` | Read/write append mode; creates if absent | **`file.appendCtx.path`** / **`file.appendCtx.open`** / **`file.appendCtx.busy`** |
| `file.readWriteCtx(path)` | Read/write existing | **`file.readWriteCtx.path`** / **`file.readWriteCtx.open`** / **`file.readWriteCtx.busy`** |

Returns a **NUMBER** file id bound to a variable or `->` target.

## Handle operations

| Call | Result | Panic (no modifier) |
|------|--------|---------------------|
| `file.readln(fp)` | Up to one line as inline STRING; strips `\n` only | **`file.readln.id`** / **`io.eof`** at EOF |
| `file.writeln(fp, data)` | Write **data** + `\n` | **`file.writeln.id`** / **`.args`** / **`.memory`** / **`.io`** |
| `file.read(fp)` | Remaining bytes as STRING REF | **`file.read.id`** / **`.io`** / **`.memory`** / **`io.eof`** if no bytes remain / **`pool.full`** |
| `file.read(fp, n)` | Up to **n** bytes as STRING REF; a short final read is returned | **`file.read.args`** / **`.range`** (negative length) / **`.id`** / **`.io`** / **`.memory`** / **`io.eof`** if no bytes are read / **`pool.full`** |
| `file.write(fp, data)` | Write at current position | **`file.write.id`** / **`.args`** / **`.memory`** / **`.io`** |
| `file.writeBytes(fp, data)` | Raw STRING bytes | **`file.writeBytes.id`** / **`.args`** (non-STRING) / **`.io`** |
| `file.flush(fp)` | Flush stdio buffer | **`file.flush.id`** / **`.io`** |
| `file.pos(fp)` | Current byte offset (NUMBER) | **`file.pos.id`** / **`.io`** |
| `file.size(fp)` | File size in bytes (NUMBER) | **`file.size.id`** / **`.io`** |
| `file.setpos(fp, n)` | Seek: **`n >= 0`** absolute from start; **`n < 0`** from EOF (e.g. `-3` = 3 bytes before end) | **`file.setpos.id`** / **`.args`** / **`.io`** |
| `file.setposrel(fp, delta)` | Seek relative to current position (`SEEK_CUR`) | **`file.setposrel.id`** / **`.args`** / **`.io`** |
| `file.truncate(fp, len)` | Set file size to **`len`** bytes (non-negative whole byte count); read-only handle invalid | **`file.truncate.id`** / **`.args`** / **`.range`** / **`.io`** |
| `file.iseof(fp)` | BOOL after reads | **`file.iseof.id`** |
| `file.close(fp)` | Close handle; revert active **`io.ctx*`** if needed | **`file.close.id`** / **`file.close.busy`** / **`.io`** |

### `file.read` and `file.readln`

Both functions read from the handle's current byte position. `file.read(fp)` reads until EOF; `file.read(fp, n)` reads at most `n` bytes. If fewer than `n` bytes remain, the available bytes are returned. EOF is reported as **`io.eof`** only when the call cannot return any bytes; a partial final read is successful. A zero-length `file.read(fp, 0)` returns an empty STRING without consuming input. Pass a non-negative whole-number length; the native handler rejects negative lengths but does not explicitly reject fractional positive values, so fractional lengths should not be relied on.

`file.readln(fp)` uses a fixed 4096-byte C line buffer but returns an inline STRING, whose maximum payload is **127 bytes**. It removes a trailing LF (`\n`) but does not remove a preceding CR (`\r`), so CRLF input leaves `\r` at the end of the returned value. A line longer than 127 bytes cannot be represented by this return path; do not use `readln` for long lines. Use `file.read(fp, n)` for arbitrary-length byte chunks and process the returned STRING instead. The current implementation does not define a dedicated long-line panic reason.

```text
#main
  fp = file.readCtx('input.txt')
  first = file.read(fp, 4)
  file.setpos(fp, 0)
  line = file.readln(fp)
  file.close(fp)
  OK
```

### Seeking

- **`file.setpos(fp, 0)`** — start of file (not EOF).
- **`file.setpos(fp, n)`** with **`n >= 0`** — byte offset from the beginning.
- **`file.setpos(fp, n)`** with **`n < 0`** — offset from end of file (same idea as `SEEK_END`; `-1` is the last byte).
- **`file.setposrel(fp, delta)`** — move the cursor by **delta** bytes forward (positive) or backward (negative) without changing the meaning of **`setpos`**.

### Opening modes and cursor behavior

- **`file.readCtx(path)`** opens an existing file read-only (`rb`). It does not create a missing file.
- **`file.createCtx(path)`** opens for read/write and truncates an existing file immediately (`w+b`).
- **`file.writeCtx(path)`** opens an existing file read/write (`r+b`) and starts at byte 0. It does **not** create a missing file and does **not** truncate the existing tail; writing shorter data overwrites only those bytes.
- **`file.appendCtx(path)`** uses append mode (`a+b`), creates the file if absent, and starts at EOF. Writes are appended even if the cursor is later repositioned.
- **`file.readWriteCtx(path)`** opens an existing file read/write (`r+b`) at byte 0 without truncating it.

`file.write(fp, data)` serializes a FlatL value using the runtime's I/O formatting. `file.writeln(fp, data)` uses the line-oriented I/O formatting and appends a newline. `file.writeBytes(fp, data)` is different: it accepts a STRING and writes its bytes verbatim, including embedded NUL bytes.

### Truncating

- **`file.truncate(fp, len)`** — host **`ftruncate`** / size set: file becomes exactly **`len`** bytes. Shorter than the previous size drops the tail without rewriting from the start (unlike **`file.writeCtx`** + **`file.write`**, which only overwrites from the current cursor). **`len == 0`** empties the file; if the cursor was past the new size it is moved to **`len`**.
- **`file.createCtx(path)`** still truncates on **open** (`w+`). **`io.outcls()`** with **`io.ctxout(fp)`** also truncates to **0** on the active output sink ([IO_CONTEXTS.md](../IO_CONTEXTS.md)).

Binary reads/writes use the current position; combine **`setpos`** / **`setposrel`** with **`file.read(fp, n)`** and **`file.writeBytes`** for opaque blobs.

`file.size(fp)` temporarily seeks to EOF to measure the byte size, then restores the previous cursor position when that position is available. `file.iseof(fp)` reports the stdio EOF indicator; it becomes true only after a read attempts to pass EOF, not merely when the cursor is positioned exactly at the current file size.

`file.close(fp)` fails with **`file.close.busy`** while the CSV runtime still retains that handle. Closing a handle that is currently selected as an `io.ctxin` / `io.ctxout` / `io.ctxerr` endpoint first lets the I/O-context layer revert that endpoint.

All open handles are closed on VM exit.

### FLEditor/WASM SQLite project assets

When the FLEditor WASM runtime is built with DBSL enabled, `file.*` calls can
open a relative project path explicitly registered as a SQLite asset. Absolute
paths retain their existing filesystem semantics. The handle is
backed by the same private workspace file used by `dbsl.open(path)`, not by the
zero-byte project-tree stub or ordinary `/fleditor` MEMFS snapshot. This allows
raw database bytes to be inspected or modified with the existing file API.

A SQLite project path has an exclusive runtime lease: it cannot be opened by
`file.*` while a DBSL connection is open, and `dbsl.open(path)` cannot open it
while a `file.*` handle owns it. A second `file.*` handle for the same database
is also rejected. These conflicts report the matching `file.<open-function>.busy`
or `dbsl.path.busy` reason. `fs.remove(path)` also rejects a database while a
file handle is open (`fs.remove.busy`). Closing the file handle releases the
lease; all remaining leases are cleared during VM teardown.

Writes made through `file.*` are persisted to the SQLite IndexedDB asset at the
normal runtime boundary. The persisted bytes must still have a valid SQLite
header; arbitrary raw writes that invalidate the database are rejected by the
SQLite storage adapter, leaving the previously stored IndexedDB payload intact.
Ordinary files, including files whose names end in `.db` or `.sqlite`, are not
routed through this overlay unless their project metadata explicitly marks them
as SQLite. Native `file.*` behavior is unchanged.

```flatl
use native dbsl

#main
  db = dbsl.open('data/orders.db')
  dbsl.close(db)
  fp = file.readCtx('data/orders.db')
  header = file.read(fp, 16)
  file.close(fp)
  io.outln(header)
  OK
```

## Path separator

| Call | Result |
|------|--------|
| `file.sep()` | Effective path separator STRING: `"/"` or `"\\"` |

**Core** (no `use native`). Same runtime value used by optional [`path`](./path.md) and future `fs`. Defaults: `/` on POSIX and WASM; `\` on native Windows. Override: `flvm --path-sep /` or `--path-sep \`, or FlEditor **Settings → Path**.

```text
#main
  io.outln(file.sep())
  OK
```

## With `io.ctx*`

See [IO_CONTEXTS.md](../IO_CONTEXTS.md).

```text
fp = file.readCtx('input.txt')
io.ctxin(fp)
io.inln() -> line
io.ctxin(tin)
file.close(fp)
```

```text
fp = file.createCtx('out.txt')
io.ctxout(fp)
io.outln('captured in file')
io.ctxout(tout)
file.close(fp)
```

## Related

- [IO_CONTEXTS.md](../IO_CONTEXTS.md) — `io.ctx*` redirect rules  
- [mem.md](./mem.md) — `mem.ref_empty()` for in-memory capture  
- [path.md](./path.md) — optional string path helpers; share `file.sep`  
- [fs.md](./fs.md) — exists / mkdir / listDir / remove  
- Implementation: `src/lib/mod_file.c`, `src/common/flat_file.c`, `src/common/flat_path.c`
