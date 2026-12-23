# FB7-v27 — Function / CALL_BLOCK Integration

## Scope

Enable the existing FlatL function runtime in FB7 without replacing its semantics.

- Permit `FgirProgram` function definitions in the FB7 executable compiler.
- Emit the existing FFUN function catalog into the FB7 container and load it into `FlatBytecode`.
- Preserve legacy block IDs (the stable label hash, with `#main` = 0) so executor `CALL_BLOCK` expressions and FFUN block references resolve identically to FB6.
- Adapt `FGIR_CALL_BLOCK` to `OP_CALL_BLOCK` through the existing legacy payload format.
- Adapt `FGIR_FUNC_CALL_VM` to `OP_CALL_FUNCTION` through the existing legacy payload format, including dynamic tag calls.
- Preserve existing FLVM function executor, parameter binding, typed slot validation, return binding, overload selection, and schema behavior.

## Implementation files

- `src/common/compile.c`
- `src/common/fb_format.c`

## Local validation

- `make flc -j2` — passed.
- `make flvm-minimal -j2` — passed.
- Built optional test plugins: `libflat_math.so`, `libflat_obj.so`, `libflat_list.so`, `libflat_csv.so`.
- Typed function regression selection (`types[098-099]`, `types[101-142]`, `types[159]`, `types[162]`, `types[257-258]`) — 48/48 passed.
- `FLAT_FB_VERSION=7 bin/run_tests for -v -o` — 11/11 passed.
- `FLAT_FB_VERSION=7 bin/run_tests 'types[053]' -v -o` — 1/1 passed.
- Full FB7 `types` suite — 241/251 passed. The 10 remaining failures are list shape / rectangularity / typed-list COW tests: #260, #261, #263, #264, #265, #267, #270, #271, #272, #273. These are outside this function-integration stage.

## Compatibility

The same 48 typed-function regression tests passed with the default FB6 compiler/VM path. No changes were made to FLVM's function execution implementation.

## Status

Locally tested; awaiting Termux validation. Do not mark the stage validated until the user runs the supplied commands.
