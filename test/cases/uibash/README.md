# UIBASH native/Core suite

All UIBASH Core and native-terminal regression cases belong in this suite.
Host-specific native tests may use PTYs and platform guards, but must remain
discoverable under this suite and must not make unrelated default test runs
depend on an interactive terminal. Shared Core semantics belong here even
when they are later exercised by the WASM host.

UIB1-v2 adds the first executable Core session-registry test. The session
registry is host-neutral and does not acquire or manipulate a terminal.
