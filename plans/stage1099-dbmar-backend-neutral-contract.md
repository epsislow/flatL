# Stage 1099 – DBMAR backend-neutral contract

## Goal

Introduce a typed backend contract shared by the existing Native DBMAR runtime and the future WASM HTTP connector. This stage does not yet reroute `mod_dbmar.c` or enable `use native dbmar` in WASM.

## Implementation

- Added `include/flat_dbmar_backend.h` with `FlatDbmarBackend` and a complete `FlatDbmarBackendOps` table for the operations exposed by the current FlatL DBMAR wrappers.
- Added `src/lib/flat_dbmar_backend.c` with a strict contract validator. A backend is valid only when its state and every required operation are present.
- Added `src/lib/flat_dbmar_backend_native.c`, a thin adapter that maps the contract to the existing `flat_dbmar_*` Native Connector/C functions without changing their behavior.
- Added the neutral contract source to the WASM HTTP source set. The Native adapter is compiled only in Native DBMAR builds.

## Decisions retained

- Native remains Connector/C-backed and its current runtime API is unchanged.
- WASM remains HTTP/JSON-backed and must not compile or link Native Connector/C.
- One backend instance belongs to one VM; local connection and statement handles remain `uint32_t`.
- `FlatValue` and collection ownership stays with the FlatL runtime; backend implementations must respect the supplied pools.
- 64-bit counters use `unsigned long long` in the C contract; WASM JSON parsing must preserve decimal precision without passing through JavaScript `Number`.
- The module is not advertised as available in WASM until wrapper dispatch and all operations are connected.

## Validation

Compile the neutral contract and Native adapter as standalone C translation units with warnings as errors. Full Native DBMAR integration and Emscripten builds remain later validation gates.

## Next stage

Stage 1100 will route the existing `mod_dbmar.c` wrappers through `FlatDbmarBackendOps`, while retaining the current Native runtime initialization and error reporting. The WASM adapter will be connected after wrapper dispatch is stable.
