# Stage970 — DBLM Numeric Key Index Foundation

## Scope

Stage970 establishes the opt-in configuration and persistent storage foundation for the signed-integer Key Tags range index. It deliberately does not enable numeric-index query planning or claim that the index is populated. Existing range and `between` queries continue through the established dictionary-scan path.

## Open options

- `numericKeyIndex` accepts 0 (default) or 1 and requires Key Tags mode 1.
- `keyTagsMode` is accepted as the plural alias for the existing `keyTagMode` option. Supplying both with the same value is accepted; conflicting values are rejected.
- The numeric mode is process-registry compatible: all handles sharing an active LMDB environment must agree (`dblm.open.numeric_key_index_busy`).
- Persistent mode is stored in the FKT3 settings record. An environment persisted with numeric mode 1 cannot be reopened with the option omitted/disabled (`dblm.open.numeric_key_index_mismatch`). Existing FKT1/FKT2 settings remain readable and are upgraded transactionally to FKT3.

## Persistent storage

- Adds `__flat_dblm_numeric_keytags_v1` as an `MDB_DUPSORT` DBI.
- Adds the `numericIndexState` settings value: 0 disabled, 1 BUILD_REQUIRED, 2 READY.
- Enabling the option never marks the index READY just because the DBI exists. Stage970 initializes/retains BUILD_REQUIRED until an explicit backfill stage populates and validates it.
- `dblm.reset()` preserves the currently empty numeric DBI and resets its state to BUILD_REQUIRED. Numeric postings are not written until the next implementation stage.
- The numeric DBI is reserved from the public primary-key namespace.

## Ordered integer encoding

`src/lib/flat_dblm_numeric_key.h` defines a reversible signed-int64 encoding: reinterpret the signed value modulo 2^64, flip bit 63, then serialize big-endian. Bytewise order therefore matches signed numeric order across `INT64_MIN` through `INT64_MAX`.

The planned composite DBI key for a future posting is `field bytes + NUL + ordered int64 bytes`; primary keys are duplicate values. Stage970 adds and tests the encoding primitive but does not yet write numeric postings.

## Tests

- #187 verifies the option, FKT3 persisted settings, numeric DBI flags, close/reopen, and reset behavior.
- #188 verifies numeric mode requires Key Tags mode.
- #189 verifies persisted numeric mode cannot be silently disabled.
- #190 verifies signed-int64 encoding round-trips and preserves lexical ordering at negative, zero, positive, and boundary values.
- #191 verifies numeric mode compatibility across shared handles.
- #192 verifies FKT2-to-FKT3 settings migration.
- #193 verifies conflicting singular/plural Key Tags mode aliases are rejected.

## Deferred to Stage971+

- `dblm.numericIndexBuild(db)` bounded/resumable backfill and READY publication.
- Atomic numeric posting updates for set/overwrite/delete/clear/prune and reset lifecycle details.
- Range and inclusive BETWEEN planner integration using `MDB_SET_RANGE` / cursor bounds.
- Performance benchmarks and full numeric-index explain telemetry.

This split prevents false-negative query results from a partially populated index.

## Validation

- `make CC=clang flvm jwt=0`: PASS.
- GCC strict syntax validation of `flat_dblm_runtime.c` and `mod_dblm.c` with `-Wall -Wextra -Werror`: PASS.
- `make docs jwt=0 tls=0`: PASS (89 sections).
- DBLM harness: 184 cases PASS. Eight additional cases that require the unavailable vendored TF-PSA native static library could not be run in this environment (#78, #124, #125, #127–#130, #133). Case #6 is not present in the archive.
- WASM/Emscripten was not run because `emcc` is unavailable.
