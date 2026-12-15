# Stage999 — POSIX Live PTY EOF Handling

## Goal

Correct the POSIX `forkpty()` live-output capture path when the child process
exits and closes its PTY slave. On Linux, reading the PTY master may then fail
with `EIO` rather than returning zero. This is normal end-of-stream behavior
and must not be reported as a shell-capture failure.

## Changes

- Treat `read() == -1 && errno == EIO` as EOF in both PTY read loops, whether
  or not an output capture buffer is supplied.
- Preserve `EINTR` retry behavior and all other read-error handling.
- Extend the existing `port[5]` shell-capture test to exercise live PTY output,
  verify a successful child exit, and verify that the output remains captured.
- Do not change the live-output CLI, per-case opt-in, Windows implementation,
  or default non-live `popen()` path.

## Validation

- `git apply --check` against archive 85.
- Build the focused test with `make test-port-shell-signal`.
- Run the focused test and verify both signal-status and live-PTY paths.
