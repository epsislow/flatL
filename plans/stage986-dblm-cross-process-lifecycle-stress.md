# Stage986 — DBLM Cross-Process Lifecycle Stress and Recovery

## Goal

Extend Stage985's two-process JSON secondary-index lifecycle coverage. Keep one
read-only snapshot alive in process B while process A repeatedly replaces the
same logical/physical index, then verify that B can use a fresh transaction and
can close/reopen its own environment after A has closed its environment.

This remains a test-only stage unless a reproducible failure demonstrates a
runtime defect. Do not add shared leases, lock-file metadata, process
notifications, or speculative DBI registry changes.

## Decisions carried forward

- Stage984's DBI generation registry remains process-local. Its transaction and
  cursor reference counts protect handles owned by that process; they are not
  cross-process leases.
- `indexDrop()` continues to use `mdb_drop(txn, index_dbi, 0)`. Do not replace
  it with `mdb_drop(..., 1)` for ordinary secondary-index DROP.
- An old transaction in B must retain its pre-DROP catalog snapshot and be able
  to query the old index generation after A commits later DROP/recreate cycles.
- A fresh transaction in B must resolve the latest committed catalog and the
  latest postings, not a stale local index generation.
- B must remain usable after A closes its DBLM environment. B must also be able
  to close and reopen its own environment and query the latest index.
- Validate actual returned primary-record JSON, not only DBI-open success or
  non-error return codes.
- No public DBLM API, schema, durability, transaction-boundary, or
  `dblm.set()` autocommit changes. No `noSync` or write batching.
- KeyTags and other internal DBIs are outside this stage; this test covers the
  named JSON secondary index `by_email` only.

## Test design

Add native POSIX case #208 at
`test/cases/dblm/208_cross_process_lifecycle_stress/`.

1. Seed one record and build READY index `by_email`, then close the seed
   environment before `fork()`.
2. Process B independently opens the database and starts one explicit
   read-only transaction. It confirms the initial record/index result and
   retains that transaction for the complete stress sequence.
3. For each of four cycles, B signals readiness and waits while A updates the
   primary record, executes `indexDrop()`, defines the same index name, and
   rebuilds it. B then repeats the lookup using its original transaction and
   confirms the original JSON is still returned.
4. On the final cycle A closes its DBLM handle and destroys its runtime before
   releasing B. B commits its old transaction and confirms that a fresh
   transaction sees the final email and JSON.
5. B closes its DBLM environment, reinitializes a fresh runtime, reopens the
   same path, and confirms that the final index generation remains queryable.
6. Pipes provide deterministic synchronization; `waitpid()` checks the child
   result. The test removes its temporary LMDB files after both processes exit.

The Make target is
`test-dblm-cross-process-lifecycle-stress` and requires a POSIX host.

## Interpretation and boundaries

- A PASS demonstrates repeated old-snapshot/new-snapshot visibility for this
  same-name JSON secondary-index DROP/recreate flow, plus B's close/reopen
  recovery after A has closed its environment.
- It does not demonstrate cross-process registry-generation notification or
  shared reference counting. B's local registry is not told about A's
  generation boundaries; LMDB MVCC and conservative handle retention remain
  the relevant behavior in this scenario.
- It does not validate KeyTags postings/hash/records, numeric KeyTags, catalog
  DBIs, or the primary DBI lifecycle.
- It is POSIX-only (`fork`, pipes, `waitpid`), not a WASM or Windows test.
- Do not infer safety for arbitrary concurrent writer patterns beyond the
  deterministic schedule exercised here.

## Implementation and validation results

- Added case #208 and the Make target above. No production runtime source was
  changed.
- GCC 14.2 build: PASS; 10 consecutive executions: 10/10 PASS.
- Clang 17 build: PASS; 10 consecutive executions: 10/10 PASS.
- Existing Stage985 case #207 rebuilt and executed: PASS.
- Native build used the repository's test object configuration with optional
  modules disabled where possible (`dbsl=0`, `http=0`, `dom=0`, `path=0`,
  `fs=0`, `enc=0`, `re=0`, `hash=0`, `bytes=0`, `jwt=0`; `env=1` is required
  by common runtime objects). This is a focused integration build, not a full
  project build.
- The first default-configuration build exceeded the five-minute execution
  window while compiling the bundled SQLite object. The reduced-feature build
  completed successfully.
- Full DBLM suite, WASM, Windows, and sanitizer validation were not run.
