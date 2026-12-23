# FB7-v23 — Implicit Block Termination Compatibility

**Base:** `flatL-FB7-v21.zip` plus the `FB7-v22.patch` implementation.  
**Target:** restore the legacy compiler/VM behavior in which a block is not required to end in an explicit `RETURN`, `NEXT`, `JUMP`, `OK`, or `FAIL`.  
**Compatibility:** no synthetic terminal opcode is appended. Explicit terminal instructions retain their existing meaning. The legacy VM remains the execution engine.

## Changes

- FB7 compiler lowering accepts non-empty blocks that end without an explicit terminator.
- FB7 loader adaptation accepts the same block shape; it no longer rejects a block solely because its last instruction is not an explicit terminator.
- The compiler does not append `OK`, `RETURN`, or any other opcode to emulate termination.
- When execution reaches the end of the adapted bytecode stream, the existing VM reports `FLAT_TERM_COMPLETE` through its normal end-of-stream path.
- Existing explicit `OK`, `FAIL`, `RETURN`, `NEXT`, and `JUMP` instructions are unchanged.

## Tests

- `test/fb7/version_selector.sh` compiles a FB7 program with an implicit block end.
- `test/fb7/executable_terminal_smoke.sh` executes a FB7 program with an implicit end, alongside explicit OK/FAIL and FB6 parity checks.
- The four previously blocked type fixtures `002_u8_range_panic`, `003_u8_rebind_incompatible`, `004_t8_len_panic`, and `006_retype_panic` compile successfully under FB7.

## Scope boundary

This stage does not add schema support, typed native-call comparisons, or new type-system behavior. It only removes the FB7-only explicit-terminator restriction and preserves the existing VM's natural end-of-stream completion semantics.
