# UIB1-v24 — Input responsiveness during draw

## Changes

- Added `test/cases/uibash/024_input_during_draw/` with a FlatL application and
  PTY driver.
- The PTY driver waits for `Draw-start` before sending `q`, ensuring the key is
  injected while the draw callback is suspended in `task.sleep()`.
- Asserts that `Key-q` is output before `Draw-finish`, then verifies the
  application exits and prints `Goodbye`.
- Verifies restoration of the PTY's original termios settings after normal
  `uibash.exit()`.
- Updated `test/cases/uibash/README.md` and `plans/UIBASH_ROADMAP.md`.

## Scope

No runtime behavior or public API was changed. Forced runtime CANCEL and
signal-driven teardown are not covered by this test.

## Validation

Pending execution of the documented UIBASH build and test commands.
