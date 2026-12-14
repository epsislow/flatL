# Stage990 — DBLM Simultaneous Cross-Process Reset

## Goal

Exercise two independently opened DBLM runtimes in separate POSIX processes
calling `flat_dblm_reset()` concurrently against the same LMDB environment.
The preceding Stage989 covered one reset waiting behind an already-active
foreign writer; it did not cover two reset operations competing with one
another.

## Test

- Add native POSIX test #211 and Make target
  `test-dblm-cross-process-simultaneous-reset`.
- Seed a primary record, then fork two processes.
- Each process opens its own DBLM runtime/environment before either reset is
  released, so both hold independently opened handles at the start line.
- Release both processes through a shared pipe barrier and have both call
  `flat_dblm_reset()`.
- Require both reset calls to succeed, both processes to close cleanly, and a
  fresh runtime to observe zero primary records.
- Repeat the test to exercise scheduling variation.

## Observed result

- GCC test binary: 10/10 consecutive runs passed.
- Clang test binary: 10/10 consecutive runs passed while linking the existing
  GCC-built common object set (`jwt=0`). This is not a clean Clang rebuild of
  every dependency.
- Both reset calls completed successfully in every run; the final database
  was empty.

## Decision

No production runtime/API changes are justified by this test. LMDB writer
serialization allowed the two tested reset transactions to complete in
sequence, even though each process had opened its own environment beforehand.
This is evidence for this exact ordering and setup, not a general guarantee
for every concurrent reset/rebuild/cursor combination.

## Not covered

- Reset racing with a remote cursor or active read transaction on each
  internal DBI family beyond the Stage988 coverage.
- Concurrent index rebuild/publication while either reset runs.
- Injected transaction, DBI-open, drop, or commit failures.
- Windows, WASM, sanitizers, and the complete DBLM suite.
- Cross-process cache coherence or remote cache invalidation; that is a
  separate follow-up review.
