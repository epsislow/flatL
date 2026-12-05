# Plan 157 — Native documentation semantic audit, batch 2

## Scope

Audit the `file`, `fs`, `path`, `env` and `bytes` native module pages against
`src/lib/mod_*.c`, shared implementations in `src/common`, public headers,
registry signatures and focused regression suites.

## Completed — archive 652

- `file.md`: clarified all open modes (`rb`, `w+b`, `r+b`, `a+b`), create vs
  truncate behavior, append semantics, the 64-slot handle table, raw-byte vs
  formatted writes, partial reads and EOF signaling, cursor behavior of
  `size` / `iseof`, CSV handle retention, and the inline-string limitation of
  `readln` (127-byte payload). Also called out that fractional positive read
  lengths are not explicitly rejected by the current handler and should not be
  relied on.
- `fs.md`: documented `stat`-based kind checks and symlink target classification,
  failure-to-false behavior for kind checks, one-level/idempotent `mkdir`,
  POSIX mode subject to umask, sorted name-only listing, the 512-entry hard
  limit, and non-recursive removal. Added a per-function explanation and
  runnable examples.
- `path.md`: clarified lexical-only semantics, separator parsing/emission,
  drive-relative vs absolute paths, reset behavior for drive-prefixed join
  segments, lack of full UNC/device path handling, extension edge cases and
  bounded segment/output capacities.
- `env.md`: clarified per-VM staging, native process fallback, empty-value
  behavior, override/argument capacities, case-sensitive lookup and the
  current 8192-byte process-value result buffer.
- `bytes.md`: clarified raw byte semantics for `tX`, 8192-byte fixed fields,
  16-MiB output limit, exact safe integer offsets, integer range behavior,
  finite float writes, byte-based UTF-8 slicing and the error summary.

## Validation

- `file`: 21/21 PASS
- `fs`: 15/15 PASS
- `path`: 9/9 PASS
- `env`: 14/14 PASS
- `bytes`: 32/32 PASS
- `make docs`: PASS (85 sections)
- `make -j2`: PASS

Documentation-only: no runtime implementation or public native API changes.
