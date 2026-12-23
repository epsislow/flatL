# FB7-v18 — Standalone Native CALL and fbdense `&na`

**Base:** FB7-v17 Native Declaration Transport, including the validated v16 ASSIGN/GUARD slice.

## Goal

Enable standalone native calls in FB7 while preserving the existing FlatL `use native` / `@fb:natives` model and the fbdense `&na` syntax.

## Representation

- FB7 emits an optional `NATV` section containing deduplicated `(module-token, function)` symbols actually used by executable native calls. The module token preserves an alias when the source uses one.
- `FB7_OP_NATIVE` is now executable in CODE v1. Its operands are: `FB7_OPERAND_NATIVE` index into `NATV`, UTF-8 argument expression, line modifier, UTF-8 result-binding name (empty when absent), and an optional block reference for a mapped `~` handler.
- `NATV` indices are file-local symbol references, never runtime native registry IDs. Arguments remain separate from symbol identity.
- The loader selects the declaration list from the current block's FNUN unit, combines the `NATV` symbol with the argument expression, resolves aliases with `flat_native_split_call_manifest()`, and adapts the call to the existing legacy `OP_NATIVE` payload.
- The runtime continues to execute through the existing `apply_native()` / `flat_native_invoke()` path. No second native dispatcher or value system is introduced.
- FNAT remains the process-independent optional-module authorization manifest; FNUN remains the per-unit declaration and alias scope map.

## Supported native surfaces

- Ordinary standalone native calls, with or without `-> result` binding.
- Dense `&na` calls, including native catalog references from `@fb:natives`, pool/slot arguments, and `-> sN` result binding.
- Alias and canonical module names.
- Existing native line modifiers and mapped `#or` handler references are transported using the existing VM semantics.

## Compatibility

- No change to `@fb:natives`, `use native`, alias grammar, or native ABI.
- No native registry/runtime ID is serialized.
- FB6 remains unchanged and is the differential reference.
- Existing CODE v1/v2 codec and container formats remain compatible; this stage only adds a supported executable opcode mapping.

## Tests

`test/fb7/native_call_smoke.sh` covers ordinary native CALL with and without a result binding, alias and canonical names, dense `&na` using `@fb:natives`, dense result binding, mapped `#or` handling, and FB6/FB7 output parity. `make test-fb7-native-calls-minimal -j2` builds a minimal VM plus the optional math plugin and runs this suite.
