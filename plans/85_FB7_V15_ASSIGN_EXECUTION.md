# FB7-v15 — ASSIGN Execution Integration

**Base:** FB7-v14 complete archive.

## Goal

Execute existing FlatL `ASSIGN` instructions from FB7 without creating a second assignment implementation. FB7 stores the source-level assignment payload and line modifier in typed CODE operands; the `flvm` FB7 loader adapts these to the existing legacy `OP_ASSIGN` payload. Runtime execution therefore continues through `apply_assign()` and the existing FlatL assignment, value parsing, type, path, collection, and ownership machinery.

## CODE v1 ASSIGN contract

Each `FB7_OP_ASSIGN` has two operands, in order:

1. `FB7_OPERAND_CONST` referencing a `FB7_CONST_UTF8` constant containing the complete canonical assignment line (including its original LHS/RHS syntax).
2. `FB7_OPERAND_I64` containing the existing `FgirLineMod` value (`NONE`, `Q`, or `TILDE`).

The complete line is intentionally preserved rather than reimplementing FlatL's assignment grammar or value model in FB7. The adapter reconstructs the existing `OP_ASSIGN` payload, including the zero handler offset required for an unmapped `TILDE` form. `flvm` remains responsible for evaluating the RHS and applying all existing runtime semantics.

The FB7 execution slice accepts a single `#main` block containing zero or more ASSIGN instructions, optionally one unmapped GUARD immediately before the final terminal, and a final `OK` or `FAIL`. Variable slot capacity is computed using the existing `count_var_slots()` logic and written to the FB7 container; the loader transfers it to `FlatBytecode.var_slots`.

## Current supported assignment values and operations

Because the adapter calls the existing `OP_ASSIGN` path, it does not narrow RHS values to a hand-written scalar subset. The execution smoke test covers signed and unsigned typed scalars, floating point, booleans, strings, lists, objects, repeated assignment, const enforcement, nested object/list path assignment, and variable-to-variable assignment. FB6 is used as the behavioral reference for both successful execution and const-assignment failure.

## Explicit limits of this executable slice

This stage does not yet serialize schema catalogs or native declaration metadata. Therefore programs requiring declared schemas, native modules/declarations, multiple blocks, block parameters, functions, mapped `#or` handlers, or other control-flow instructions remain rejected. This is a boundary of the current FB7 loader/metadata integration, not a limitation added to `apply_assign()` or the FlatL runtime value system. GUARD with variables and handler integration are the next and final planned stage, FB7-v16.

The existing legacy VM ASSIGN payload limit is preserved; oversized assignments are rejected by the compiler. FB6 output and runtime behavior are unchanged.

## Validation

- `make test-fb7-exec-minimal -j2` — compiler/VM executable smoke tests with optional modules/transports disabled, including FB6 parity.
- `make test-fb7-container -j2` — writer, loader, CODE v1, value registry, CODE v2, and selector tests.
- Nested object/list path assignment was also executed in both FB6 and FB7.
