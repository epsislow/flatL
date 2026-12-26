# UIBASH native/Core suite

All UIBASH Core and native-terminal regression cases belong in this suite. Add executable `case.toml` cases alongside the behavior they validate. PTY- or platform-dependent cases must be explicitly guarded and must not make unrelated default test runs depend on an interactive terminal.

Shared Core behavior belongs here even when it is also exercised by the WASM host.
