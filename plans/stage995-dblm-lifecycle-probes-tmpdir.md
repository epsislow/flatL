# Stage995 — DBLM Lifecycle Probes Honor TMPDIR

## Scope

Fix the native C probes for DBLM/LMDB lifecycle cases #205 and #206 so their
private LMDB environments are created under the process `TMPDIR` when it is
set. Keep `/tmp` as the POSIX fallback when `TMPDIR` is unset or empty. The
Windows path in #205 remains unchanged.

## Changes

- `test/lmdb/dbi_lifecycle_probe.c`: construct POSIX `mkdtemp()` templates
  beneath `TMPDIR` rather than hard-coding `/tmp`.
- `test/cases/dblm/206_index_drop_retired_snapshot/index_drop_retired_snapshot_test.c`:
  apply the same `TMPDIR`-aware directory selection.
- No LMDB/DBLM runtime behavior, DBI retirement policy, transaction semantics,
  or test assertions are changed.

## Validation

- `git diff --check`: required before release.
- #205: all same-process, thread, deferred-close, cross-process, and registry
  subtests passed on the Linux validation host; final output included
  `PASS: DBI lifecycle probe complete`, exit 0.
- #206: source correction is applied. The validation host's native test build
  could not complete within the available build window; a subsequent retry
  was blocked by the missing generated `bin/tf-psa-crypto-native/core/libtfpsacrypto.a`
  dependency. No #206 pass is claimed.
- #196 remains a separate unresolved FlatL VM guard failure and is not changed
  by this stage.

## Compatibility

On POSIX, `TMPDIR` is used when non-empty, with `/tmp` retained as fallback.
The generated path handles a trailing slash without adding a duplicate
separator. Windows #205 continues to use `GetTempPathA()`.
