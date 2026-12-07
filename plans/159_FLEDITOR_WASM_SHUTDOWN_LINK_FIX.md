# FLEditor WASM link fix (archive 707)

## Problem

The native `Makefile` included the shutdown coordinator and raw TCP/UDP runtime
implementations in `VM_SRC`, but `Makefile.wasm` did not. `flat_runtime.c` now
references those symbols unconditionally, so the WASM link failed with undefined
symbols for the coordinator and TCP/UDP close-all functions.

## Fix

Aligned the WASM `VM_SRC` list with the runtime sources required by
`flat_runtime.c`:
- `src/common/flat_shutdown_coordinator.c`
- `src/common/flat_runtime_tcp.c`
- `src/common/flat_runtime_udp.c`

No runtime semantics or shutdown ordering were changed.

## Validation

- Verified all three translation units exist in the source tree.
- Verified `Makefile.wasm` includes all three in `VM_SRC`.
- Verified `flat_runtime.c` references match exported function definitions.
- Emscripten is not installed in this environment, so an actual `fleditor-wasm`
  link could not be run here. Please run `make fleditor-wasm-optional` on the
  Termux Emscripten toolchain to confirm final linking.
