# FB7-v30 – Function / FFUN Linking Compatibility

## Scope

This stage fixes FB7 compilation of function catalogs whose definitions are valid metadata but whose configured executor is not present in the current translation unit. It also permits compiler-generated function implementation blocks in FB7 CODE while keeping ordinary additional blocks subject to the existing `#label` and zero-parameter restriction.

## Implementation

- FFUN serialization still requires every function implementation block to exist.
- An executor block may be external to the current compilation unit. In that case FFUN retains the stable block ID derived from the declared executor label instead of rejecting compilation.
- At runtime, invocation continues through the existing VM block lookup; no synthetic executor is created.
- Compiler-generated function implementation blocks are admitted as internal code blocks. Other non-`#` blocks and all direct block parameters remain rejected.
- No task, sync, scheduler, Channel, or worker-pool behavior is changed.

## Prerequisites (WSL / fresh checkout)

- `jwt=1` (default): harness-urile `task`/`sync` cer `make tf-psa-crypto-native` (sau `make flatl` / `make tools`, care o trag ca dependență). Makefile: target-urile `test-task-*` / `test-native-task-*` depind de `$(TF_PSA_CRYPTO_LIB)`.
- Cazurile `task#102`–`#103` folosesc `bin/flatl` (`make flatl` în pasul `compile` al cazului).

## Local validation

- `make flc -j2` – passed.
- `make flvm-minimal -j2` – passed.
- `make fbdump -j2` – passed.
- `FLAT_FB_VERSION=7 bin/run_tests 'flc[011]' 'flc[014]' 'flc[019]' -v -o` – 3/3 passed.
- Function-focused types selection (`types[098-099]`, `types[101-142]`, `types[159]`, `types[162]`, `types[257-258]`) – 48/48 passed.
- `FLAT_FB_VERSION=7 bin/run_tests types -v -o` – 251/251 passed.
- `bin/run_tests types -v -o` – 251/251 passed (FB6 default path).
- `FLAT_FB_VERSION=7 bin/run_tests 'fbdump[004-006]' -v -o` – 3/3 passed.

A full non-minimal `make flvm -j2` attempt exceeded the local command time limit; the minimal VM build and targeted test suites completed successfully.

## Validation status

Local validation complete. Awaiting Termux validation.
