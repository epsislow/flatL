# FB7-v20 — Ordinary Blocks, CALL and RETURN

## Goal

Extend the executable FB7 subset from `#main` plus `#or`/`#panic` handlers to ordinary and imported blocks, and connect the existing FlatL `CALL` and `RETURN` instructions to the current `flvm` call stack.

## Existing runtime behavior reused

- `FGIR_CALL` resolves a statically named block in the linked FGIR program.
- The compiler represents the target as a CODE `BLOCK` operand, not as a bytecode offset.
- The loader resolves that block reference to the adapted legacy block-entry offset and emits the existing `OP_CALL` payload (target offset followed by the existing result-name string field).
- `FGIR_RETURN` becomes operand-free `OP_RETURN`; the VM's existing return-frame and loop-frame behavior remains authoritative.
- No new call stack, return convention, block invocation semantics, or value model is introduced.

## Ordinary and imported block labels

- `#main` remains CODE block 0. Other linked blocks retain their existing order after `#main`.
- Additional blocks may use ordinary labels, import-prefixed labels, `#or` labels, or `#panic` labels, provided they have no block parameters.
- BLBL validation requires `#main` first, `#`-prefixed non-main labels, no whitespace/control bytes, and no duplicates.
- FNUN remains mapped per block after the `#main`-first reorder. This preserves imported source-unit native alias scope when a block is called from another source unit.

## Terminal behavior

A supported block may end with `RETURN`, `OK`, or `FAIL`. `RETURN` may also occur before later unreachable source instructions, consistent with the existing instruction-stream behavior. `#panic` handler return restrictions remain enforced by the existing FGIR validation.

## Tests

`test/fb7/block_call_smoke.sh` covers:

1. Nested ordinary-block calls, intermediate `RETURN` with unreachable trailing instructions, and final `RETURN` from `#main`, with FB6/FB7 output parity.
2. A call into an imported, prefixed block that uses a native alias declared in the imported source unit; this checks FNUN block-to-unit mapping after canonical block ordering.
3. `io.docs('#H')` enumeration of imported block labels.
4. `io.docs('#or')` enumeration of an `#or` handler whose body ends in `RETURN`.
5. The existing `io.docs` 25-entry display cap with a 31-block program.

Run with `make test-fb7-block-calls-minimal -j2`. The test reuses the minimal VM build and optional math plugin.

## Scope boundary

This stage does not add dynamic `CALL_BLOCK`, `JUMP`, `FOREACH`/`NEXT`, `FREE`, function calls, or block parameters. Those remain separate compatibility work and must continue to adapt existing FlatL runtime instructions rather than inventing semantics.
