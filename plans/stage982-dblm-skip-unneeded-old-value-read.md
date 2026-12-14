# Stage982 – DBLM Skip Unneeded Old Primary-Value Reads

## Goal

Avoid reading the existing primary JSON value during `dblm.set()` when no
READY secondary JSON index needs the old value. This removes an unnecessary
LMDB primary-DBI lookup from the common no-index and index-not-yet-built paths.

## Implementation

- `flat_dblm_set()` performs the initial `mdb_get()` only when Key Tags mode is
enabled, because Key Tags write maintenance must distinguish a new primary
key from an overwrite while the relevant tag backfill is not READY.
- Secondary-index maintenance now receives the old-record lookup state. It
  performs the lookup itself only after reading the catalog and finding at
  least one READY secondary index.
- A catalog containing only definitions that are not READY does not trigger
  an old primary-value read; later `indexBuild()` scans the latest primary
  values as before.
- Delete and scan-delete paths retain their existing old-value lookup and
  maintenance behavior.
- No API, persistent format, transaction grouping, noSync, or LMDB durability
  changes. Each autocommit `dblm.set(db, ...)` still owns one LMDB write
  transaction.

## Tests

- DBLM #204 verifies no-index insert/overwrite, writes while a defined index
  is not READY, index build over the latest value, and correct maintenance
  after the index becomes READY.
- Existing DBLM #203 continues to cover unchanged extracted values.

## Validation

- Clang Native build of `flvm`, `flc`, and `run_tests`: PASS.
- DBLM targeted regressions #111–115, #148–155, #184, #187–201, #203–204:
  PASS 31/31. This covers online rebuild journaling, Key Tags and numeric
  posting maintenance, explicit transaction behavior, and the new lazy-read
  regression.
- Additional DBLM #85 and #165: PASS; together with #203–204, 4/4.
- `sh -n` for the scale benchmark and #46 runner: PASS.
- `make CC=clang jwt=0 tls=0 docs`: PASS (89 sections).
- Scale benchmark #46 at 100K rows / 10K individual autocommit updates: PASS,
  15,606,346 us. A 500K/25K run exceeded this execution environment's
  two-minute limit; no result is claimed for that size.
- Regression benchmarks #42 and #45 at 100K/10K: PASS, 19,575,273 us and
  15,760,957 us respectively. These READY-index cases are not expected to
  benefit from this stage; they verify that the indexed path remains intact.
- No WASM/Emscripten validation is claimed.
