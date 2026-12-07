# Archive 707 — HTTP Shutdown Coordinator Participant

## Changes

- Register `http` as a Core shutdown participant at phase 20, after raw TCP/UDP
  transport phase 10.
- Native libcurl requests continue to use the owning task's cancellation bridge.
  Runtime CANCEL marks all nonterminal tasks before coordinator callbacks, and
  libcurl's transfer-progress callback observes that flag and aborts the transfer.
  Each request then performs its existing response/header/CURL cleanup on its
  worker before the task can become terminal.
- WASM participant invokes `flat_http_wasm_cancel_all()` to abort active Fetch
  `AbortController`s during runtime cancellation.
- DRAIN is unchanged. No native-to-native dependencies were introduced.

## Important boundary

The HTTP participant does not claim that every HTTP worker is already finished
when its synchronous `poll()` returns COMPLETE. Native libcurl request cleanup is
owned by the task executing the request; runtime task cancellation/termination
tracking remains authoritative for final shutdown completion. The participant
only initiates host-level cancellation and is not a replacement for task joins.

## Verification

- `make -j2`
- `sh test/core/shutdown_coordinator_smoke.sh`
- `bin/run_tests flvm[41]`
- `make clean && make -j2 http=1`
- `bin/run_tests flvm[181]`

Full test suite not run. WASM rebuild not run because Emscripten is not available
in this environment.
