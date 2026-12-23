# FB7-v17 — Native Declaration Transport and Native ASSIGN RHS

**Base:** the supplied `flatL-fbd-v1b` archive containing the validated FB7-v16 work.

## Goal

Preserve FlatL's existing `use native` / `@fl:natives` declaration model in FB7, without introducing a second native declaration or dispatch system.

## Contract

- FB7 emits the existing `FNUN` payload as an optional container section.
- `FNUN` retains the FB6 representation: per-native-unit module/alias declarations followed by the native-unit index for each block.
- The block mapping is emitted in FB7's canonical `#main`-first block order, not original FGIR order.
- `flvm` parses `FNUN` into the existing `FlatBytecode.native_units` and `block_native_unit` fields.
- The existing `vm_native_decls_at_ip()` selects declarations for the executing block. `apply_assign()` continues to resolve native RHS calls with `flat_native_split_call_manifest()`, then dispatches through `flat_native_invoke()`.
- No runtime `native_id` is serialized. Native IDs remain registry/build-specific and are resolved by the existing runtime.
- Native declaration validation uses the existing `flat_native_use_validate_program()` and `flat_native_tag_validate_program()` checks.

## Scope of v17

This stage enables declared native calls used as ASSIGN RHS expressions, including module aliases and canonical module names. Direct standalone native instructions (`FGIR_IO`, including dense `&na`) are deliberately left for v18 so the first transport step can be independently validated.

The existing `fbdense` catalog syntax and structured native references are unchanged. v17 does not add a new `@fl:natives` grammar, alter declaration scope, or change native ABI/dispatch.

## Validation

`test/fb7/executable_terminal_smoke.sh` includes FB6/FB7 differential execution for native `ASSIGN` RHS with an alias and with a canonical module name. The existing FB7 container/codec tests remain required.
