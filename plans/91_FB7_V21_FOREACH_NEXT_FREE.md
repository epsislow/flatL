# FB7-v21 — FOREACH/NEXT and FREE

## Goal

Close the remaining collection-loop and explicit-release gaps exposed by the FB7 compatibility run: `io#19`, `json#40`, `obj#14`, `obj#15`, and `io_ctx#7`.

## Existing VM behavior reused

- `FGIR_FOREACH` is encoded as a typed `FB7_OP_FOREACH` with a `BLOCK` operand for the loop body and a UTF-8 `CONST` containing the original `foreach(collection, item, '#block')` instruction text.
- The loader resolves the block operand to its adapted legacy bytecode entry offset and emits the existing `OP_FOREACH` payload: the 32-bit loop-body offset followed by the original NUL-terminated instruction text.
- `FGIR_NEXT` is operand-free `FB7_OP_NEXT`, adapted directly to the existing `OP_NEXT` instruction. Existing loop-frame continuation and resume behavior remains authoritative.
- `FGIR_FREE` is encoded with a UTF-8 `CONST` containing the validated variable name. The loader emits the existing NUL-terminated `OP_FREE` payload, so `apply_free()` continues to own release, slot reset, and I/O-context notification semantics.
- No new collection evaluator, iterator, loop stack, ownership system, or free behavior is introduced.

## Supported FOREACH cases

The executable slice covers the existing FlatL collection expression evaluator for:

1. A LIST held in a variable.
2. A LIST returned by `json.parse_list()`.
3. An object path resolving to a LIST (`o.tags`).
4. A LIST literal (`[1, 2, 3]`).

The original instruction text is retained for the VM's existing parser, including the item variable and loop-block token. The typed BLOCK operand is used for the bytecode target offset; the VM still resolves and validates the textual loop-block token using its established behavior.

A block ending in `NEXT` is accepted as a valid loop-body endpoint. Other blocks continue to require a final `RETURN`, `OK`, or `FAIL`.

## FREE and I/O context behavior

`FREE` is emitted as the existing `OP_FREE`. In particular, freeing the variable currently referenced by `io.ctxout()` continues to invalidate the context reference. A subsequent output operation must raise the existing `io.ctx_stale` panic; FB7 does not suppress or redefine this behavior.

## Tests

`test/fb7/foreach_free_smoke.sh` checks FB6/FB7 exit/output parity for the four collection cases above and for the active `io.ctxout` reference released by `free()`.

Run with:

```sh
make test-fb7-foreach-free-minimal -j1
```

The target builds the minimal VM, enables the optional math plugin required by the literal-list test, and runs the parity smoke suite.

The following established suites also pass locally:

- `make test-fb7-exec-minimal -j1`
- `make test-fb7-container -j1`
- `make test-fb7-native-calls-minimal -j1`
- `make test-fb7-block-calls-minimal -j1`

## Scope boundary

This stage does not add `FOR`, `WHILE`, `DOWHILE`, dynamic block calls, `JUMP`, or general-purpose iterator abstractions. It only connects the existing `FOREACH`, `NEXT`, and `FREE` instructions to the established VM implementation.
