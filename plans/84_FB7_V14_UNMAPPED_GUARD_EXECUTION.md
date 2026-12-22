# FB7-v14 — Unmapped GUARD Execution

**Base:** FB7-v13 complete archive.

## Scope

Extend the first executable FB7 slice to accept either:

- one `#main` instruction: `OK` or `FAIL`; or
- one `#main` block containing exactly an unmapped `GUARD` expression followed by `OK` or `FAIL`.

There are no block parameters, functions, native declarations, additional blocks, or mapped `#or` handlers in this slice. `RETURN` remains deferred.

## CODE v1 operand contract

The FB7 `GUARD` instruction has exactly one operand:

- kind: `FB7_OPERAND_EXPR`;
- value: index of one `FB7_CONST_UTF8` constant;
- aux: zero.

The constant stores the existing FlatL guard expression text as UTF-8 bytes without a terminating NUL. The legacy VM adapter adds the NUL terminator when constructing its bounded in-memory bytecode view. The following terminal instruction has no operands.

## Runtime adapter

The loader validates the one-block/two-instruction CODE shape and adapts it to the existing `OP_GUARD` payload layout: a zero handler offset followed by the expression text. It appends the existing `OP_OK` or `OP_FAIL` terminal instruction and executes through the existing VM. No new guard evaluator or VM control-flow model is introduced.

Consequently:

- a true guard advances to the next instruction;
- a false guard with no handler produces logical `FAIL` and does not execute the terminal instruction;
- evaluator errors continue through the existing panic route;
- no `#or` handler, synthetic branch, merge, or call frame is introduced.

The legacy guard payload has a one-byte length field, so the compiler rejects expressions that cannot fit that existing payload representation.

## Build and tests

- `make test-fb7-exec-minimal`: builds the compiler and VM with independently optional modules/transports disabled, then tests FB7 `OK`, `FAIL`, true/false unmapped `GUARD`, mapped-handler rejection, `RETURN` rejection, and FB6 terminal parity.
- `make test-fb7-container`: runs the existing writer, loader, CODE v1, VALUE registry, CODE v2, and version-selector tests.

`src/common/flat_env.c` remains core runtime infrastructure; `env=0` disables only the optional language module.

## Explicit non-goals

- No mapped `#or` handler or multi-block execution.
- No `RETURN`, `JUMP`, `CALL`, `ASSIGN`, loops, `NEXT`, or function integration.
- No CODE v2 execution or VALUE_ID runtime integration.
- No changes to FB6 bytecode generation or VM semantics.
