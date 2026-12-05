# Native module `path`

**Pure string** path helpers (no disk I/O). **Optional** — declare before use:

```text
use native path
```

The **effective separator** for join/normalize output is **not** taken from `path.*` — use core **`file.sep()`** (always available). Override with `flvm --path-sep /` or `\` / FlEditor **Settings → Path**. See [file.md](./file.md).

**Availability:** native ✅ · WASM ✅ (pure strings; no disk). Matrix: [README.md § WASM](./README.md#wasm-availability).

Parsing accepts **both** `/` and `\` as separators; emitted paths use the effective separator. These are lexical string operations only: they do not access the filesystem, resolve symlinks, expand `~` or environment variables, or apply URL rules. The parser recognizes a drive prefix such as `C:`; it does not implement full Windows UNC/device-path semantics.

Implementation bounds: `path.join` accepts at most **64** segments; normalization stores at most **256** path segments, each shorter than **4096 bytes**; the final output must fit in **4096 bytes**. Exceeding a bound is reported as a `path.*.memory` failure (the name covers capacity and allocation failures).

Recoverable failures → **PANIC** **`path.<fn>…`** unless **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

## API

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `path.join(a, b, …)` | STRING | **`path.join.args`** (&lt;2 args / non-STRING); **`path.join.empty`** on `""` segment / **`.memory`** on capacity or allocation failure |
| `path.base(p)` | STRING | **`path.base.empty`** / **`path.base.args`** / **`.memory`** |
| `path.dir(p)` | STRING | **`path.dir.empty`** / **`path.dir.args`** / **`.memory`** |
| `path.ext(p)` | STRING (no leading `.`) | **`path.ext.empty`** / **`path.ext.args`** / **`.memory`**; no ext → `""` |
| `path.normalize(p)` | STRING | **`path.normalize.empty`** / **`path.normalize.args`** / **`.memory`** |
| `path.isAbs(p)` | BOOL | **`path.isAbs.empty`** / **`path.isAbs.args`** |

Build toggle: `make … path=0`.

---

## `path.join`

Joins 2–64 STRING segments with the effective separator. If a later segment begins with either separator or contains a drive prefix (`C:`), earlier parts are discarded. The joined result is then normalized (`.` and `..` segments are processed). This resembles common `path.join` behavior but is not intended to be a complete clone of Node.js or the Windows path API. A drive-relative segment such as `C:work` also resets earlier segments, but is not considered absolute by `path.isAbs`.

```text
use native path

#main
  io.outln(path.join('src', 'lib', 'mod.fl'))
  io.outln(path.join('/root', 'x'))
  io.outln(path.join('a', '/abs', 'b'))
  OK
```

With `--path-sep /`: `src/lib/mod.fl`, `/root/x`, `/abs/b`.

```bash
bin/flvm --path-sep / out.fb
```

---

## `path.base`

Last path segment (basename). Repeated/trailing separators are ignored by parsing. Root-only (`/` or `\`) → `""`. This is lexical; it does not normalize `.` or `..` first.

```text
use native path

#main
  io.outln(path.base('/a/b/c.fl'))
  io.outln(path.base('/'))
  OK
```

---

## `path.dir`

Parent directory after removing the final parsed segment. A single relative segment → `"."`. Root → the effective separator (`"/"` or `"\"`). This is lexical and does not resolve `.` / `..`.

```text
use native path

#main
  io.outln(path.dir('/a/b/c.fl'))
  io.outln(path.dir('only'))
  OK
```

---

## `path.ext`

Extension **without** the leading dot, taken from the final path segment after its last dot. No extension, trailing `.`, or a basename beginning with `.` (for example `.hidden`) → `""`. For `archive.tar.gz`, the result is `gz`.

```text
use native path

#main
  io.outln(path.ext('a/b/c.fl'))
  io.outln(path.ext('a.tar.gz'))
  io.outln(path.ext('readme'))
  OK
```

→ `fl`, `gz`, empty line.

---

## `path.normalize`

Collapses `.` and repeated separators; applies `..` by removing the preceding normal segment. For relative paths, leading `..` segments are retained; for absolute paths, `..` does not climb above the root. Mixed `/` and `\` are rewritten with the effective separator. A path such as `.` or an empty relative result is rendered as `.`; an empty input STRING itself is rejected with **`path.normalize.empty`**. No I/O / no symlink resolution. Segment storage is heap-backed (up to 256 segments, each shorter than 4096 bytes).

```text
use native path

#main
  io.outln(path.normalize('a/./b/../c'))
  io.outln(path.normalize('/../x'))
  io.outln(path.normalize('a\\b/c'))
  OK
```

With `--path-sep /`: `a/c`, `/x`, `a/b/c`.

---

## `path.isAbs`

`true` if the path starts with either separator, or has a Windows drive letter, colon and separator (`C:\…` / `C:/…`). A drive-relative path such as `C:work` is **not** absolute. A leading `\` is considered absolute, but UNC server/share components are not otherwise interpreted specially.

```text
use native path

#main
  io.outln(path.isAbs('/a'))
  io.outln(path.isAbs('a/b'))
  OK
```

---

## Separator (related)

```text
#main
  io.outln(file.sep())
  OK
```

```bash
bin/flvm --path-sep '\\' out.fb
```

FlEditor: **Settings → Path** (Auto / `/` / `\`). Same override feeds future **`fs`**.

## Related

- [file.md](./file.md) — `file.sep()`, file handles  
- [fs.md](./fs.md) — directory / existence ops on disk or MEMFS  
- Implementation: `src/lib/mod_path.c`, `src/common/flat_path.c`
