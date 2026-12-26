# UIB1-v3 — Runtime lifecycle ownership

## Changes

- Added one `FlatUibashCore` owner field to each `FlatRuntime` when UIBASH is enabled.
- Create the Core as part of successful runtime initialization; initialization fails cleanly if Core allocation fails.
- Destroy the Core during runtime teardown, releasing any remaining session records.
- Added `flat_runtime_uibash_core()` as an internal C accessor. It returns `NULL` for a null runtime and when UIBASH is compiled out.
- Added a runtime ownership regression test covering independent Core instances, independent ID sequences, monotonic IDs within one Core, and teardown with live sessions.
- Updated the UIBASH roadmap and suite documentation.

## Validation

- `bin/run_tests uibash -v -o`: 4 passed, 0 failed.
- `make flc -j2 uibash=1`: passed.
- `make flvm -j2 uibash=1 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: passed; `bin/flvm --mods` lists `uibash`.
- `make BINDIR=/tmp/uibash-v3-off-bin flvm -j2 uibash=0 jwt=0 dbsl=0 dblm=0 http=0 dom=0 re=0 hash=0`: passed; `flvm --mods` omits `uibash`.

The full default-dependency FLVM build was not part of this iteration's validation; the reduced-dependency build and the complete UIBASH suite passed.

## Test-output cleanup

- Removed per-test success markers from the four UIBASH cases.
- Removed `show_output = true` and success-only `stdout_contains` assertions
  from those cases; the module-import case remains a compile-only check.
- Kept failure diagnostics (assertion output and the runtime ownership test's
  stderr diagnostic) intact.
- No changes were made to `bin/run_tests` or benchmark/performance cases.
