# Native module `fs`

Directory and filesystem-kind helpers. **Optional** — declare before use:

```text
use native fs
```

**Availability:** native ✅ · WASM **partial** (MEMFS sandbox). Matrix: [README.md § WASM](./README.md#wasm-availability).

| Host | Backing store |
|------|----------------|
| `flvm` / `flatl` (native) | Real OS filesystem (relative to process cwd) |
| FlEditor / WASM | **MEMFS** project tree (`chdir` → `/fleditor`) — same APIs, no host disk outside the sandbox |

Byte/line I/O stays on core [`file`](./file.md). String path helpers: optional [`path`](./path.md). Separator: [`file.sep`](./file.md).

Recoverable failures → **PANIC** **`fs.<fn>…`** unless the call line has **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

**Non-goals:** recursive delete, watchers, permissions UI, glob, symlink resolve. Kind checks use `stat`, so symbolic links are classified by their targets rather than exposed as a separate kind. A failed `stat` is treated as “missing” by `exists` / `isFile` / `isDir`; an inaccessible path can therefore also report `false`.

Build toggle: `make … fs=0`.

## API

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `fs.exists(path)` | BOOL | **`fs.exists.args`** / **`.empty`** / **`.memory`**; missing or failed `stat` → `false` |
| `fs.isFile(path)` | BOOL | **`fs.isFile.args`** / **`.empty`** / **`.memory`**; missing / non-file → `false` |
| `fs.isDir(path)` | BOOL | **`fs.isDir.args`** / **`.empty`** / **`.memory`**; missing / non-directory → `false` |
| `fs.mkdir(path)` | NULL | **`fs.mkdir.args`** / **`.empty`** / **`.memory`** / **`fs.mkdir.exists`** / **`fs.mkdir`** |
| `fs.listDir(path)` | LIST of STRING | **`fs.listDir.args`** / **`.empty`** / **`.memory`** / **`.missing`** / **`.not_dir`** / **`.limit`** / **`fs.listDir`** (host enumeration failure) / **`pool.full`** / **`list.full`** |
| `fs.remove(path)` | NULL | **`fs.remove.args`** / **`.empty`** / **`.memory`** / **`.missing`** / **`.not_empty`** / **`.busy`** / **`fs.remove`** |

Common rules:

- Paths must be non-empty STRING values.
- `mkdir` creates **one** level (parent must exist); on POSIX the requested mode is `0755`, subject to the process umask. It is idempotent when the target is already a directory.
- `listDir` returns names only (not full paths), excludes `.` / `..`, sorts names lexicographically by bytewise `strcmp`, and has a hard limit of **512 entries**. It fails instead of returning a partial list when the limit is exceeded.
- `remove` deletes a regular file or an **empty** directory. It never recursively removes a directory tree.

### FLEditor/WASM SQLite project assets

When the FLEditor WASM runtime is built with `dbsl=1`, explicitly tagged SQLite
project assets are visible through the `fs.*` metadata operations without copying
their bytes into the ordinary `/fleditor` MEMFS tree:

- `fs.exists(path)` and `fs.isFile(path)` resolve a registered SQLite project
  path to its private runtime workspace file.
- `fs.listDir(path)` merges ordinary MEMFS entries with existing SQLite project
  database entries, including nested directory names.
- `fs.isDir(path)` continues to classify the project directory containing a
  database normally.
- `fs.mkdir(path)` rejects an exact path already registered as a SQLite file
  with `fs.mkdir.exists`.
- `fs.remove(path)` removes a closed SQLite database from the private workspace;
  its IndexedDB metadata and payload are deleted at the runtime persistence
  boundary. Removing a database while a `dbsl` connection or `file.*` handle is
  open fails with `fs.remove.busy`. A directory containing SQLite assets remains
  non-empty.
- A database opened for the first time with `dbsl.open(path)` is registered in
  this overlay during that run, so `fs.exists`, `fs.isFile` and `fs.listDir` can
  observe it before the run ends.

The overlay is driven by explicit SQLite metadata and runtime registrations,
never by `.db`/`.sqlite` extensions. `file.*` handles use the same private
workspace and hold an exclusive lease; see [file.md](./file.md#fleditorwasm-sqlite-project-assets).
These rules apply to the FLEditor/WASM runtime; Native filesystem behavior is
unchanged.

## `fs.exists(path)`

Returns `true` when `stat` resolves the path to an existing filesystem object. A regular file, directory, or other stat-able object counts as existing. Missing paths return `false`; OS-level `stat` failures also map to `false` in this API.

```text
use native fs

#main
  io.outln(fs.exists('hello.txt'))
  io.outln(fs.exists('missing'))
  OK
```

## `fs.isFile(path)`

Returns `true` only when the resolved target is a regular file. Directories and other object kinds return `false`. Because the implementation uses `stat`, a symlink to a regular file is treated as a file.

## `fs.isDir(path)`

Returns `true` only when the resolved target is a directory. Missing paths and non-directories return `false`. A symlink to a directory is classified by its target.

```text
use native fs

#main
  io.outln(fs.isFile('hello.txt'))
  io.outln(fs.isDir('subdir'))
  OK
```

## `fs.mkdir(path)`

Creates one directory level. The parent directory must already exist. Calling it again for an existing directory succeeds without changing it; an existing non-directory target fails with `fs.mkdir.exists`.

```text
use native fs

#main
  fs.mkdir('out')
  fs.mkdir('out')
  io.outln(fs.isDir('out'))
  OK
```

## `fs.listDir(path)`

Returns a LIST of entry-name STRINGs. The result is empty for an empty directory. It does not return file type, size, timestamps or full paths. If the directory has more than 512 entries, the call panics with `fs.listDir.limit` rather than returning a truncated list.

```text
use native fs
use native list

#main
  fs.mkdir('d')
  fp = file.createCtx('d/a.txt')
  file.write(fp, 'x')
  file.close(fp)
  xs = fs.listDir('d')
  io.outln(list.get(xs, 0))
  OK
```

## `fs.remove(path)`

Removes a regular file or an empty directory. It does not recurse and does not remove a non-empty directory; that case reports `fs.remove.not_empty`. A missing target reports `fs.remove.missing`.

```text
use native fs

#main
  fp = file.createCtx('tmp.txt')
  file.write(fp, 'z')
  file.close(fp)
  fs.remove('tmp.txt')
  fs.mkdir('empty')
  fs.remove('empty')
  OK
```

## With `path`

```text
use native fs
use native path

#main
  fs.mkdir('root')
  p = path.join('root', 'nested')
  fs.mkdir(p)
  io.outln(fs.isDir(p))
  OK
```

`use native path` is only required if you call `path.*`; absolute / already-joined STRING paths work with `fs` alone.

## Related

- [file.md](./file.md) — open/read/write handles; `file.sep()`
- [path.md](./path.md) — `join` / `base` / `dir` / …
- Implementation: `src/lib/mod_fs.c`, `src/common/flat_fs.c`, `src/lib/flat_dbsl_runtime.c`
