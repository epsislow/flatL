# UIB1-v23

- Added `023_menu_navigation`, an end-to-end FlatL application smoke test over
  a real PTY.
- The app displays a three-item menu, handles Up/Down navigation, confirms the
  selected item with Enter, and exits on `q`.
- The PTY driver waits for the menu prompt, sends Down/Down/Up/Enter, verifies
  `Chosen: Beta`, then sends `q` and verifies the goodbye output and clean exit.
- No production runtime code or public API changed. The test intentionally
  exercises the existing UIBASH input subscription/FIFO and output APIs.

## Validation

- `make flc flvm-minimal uibash=1 -j2 -B`: passed.
- `bin/run_tests uibash -v`: 23 passed, 0 failed.
