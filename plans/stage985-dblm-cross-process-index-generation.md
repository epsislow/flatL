# Stage985 — DBLM Cross-Process Index Generation Lifecycle

## Goal

Validate the Stage984 process-local DBI registry against two independent
processes using the same DBLM database. Process B must retain an old read
snapshot while process A drops and recreates the same secondary JSON index.
After the old transaction drains, a new transaction in B must observe the
recreated index and its current postings.

This stage begins as a native integration-test stage. Do not add shared
cross-process leases, lock-file metadata, process notifications, or speculative
runtime lifecycle changes unless the test demonstrates a concrete failure and
the failure is understood.

## Decisions carried forward

- Stage984's DBI generation registry remains process-local. `txn_refs`,
  `cursor_refs`, `RETIRED`, and delayed `mdb_dbi_close()` protect handles
  owned by one process; they are not shared leases.
- `indexDrop()` uses `mdb_drop(txn, index_dbi, 0)`, preserving the named DBI
  while removing its logical catalog definition. This allows other processes'
  local DBI handles and old MVCC readers to remain usable.
- A transaction in B that began before A's DROP must continue to resolve the
  old catalog snapshot and old index contents, even when it performs another
  lookup after A has committed DROP and recreated the index.
- A transaction in B that begins after A's recreation must resolve the new
  catalog state and read the recreated index's current contents.
- The test must validate returned primary-record JSON, not merely successful
  DBI open or a non-error return.
- No changes to public DBLM APIs, LMDB durability, transaction boundaries, or
  `dblm.set()` autocommit semantics.
- Do not introduce `noSync`, write batching, shared leases, or a new cross-
  process protocol as part of the initial test stage.

## Test design

Add native POSIX DBLM case #207. Seed a database with one record and a READY
`by_email` secondary index, then close the seed environment before `fork()`.
Both processes independently initialize their own `FlatDblmRuntime` and open
the same path after the fork; do not inherit an already-open LMDB environment.

Process B:
1. Open the database and begin an explicit read-only transaction.
2. Verify that the old email lookup returns the original JSON record.
3. Signal A that its old snapshot is established, then wait.
4. After A has completed DROP and recreation, repeat the lookup through the
   same old transaction and verify the original JSON.
5. Commit the old transaction.
6. Start a fresh implicit read transaction and verify that the new email
   lookup returns the updated JSON.

Process A:
1. Open the same database independently.
2. Update the primary record using normal `dblm.set()` autocommit.
3. Call `indexDrop()` and require `out_dropped == 1`.
4. Define and build `by_email` again using the same logical and physical name.
5. Signal B to continue.

Use pipes for deterministic synchronization and `waitpid()` for child status.
The child must signal setup failure to avoid leaving the parent blocked. Clean
up the temporary LMDB directory after both processes exit.

## Interpretation

- Passing #207 demonstrates the required old-snapshot/new-snapshot visibility
  across processes for this specific same-name DROP/recreate flow.
- It does not demonstrate that B's local registry learned A's generation
  boundaries. In fact, B's local registry is intentionally not notified by A.
  The test validates LMDB MVCC plus DBLM catalog resolution and safe retention
  of B's process-local DBI handle.
- If the old-snapshot lookup fails, inspect the old transaction's catalog
  visibility and the local DBI handle before changing registry semantics.
- If the new-snapshot lookup fails, distinguish stale catalog visibility,
  DBI handle behavior, and index rebuild contents. Do not paper over the
  failure by closing B's handle while its old transaction remains active.

## Scope boundaries

- Native POSIX only (`fork`, pipes, `waitpid`). This test is not a WASM or
  Windows validation.
- No KeyTags DBI lifecycle changes in this stage. The Stage984 registry
  currently tracks `__flat_dblm_idx_*` secondary JSON index DBIs; KeyTags
  postings/hash/records and the numeric KeyTags DBI are separate internal
  DBIs and are not covered by this test.
- No runtime lifecycle changes unless #207 exposes a reproducible defect.
- No shared process leases or cross-process registry synchronization.

## Implementation and validation results

- Added native POSIX case #207 at
  `test/cases/dblm/207_cross_process_index_generation/`.
- Added Make target `test-dblm-cross-process-index-generation`, linked using
  the repository's existing `FLVM_TEST_COMMON_OBJ` test objects.
- GCC build: PASS; executable passed 10 consecutive runs.
- Clang build: PASS; executable passed 10 consecutive runs.
- Existing Stage984 case #206: rebuilt and PASS.
- The full DBLM suite and cases #28, #47, #73, and #195 were not run in this
  environment. No WASM or Windows validation is claimed.
- No production runtime source was changed.
