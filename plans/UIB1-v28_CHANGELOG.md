# UIB1-v28 — Channel-backed menu selection state

## Changes

- Corrected `test/cases/uibash/023_menu_navigation/program.fl` to use the intended
  nested GUARD flow rather than the previous positive-condition branch structure.
- Replaced the callback-local `selected` state with a runtime-owned Channel value.
  The Channel ID is passed to `uibash.on()` as the callback's third argument.
- Each processed key reads `selected` inside a Channel transaction. Down/Up
  updates are written back before releasing the transaction and continuing the
  `loop('#:')` loop.
- The callback now drains keys directly in `loop('#:')`, acknowledges an empty
  input edge with `uibash.inputFinish()`, and requests stop on `q`.
- Updated the case module declaration to include `channel` and `math`.

## Validation

- `make flc -j2`: passed.
- Minimal-feature `flvm` build
  (`jwt=0 dom=0 dblm=0 dbsl=0 http=0 re=0 hash=0 bytes=0`): passed.
- FlatL parser smoke test containing `loop('#:')`, nested inverted GUARD
  conditions, `math.calc()`, and Channel calls: passed.
- Existing runtime Channel native integration case `027_channel_native`:
  passed (`channel-native-ok`) after building its optional math/list/object
  plugins. The test intentionally reports the expected failed worker while
  validating transaction/wait behavior.
- The full `023_menu_navigation` PTY test could not be executed against this
  archive: `bin/flc --mods` and `bin/flvm --mods` do not list `uibash`, and
  compiling the case stops with `unknown module "uibash"`. In this source
  snapshot, `src/lib/mod_uibash.c` and the UIBASH core files exist, but the
  Makefile, native module registry/dispatch, and runtime integration do not
  register/build the `uibash` module. This is a pre-existing integration gap
  outside the menu-test change; no successful PTY result is claimed.
