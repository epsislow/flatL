# FFI9 — Error Handling and Resource Lifecycle

## Scope

FFI9 hardens the FFI runtime's error and ownership contracts without changing
its public FlatL API or introducing forceful thread cancellation.

## Covered behavior

- Invalid signature text does not publish a signature handle.
- Independently created signatures receive distinct numeric IDs.
- Closing one signature invalidates only that ID; another remains usable.
- Repeated close and stale signature lookup fail without corrupting runtime state.
- Invalid library, symbol, and call handles fail without creating resources.
- A started call remains valid after its signature, symbol, and library public
  handles are closed. The call owns its prepared ABI frame and a symbol/library
  pin until completion and call close.

## Validation

- VM regression: `mod_ffi#5` closes the signature, symbol, and library directly
  after `ffi.start()`, then waits for the call and expects `42`.
- Standalone runtime regression: `make ffi=1 test-ffi-runtime`.
- Existing VM, call-manager, library-manager, and signature tests remain required.

## Explicit non-goals

- No `forceClose()` or unsafe native thread termination.
- No change to `str` / `cstr` ABI semantics.
- No change to the numeric opaque-handle API.
- No claim that arbitrary native faults can be recovered in-process.

### FIX3 — Termux temporary executable path

The standalone runtime test now creates its temporary executable under
`$TMPDIR` (falling back to `$TMP`, then `/tmp`) using `mktemp`, and removes it
on exit. This avoids assuming that `/tmp` is writable on Android/Termux.
