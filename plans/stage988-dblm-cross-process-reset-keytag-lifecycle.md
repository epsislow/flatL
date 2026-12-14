# Stage988 — DBLM Cross-Process Reset & KeyTags DBI Lifecycle

## Goal

Establish the behavior of `dblm.reset()` when another process has the same
LMDB environment open and retains a pre-reset read transaction. Exercise both
Key Tags dictionary/postings DBIs and the optional numeric Key Tags DBI before
considering any production lifecycle changes.

## Implementation

Added native POSIX integration case #209:

`test/cases/dblm/209_cross_process_reset_keytag_lifecycle/`

Added Makefile target:

`test-dblm-cross-process-reset-keytags`

The test uses independent process-local `FlatDblmRuntime` instances. The
database is seeded and closed before `fork()`; child B opens its own runtime
after the fork. Parent A opens a separate runtime only after B has established
its old read transaction. Pipes coordinate the exact reset boundary and
`waitpid()` always reaps B.

## Scenario, numeric Key Tags disabled and enabled

1. Seed one record with primary-key tags `platform:mobile` and `score=10`.
2. Build Key Tags backfill to READY; when enabled, build the numeric index too.
3. B opens the environment, starts a read-only transaction, and confirms the
   old Key Tags posting. In numeric mode it confirms `score > 0` resolves the
   old primary key.
4. A opens the same LMDB path from its own process and calls `flat_dblm_reset()`
   while B's old read transaction remains active. A commits, closes its
   runtime/environment, and signals B.
5. B rechecks the old Key Tags posting and, when enabled, the old numeric
   range through the same pre-reset snapshot.
6. B commits the old transaction, writes a new record tagged
   `platform:mobile/score=42`, and confirms Key Tags is no longer READY until
   the post-reset backfill is rebuilt.
7. B rebuilds Key Tags and, when enabled, the numeric index. Equality lookup
   exercises the hash/dictionary/postings path; `score > 40` exercises the
   numeric B-tree path.
8. B closes its environment, opens a fresh runtime against the same path, and
   repeats the new-generation Key Tags and numeric lookups.

## Results and conclusions

- GCC: test #209 passed 10 consecutive executions.
- Clang: test #209 passed 10 consecutive executions.
- Both configurations passed in every execution: `numericKeyIndex=0` and
  `numericKeyIndex=1`.
- Therefore, with the current vendored LMDB and the tested DBLM operations,
  a remote process's pre-reset read transaction retained the old Key Tags
  postings/dictionary and numeric snapshot across A's `mdb_drop(..., 1)` reset.
- After B ended that snapshot, the already-open B runtime successfully wrote
  and rebuilt the recreated DBIs. A fresh B runtime also reopened and queried
  the new generation successfully.
- These results are evidence for the tested Key Tags and numeric DBIs. They
  do not prove every LMDB named-DBI pattern or every reset interleaving safe.

## Decisions

1. Do not extend the Stage984 retired-generation/refcount registry to Key Tags
   postings, hash, records, or numeric DBIs based on the tested scenario.
2. Keep the existing reset implementation and process-local reset gate
   unchanged in this stage.
3. Keep `__flat_dblm_keytag_settings_v1` persistent across reset; the test
   verifies post-reset READY/backfill behavior through the existing API.
4. Keep numeric DBI behavior conditional on `numericKeyIndex`.
5. Do not claim that cross-process `reset()` is blocked by
   `flat_dblm_reset_begin()`. The test deliberately demonstrates that A can
   reset while B has an old read transaction.
6. No shared leases, process notifications, lock-file protocol, `noSync`,
   durability changes, or autocommit changes are introduced.

## Not covered

- Injected failure between individual `mdb_drop()` and `mdb_dbi_open()` calls,
  or forced transaction-commit failure. No production fault-injection hooks
  were added solely for this test.
- Concurrent writes from B while A's reset write transaction is in progress.
- Multiple B processes, active B write transactions, open B cursors, or
  concurrent online rebuilds during reset.
- Windows and WASM; this is a POSIX `fork()`/pipe test.
- Full DBLM suite and sanitizers.

## Build and validation

The test target was built with `jwt=0` because the extracted source archive
does not contain the generated TF-PSA-Crypto static library required by the
default JWT-enabled link. DBLM runtime code and the test were compiled and
linked normally otherwise.

Commands:

```sh
make test-dblm-cross-process-reset-keytags \
  TEST_BIN=bin/test-cc/dblm/209-cross-process-reset-keytags \
  FLVM_TEST_OBJDIR=bin/test-cc/obj-nojwt CC=gcc jwt=0

make test-dblm-cross-process-reset-keytags \
  TEST_BIN=bin/test-clang/dblm/209-cross-process-reset-keytags \
  FLVM_TEST_OBJDIR=bin/test-clang/obj-nojwt CC=clang jwt=0
```

## Scope

- Test and documentation stage only.
- No production runtime source changes.
- No public API changes.
- No changes to LMDB durability, transaction boundaries, or `dblm.set()`
  autocommit behavior.
