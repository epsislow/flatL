# Dynamic Pool Metadata Allocation

## Goal
Reduce the fixed VM initialization footprint without changing FlatL value semantics, slot ID limits, reference counting, copy-on-write, or public APIs.

## Implementation
- `FlatStringPool` now starts with no slot table and grows its slot metadata/free-list on demand, geometrically, up to `FLAT_POOL_MAX_SLOTS`.
- `FlatCollectionPool` now starts with no LIST/OBJECT metadata tables and grows the respective tables on demand, up to the existing list/object ceilings.
- LIST and OBJECT bodies are individually allocated. The dynamic directory may move during growth, but body addresses remain stable across directory expansion and nested COW operations.
- Allocator statistics include dynamically allocated pool metadata and per-slot body structures.
- Existing maximum live-slot limits and numeric IDs are unchanged.

## Validation
- Build: `make -j2`.
- Focused suites: `bin/run_tests list obj values mem -v -e`.
- Added `values[010]` to exercise string slot growth, nested object slot growth, and nested LIST slot growth.

## Follow-up
- Add direct allocator-failure injection coverage for each metadata-table growth path.
- Measure FLEditor `hello.fl` baseline / peak after the change on native and WASM builds.
- Consider shrinking metadata tables after sustained low-water usage only if measurements justify the complexity.
