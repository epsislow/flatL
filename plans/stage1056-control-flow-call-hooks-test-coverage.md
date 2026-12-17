# Stage1056 – Control Flow & Call Hooks Test Coverage

## Scope

Add regression coverage for the already implemented `while`, `dowhile`, and `loop` control-flow instructions and the `@call:pre` / `@call:post` block attributes. This stage is test-only; no production implementation, VM semantics, compiler semantics, or public API changes are intended.

## Existing coverage reviewed

- `while`: initial true/false condition, string-variable condition, early `return`.
- `dowhile`: unconditional first body entry and repeated iterations.
- `loop`: repeat until `return`.
- `@call`: basic `post`, compile-time IR expansion, rejection when directive is between instructions, and exclusion of a `for` local body.

## Added tests

- `while#5`: `next` skips the remainder of the current body and continues iteration.
- `dowhile#3`: `return` exits after the unconditional first body entry.
- `loop#2`: `next` skips the body tail; `return` exits the unconditional loop.
- `block_attrs#3`: both `@call:pre` and `@call:post` expand around a matching instruction.
- `block_attrs#4`: parent-block `@call:post` does not instrument local `while`, `dowhile`, or `loop` bodies.
- `block_attrs#5`: `@call:pre("return")` matches the exact control-flow instruction and runs before it.

## Validation

- All six added `.fl` programs compile successfully with `bin/flc`.
- `flc --dump-ir` confirms expected `WHILE`, `DOWHILE`, `LOOP`, `NEXT`, `RETURN`, and hook expansion placement.
- TOML syntax for all six new test manifests was parsed successfully.
- Runtime tests require `bin/flvm`; building `flvm` did not complete within the available 300-second build window, so runtime PASS is not claimed here.

## User validation commands

```sh
bin/run_tests 'while[5]' -v -o
bin/run_tests 'dowhile[3]' -v -o
bin/run_tests 'loop[2]' -v -o
bin/run_tests 'block_attrs[3-5]' -v -o
bin/run_tests 'while[1-5]' -v -o
bin/run_tests 'dowhile[1-3]' -v -o
bin/run_tests 'loop[1-2]' -v -o
bin/run_tests 'block_attrs[1-5]' -v -o
```
