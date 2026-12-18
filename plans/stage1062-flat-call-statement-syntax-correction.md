# Stage1062 — FlatL Call Statement Syntax Correction

## Scope

Correct the DBLM test programs in cases #245–#279 to follow FlatL's native-call statement form. A call that returns a value is written as:

```flat
module.function(arguments) -> result
result == expected
```

Calls are not nested inside another call's arguments and are not embedded directly in comparison expressions. Chained property access is performed on the captured result variable.

## Changes

- Rewrote native-call result assignments in the affected DBLM tests to the canonical `->` form.
- Split calls used by comparisons into separate call/result statements and plain variable comparisons.
- Split nested expressions such as `list.len(dblm.indexLookup(...))` into two native-call statements.
- Added `bin/check_fl_call_syntax.py`, a focused source checker for qualified native-call statement form. It detects nested/multiple calls and calls embedded in expressions. It is intentionally not a replacement for `flc` and does not claim to validate the full FlatL grammar.
- No DBLM runtime, compiler, VM, LMDB, index, transaction, or JSON-format implementation changes.

## Validation

- `flc` compile-only for all 35 DBLM programs #245–#279: PASS.
- `check_fl_call_syntax.py` over those 35 programs: PASS.
- Runtime tests require the user's Termux `flvm` and have not been executed as part of this stage.

## Commands

```sh
python3 bin/check_fl_call_syntax.py test/cases/dblm/245_format1_val_types/program.fl
bin/run_tests 'dblm[245-279]' -v -o
```
