# Stage998.2 — Live Output in the Native Test Runner

## Goal

Make long-running test cases visibly active without changing the existing
capture-and-assert behavior.

## CLI

- `-o`
- `--outlive`

Both enable live forwarding of child stdout and stderr when the case sets
**`outlive = true`** in `case.toml`. The CLI flag is opt-in; per-case `outlive`
limits which tests stream (and use a PTY on POSIX).

## Implementation

- Carry the option through `FlatCaseRunOptions` (`live_output = CLI -o && case outlive`).
- POSIX live capture uses `forkpty()`; pipe/`popen()` remains for non-live runs.
- Live `popen()` reads use `_IONBF` and forward each chunk to runner stdout with flush.
- Windows `CreateProcess` pipe capture does the same.
- Continue retaining the existing bounded output tail for output assertions and
  error reporting.
- Suppress the later `show_output` replay in live mode.

## Validation

Build `bin/run_tests` with `make run_tests`. Run a long-running case that emits
periodic output and confirm each line appears before the child exits. Confirm
that normal mode remains buffered and that existing output assertions still
work. Validate POSIX and Windows builds.
