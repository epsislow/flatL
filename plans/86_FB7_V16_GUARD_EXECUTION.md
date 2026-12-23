# FB7-v16 — Complete GUARD Execution Slice

**Base:** FB7-v15 complete archive.

## Goal

Complete the planned executable GUARD slice while preserving the existing FlatL VM semantics. FB7 serializes the existing guard expression and optional handler block reference; the `flvm` adapter reconstructs the legacy `OP_GUARD` payload and the VM continues to use `flat_value_eval_guard()` and its established panic/failure paths.

## Supported behavior

- Any number of GUARD instructions in `#main` and supported handler blocks.
- Existing expression evaluator behavior, including variable references and the six comparison operators `==`, `!=`, `<`, `>`, `<=`, and `>=`.
- Dense `&gu` instructions, lowered through the existing dense-to-FGIR text adapter; no second comparison evaluator is introduced.
- Mapped `#or` handlers using the existing resolution order: instruction index, owner-block line label, then nested `#or` short alias.
- Parser-generated indented local `#or` handlers and nested handlers.
- False GUARD with no handler remains logical `FAIL`; true GUARD continues sequentially; evaluation errors continue through the existing VM panic path.
- `#panic.*` blocks needed by that panic path are carried with block labels. `PLIN` records preserve the source location of ASSIGN/GUARD instructions so exact and block-scoped panic handlers, including `#panic.any`, resolve as in FB6.
- ASSIGN remains adapted to the existing `OP_ASSIGN` path. Its optional TILDE handler block reference is now represented when present.

## CODE v1 contracts

- GUARD operand 0: `FB7_OPERAND_EXPR` referencing a UTF-8 constant containing the canonical expression.
- Optional GUARD operand 1: `FB7_OPERAND_BLOCK` referencing the mapped `#or` handler block.
- ASSIGN retains the v15 source-line and line-modifier operands. For a TILDE assignment with a resolved handler, an optional third `FB7_OPERAND_BLOCK` carries that handler.
- CODE block IDs are dense ordinal IDs. The container's `BLBL` section carries the corresponding labels; `flvm` converts block references to bytecode entry offsets.
- `PLIN` carries instruction IP to source-location mappings for panic routing.

No call frame or generic branch/merge construct is introduced. A false GUARD jumps directly to the handler block entry, exactly as the existing VM does.

## Executable subset boundary

The supported program consists of `#main` plus `#or.*` and `#panic.*` handler blocks. Each block contains supported ASSIGN/GUARD instructions and ends in `OK` or `FAIL`. Block parameters, functions, native declarations/modules, schema catalogs, and other control-flow/runtime instructions remain unsupported and are rejected by the FB7 compiler. `RETURN` remains unsupported. FB6 generation and VM behavior are unchanged.

## Validation

- `make test-fb7-exec-minimal -j2` — compiler/VM executable tests with optional modules/transports disabled.
- `make test-fb7-container -j2` — container writer/loader, CODE v1/v2, VALUE registry, and version-selector tests.
- Executable tests cover mapped and unmapped guards, variable expressions, all six comparisons, dense `&gu`, local and nested handlers, `#panic.any`, block-scoped `#panic` handling, ASSIGN behavior, and FB6 differential execution.
