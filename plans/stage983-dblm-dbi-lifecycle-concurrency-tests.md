# Stage983 — DBLM DBI Lifecycle & Concurrent Drop Tests

## Goal

Establish the behavior of the vendored LMDB implementation when a named
secondary-index DBI is dropped while older transactions and cursors remain
active. Compare `mdb_drop(..., 0)` and `mdb_drop(..., 1)`, test recreation, and
validate the shape of a local transaction/cursor lease registry. This is an
investigation/test stage: do not change DBLM runtime lifecycle semantics yet.

## Test coverage

- Same process: hold a read transaction and cursor on a named DBI, commit a
  drop in a second transaction, and continue reading through the old cursor.
  Exercise both a same-thread interleaving and a reader thread paused with its
  cursor open while the main thread commits the drop.
- Cross process: process B opens its own environment handle and holds a reader
  and cursor; process A drops the DBI and commits; B continues the old cursor,
  then starts a new read transaction and attempts to open the name again.
- Run both scenarios with `del=0` and `del=1`.
- Recreate the same DBI name after drop while the old reader remains active;
  verify old-snapshot cursor results and new-snapshot contents independently.
- For `del=0`, drain the old cursor and transaction, call `mdb_dbi_close()`
  explicitly, then reopen the still-existing empty named DBI.
- Set a small `maxdbs`, open the available named DBI slots, close one local
  handle, and verify another DBI can reuse that slot while the closed name
  remains persistent and reopenable.
- Test-only lease registry: track transaction and cursor references separately,
  reject new leases after RETIRED, and perform one close action after the last
  lease releases. Exercise concurrent releases from two threads.
- Register the standalone probe as DBLM case #205.

## Observed results on the vendored LMDB source

- In the tested same-process same-thread and separate-reader-thread
  interleavings, an old cursor continued from `a` to `b` and `c` after both
  `del=0` and `del=1` had committed.
- The old cursor continued to read the old snapshot even when the same DBI name
  was recreated and populated with a new key. A new read transaction saw the
  recreated key instead.
- After `del=0`, a new transaction could open the still-existing DBI name and
  saw it empty. After `del=1`, a new transaction could not open the deleted
  name (`MDB_NOTFOUND`).
- The cross-process probe observed the same old-reader behavior for both modes.
  The dropping process's `del=1` did not directly close the other process's
  local DBI handle; after the old reader ended, a new open in that process saw
  the deleted name as `MDB_NOTFOUND`.
- With `del=0`, after the old cursor and reader were closed, explicitly calling
  `mdb_dbi_close()` released the local handle; the still-named empty DBI could
  subsequently be reopened.
- With `maxdbs=2`, closing one local handle allowed a different named DBI to
  open in the freed slot. The original named DBI remained present and could be
  reopened later. Thus an open DBI slot and a persistent named-DBI record are
  distinct lifecycle resources.
- The test-only refcount prototype passed: RETIRED rejected new transaction
  and cursor leases, and the close callback was selected exactly once after
  both old references drained.

These are observations from the current vendored source and the specific test
interleavings, not a relaxation of LMDB's documented requirement that DBI
handles must not be closed while another thread may still reference them.
The refcount prototype is not integrated into DBLM.

## Scope boundaries

- No change to `flat_dblm_index_drop()` or its current `mdb_drop(..., 1)` call.
- No production DBI registry, RETIRED state, cross-process lease metadata, or
  delayed-close behavior.
- No global catalog-definition cache or generation changes.
- No WASM claim: process creation/fork and this native concurrency probe are
  intentionally native-only.

## Validation

- `sh test/lmdb/run_dbi_lifecycle_probe.sh`: PASS with GCC and Clang.
- `sh test/lmdb/run_all_probes.sh native`: PASS, including existing LMDB
  stages 870–874, mmap/file-lock probes, and the new DBI lifecycle probe.
- `bin/run_tests 'dblm[205]' -v -e`: PASS (1/1; 1826 discovered).
- The standalone DBI lifecycle binary passed 10 consecutive repeat runs.
- No production runtime was changed. No WASM run was attempted; the new
  concurrency probe uses native threads and, on POSIX, `fork`.
