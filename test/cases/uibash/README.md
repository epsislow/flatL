# UIBASH native/Core suite

All UIBASH Core and native-terminal regression cases belong in this suite.
Host-specific native tests may use PTYs and platform guards, but must remain
discoverable under this suite and must not make unrelated default test runs
depend on an interactive terminal. Shared Core semantics belong here even
when they are later exercised by the WASM host.

UIB1-v2 adds the first executable Core session-registry test. The session
registry is host-neutral and does not acquire or manipulate a terminal.


UIB1-v3 adds runtime ownership coverage: every `FlatRuntime` receives an
independent Core, and runtime teardown releases its Core even when sessions
remain registered. The runtime exposes an internal C accessor for the owning
Core; no public FlatL `uibash.*` functions are introduced in this iteration.

Successful UIBASH regression cases are intentionally silent: do not print
per-test success markers. Cases that use `show_output = true` must capture
program output and replay it from the command only when the tested process
fails. This preserves compiler/assertion diagnostics without replaying success
output. This is a test-case convention only; do not change `bin/run_tests`.
