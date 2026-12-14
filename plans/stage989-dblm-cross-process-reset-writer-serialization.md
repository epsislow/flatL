# Stage989 — DBLM Cross-Process Reset Writer Serialization

## Goal

Verify the interaction between `dblm.reset()` in process A and an already
active LMDB write transaction in process B. This stage is test-only: do not
add cross-process leases, lock protocols, `noSync`, durability changes, or
changes to `dblm.set()` autocommit.

## Test

Added native POSIX integration test #210:

`test/cases/dblm/210_cross_process_reset_writer_serialization/`

Make target: `test-dblm-cross-process-reset-writer`.

Process A opens the environment before B begins, avoiding an environment-open
race. B opens an independent runtime, starts a write transaction, and signals
A while retaining LMDB's writer lock. A starts `flat_dblm_reset()` on a
separate thread and signals immediately before entering the reset call. A
waits briefly before allowing B to commit. This exercises the writer-lock
serialization boundary rather than merely running the operations sequentially.
After B commits, A's reset completes and the test verifies the primary record
count is zero.

## Results

- GCC build: PASS (`jwt=0`; generated TF-PSA-Crypto static library is not part
  of the source archive).
- Clang link/build using the compiled common objects: PASS (`jwt=0`).
- Test #210: GCC 10/10 and Clang 10/10 consecutive executions PASS.
- The tested interleaving demonstrates that A's reset writer transaction
  serializes behind B's active LMDB writer; after B commits, reset completes
  and leaves the database empty.
- No production runtime source changes.

## Decisions

1. Keep relying on LMDB's single-writer transaction serialization for this
   tested active-writer/reset ordering.
2. Do not infer that this solves every cross-process race. In particular,
   concurrent autocommit writes that begin after A's reset transaction commits,
   two simultaneous resets, open remote cursors, and failures during reset
   still need separate tests.
3. Do not add a shared lease/notification protocol based only on this result.
4. Preserve Stage984's process-local DBI generation registry and Stage988's
   KeyTags snapshot conclusions unchanged.

## Not covered

- Concurrent remote autocommit write started after reset commits.
- Two processes resetting simultaneously.
- Remote cursor lifetime on every named DBI family.
- Injected transaction/commit failures, Windows, WASM, sanitizers, or full DBLM
  suite.
