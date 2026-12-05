# Memory Telemetry Core

## Scope

Expose exact allocation telemetry for FlatL value storage without presenting it as total process or WASM heap usage. The first implementation instruments:

- `FlatStringPool`: pool owner storage and owned string payload buffers, including append/reallocation and release.
- `FlatCollectionPool`: pool owner storage and dynamically grown LIST/OBJECT backing arrays, including reallocation and destruction.

The telemetry is shared across the VMs created by one scheduled run, including child tasks. It is reset at the start of each FLEditor run and remains readable after teardown as the last-run peak/cumulative snapshot.

## Counters

`flat_wasm_memory_stats_json()` exports:

- `currentBytes`, `peakBytes`
- `totalAllocatedBytes`, `totalFreedBytes`
- `activeAllocations`, `peakAllocations`
- `allocationCount`, `freeCount`, `allocationFailures`
- `stringBytes`, `collectionBytes`
- `scope: "value_storage_only"`

The current value returns to zero after a fully cleaned-up run. Peak and cumulative counters remain available until the next run begins.

## Explicit exclusions

This is not a measurement of the complete WASM linear-memory heap. VM scratch arrays, task/runtime structs, native module buffers, network buffers, browser allocations, allocator metadata, and other unrelated libc allocations are not included yet. The UI must label this scope clearly and must not call `currentBytes` total runtime heap usage. Additional allocator domains can be instrumented independently in later stages.

## Validation

- Unit coverage verifies string allocations, append growth, release, collection backing arrays, allocation failures, and balanced teardown.
- Runtime integration coverage passes the shared stats sink through `FlatVmOptions` and the cooperative scheduler, then verifies child/runtime teardown leaves zero current tracked bytes.
- FLEditor WASM export is added to the explicit Emscripten export list. Rebuild still requires an environment with `emcc`.
