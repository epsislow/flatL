# Stage 701 — UIWeb Dock Toggle and Graceful Shutdown Fix

## Issues observed in archive 700

1. The UIWeb Dock button displayed two state markers (`[+] [+] UIWeb`).
   `_renderEmbedded()` selected `firstChild`, which is the indentation text node
   created by the multiline HTML markup, rather than the marker `<span>`.
2. FLEditor Stop requested runtime DRAIN without first stopping the UIWeb host.
   A UI Task blocked in `uiweb.wait(ui)` could therefore remain waiting while its
   browser windows were still open.

## Changes

- Resolve `.fleditor-dock-restore-mark` with `querySelector()` and update only
  that marker element. The button label remains a single `[−] UIWeb` or `[+] UIWeb`.
- During graceful Stop, call `window.fleditorUiWebHost.stop()` before
  `flat_wasm_request_shutdown(DRAIN)`.
- `FleditorUiWebHost.stop()` marks the host stopped, closes every remaining
  UIWeb window, and forwards each `close` event through the existing WASM bridge.
  The runtime's close-event path wakes tasks suspended in `uiweb.wait(ui)`.
- If stopping the UIWeb host reports an error, log a warning and continue the
  runtime shutdown request rather than abandoning shutdown.
- Force Stop remains the escalation path if other tasks do not finish.
- Bump the UIWeb host script cache version.

## Verification

- `make fleditor-uiweb-smoke`
- `make fleditor-shutdown-smoke`

The full repository test suite was not run.
