# FB7-v19 — Intermediate Terminal Instructions and GUARD/null Regression

## Goal

Preserve existing FlatL instruction-stream behavior when `OK` or `FAIL` appears before the final source instruction. In particular, make the exact `json#31 — guard null fails` source compile and execute under FB7 without changing GUARD evaluation semantics.

## Existing behavior reused

- `FB7_OP_GUARD` is still adapted to legacy `OP_GUARD`.
- `flvm` still evaluates the expression through the existing `flat_value_eval_guard()` path.
- A false unmapped GUARD still takes the existing logical-FAIL path.
- `FB7_OP_OK` and `FB7_OP_FAIL` are still adapted directly to legacy `OP_OK` and `OP_FAIL`; their existing VM dispatch remains authoritative.

## Change

The FB7-v18 compiler and loader required every `OK`/`FAIL` instruction to be the final instruction in a block and rejected any instruction after a terminal. FlatL source can contain a terminal instruction followed by unreachable source instructions. The `json#31` case is:

```flat
#main
  x = 1
  x == null
  FAIL
  OK
```

The compiler now encodes operand-free `OK`/`FAIL` wherever they occur in the block. The loader accepts those instructions in the stream. The existing final-block-terminal requirement remains: the last instruction in each currently supported block must still be `OK` or `FAIL`. Runtime execution naturally stops at the first terminal reached; later encoded instructions remain unreachable in that execution path.

No new GUARD evaluator, comparison rule, branch instruction, or control-flow model is introduced.

## Regression coverage

`test/fb7/executable_terminal_smoke.sh` now includes:

1. The exact `json#31` source, compiled and executed under FB7 and FB6, with exit-code parity (`2`).
2. An observable companion: after `x == null`, `io.outln('guard unexpectedly passed')` would run only if the guard incorrectly succeeded. The test requires exit code `2` and empty stdout under both FB6 and FB7.

This separates the original compile-time rejection from a genuine null-comparison semantic regression.

## Validation

- `make flc -j2` — passed.
- `make flvm-minimal -j2` — passed.
- `make test-fb7-exec-minimal -j2` — passed, including both GUARD/null regressions and FB6 parity.
- `make test-fb7-container -j2` — passed.
- `make bin/libflat_math.so` — passed.
- `test/fb7/native_assign_smoke.sh` — passed.
- `test/fb7/native_call_smoke.sh` — passed.

The focused `bin/run_tests 'json[031]'` command was unavailable in the extracted archive because the generated `bin/run_tests` harness is not included; the equivalent exact source is covered directly by the FB7 executable smoke test.

## Scope boundary

This stage does not add `CALL`, `RETURN`, `FOREACH`, `NEXT`, `FREE`, imported ordinary blocks, or broader block-label support. Those remain subsequent FB7 integration work and should adapt the existing VM instructions rather than duplicate their runtime semantics.
