# FLEditor Monitoring Panel

## Goal

Provide one extensible, resizable Monitoring panel for all runtime observability. Do not add independent MQ, Network, Runtime, Tasks, or Memory panels.

## Layout and behavior

- Reuse the existing bottom FB Viewer panel container as the single Monitoring panel.
- Keep a persistent header with a runtime LED: green `Connected` while a FlatL program is running, `Stopped` otherwise.
- While running, show a horizontal section selector and the selected section below it.
- Initial sections: MQ, Network, Runtime, Tasks, Memory.
- When the program is stopped, show the existing FB Dump bytecode disassembly in this same panel, preserving its source-match navigation indicator.
- Keep the Terminal and Monitoring panels independently open and independently resizable.
- Run opens both Terminal and Monitoring; FbDump opens Monitoring when stopped.

## Telemetry boundaries

- Network reads the existing `flat_wasm_virtual_net_stats_json` snapshot and renders available TCP/UDP counters.
- HTTP and WebSocket are represented as protocol subsections but do not claim counters that the WASM bridge does not currently export.
- MQ documents the existing queue, consumer, retry, and DLQ statistics APIs. Aggregate queue enumeration is not yet exposed to the editor, so the UI must not fabricate runtime-wide values.
- Runtime, Tasks, and Memory remain explicit extension points until the runtime exports their snapshots.

## Implementation

Implemented the consolidated panel shell, runtime status LED, section navigation, stopped-state FB Dump reuse, Network TCP/UDP live snapshot, independent Terminal/Monitoring layout state, resize handling, docs, and smoke coverage.

## Memory telemetry core update

The first Memory Telemetry Core implementation is documented in `plans/136_MEMORY_TELEMETRY_CORE.md`. The WASM bridge now exports `flat_wasm_memory_stats_json()` with exact counters for FlatL string-pool and LIST/OBJECT backing storage. Its scope is explicitly `value_storage_only`; it is not total WASM heap usage. The Memory UI remains an extension point until the separate dashboard stage renders these counters and their scope.
