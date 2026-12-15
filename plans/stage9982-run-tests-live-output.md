# Stage998.2 — Live Output in the Native Test Runner

## Goal

Make long-running test cases visibly active without changing the existing
capture-and-assert behavior.

## CLI

- `-o`
- `--outlive`

Both enable live forwarding of child stdout and stderr. The option is opt-in;
without it, output remains buffered and displayed according to `show_output`.

## Implementation

- Carry the option through `FlatCaseRunOptions`.
- POSIX `popen()` capture forwards each read chunk to runner stdout and flushes.
- Windows `CreateProcess` pipe capture does the same.
- Continue retaining the existing bounded output tail for output assertions and
  error reporting.
- Suppress the later `show_output` replay in live mode.

## Validation

Build `bin/run_tests` with `make run_tests`. Run a long-running case that emits
periodic output and confirm each line appears before the child exits. Confirm
that normal mode remains buffered and that existing output assertions still
work. Validate POSIX and Windows builds.
