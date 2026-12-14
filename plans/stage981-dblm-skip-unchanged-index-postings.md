# Stage981 — DBLM Skip Unchanged Secondary-Index Postings

## Goal

Reduce redundant LMDB secondary-index mutations for ordinary autocommit
`dblm.set(db, ...)` updates without changing the FlatL program, transaction
semantics, durability, or persistent index format.

## Implementation

- Compare the old and new extracted key sets for every READY JSON secondary
  index. The sets are already deduplicated and carry hash tables, so membership
  checks use the existing hash representation.
- Remove an old posting only when its encoded key is absent from the new set.
- Insert a new posting only when its encoded key is absent from the old set.
- Keep unique-index preflight checks unchanged.
- Keep online-rebuild journaling for every READY index unchanged, including
  updates where the extracted index values are identical. The rebuild journal
  tracks the full primary record, not only index-key deltas.
- Add DBLM case #203 to verify that an unrelated-field update preserves the
  indexed result and that a subsequent indexed-value change removes/adds the
  correct postings.
- Add perf case #45 (`indexed-update-stable`) to time individual autocommit
  updates while a READY JSON index's extracted value remains unchanged. Fixture
  creation and index build remain outside the timed interval.

## Explicit non-goals

- No explicit transaction batching is introduced into the benchmark or API.
- No `noSync`/`MDB_NOSYNC` or durability change.
- No API or persistent-format change.
- No global catalog-definition cache in this stage.
- No change to unique-index validation or rebuild journal semantics.

## Validation

- `sh -n test/bench/dblm_scale.sh` — PASS.
- Native DBLM case #203 — PASS.
- Native DBLM case #39 (explicit transaction + unique-index regression) — PASS.
- Native perf cases #42 and #45 — PASS at 100K rows / 10K individual autocommit updates.
- Case #42 (indexed value changes): 18.964 s in this environment.
- Case #45 (indexed value unchanged): 20.260 s in this environment.
- These single samples do not demonstrate a wall-clock speedup; they confirm
  the benchmark and correctness paths. The expected benefit is avoiding
  secondary-index page mutations when extracted values do not change. Repeat on
  the user's Termux device and compare multiple rounds before drawing a timing
  conclusion.
