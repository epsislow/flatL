# FLEditor Virtual Network Settings

## Goal

Expose the browser-local `FlatVirtualNet` simulator as first-class FLEditor
Settings. Users must be able to disable the simulator, independently enable TCP
and UDP, and tune bounded resource limits without changing FlatL source code.

## User-facing controls

The Settings dialog has a dedicated **Networking** section with:

- Virtual network simulator enable/disable;
- TCP and UDP enable/disable independently;
- maximum endpoint slots per transport;
- UDP datagrams and queued bytes per endpoint;
- TCP queued bytes per peer and total queued bytes;
- maximum TCP listen backlog;
- ephemeral port range.

Preferences are stored in `localStorage` under
`flatl-fleditor-network-prefs`. Values are normalized and clamped to the
supported limits before persistence and before they are passed to WASM.

## Runtime application contract

`FleditorSettings.applyNetworkingToWasm()` calls the exported
`flat_wasm_virtual_net_configure()` before each program run. The WASM host
replaces the idle module-lifetime network using the selected configuration.
The runtime attaches only the enabled protocol adapters. When the simulator is
disabled, no virtual adapters are attached, so browser `sockets.tcp*` and
`sockets.udp*` operations fail through the existing unsupported-backend path.

Settings are applied before a run; they do not mutate a running network or
resize active queues. The native POSIX/Winsock backend is unaffected because
this configuration entry point exists only in the WASM host build.

## TCP backlog semantics

`FlatVirtualNetConfig.max_tcp_backlog` caps the backlog requested by a FlatL
listener. A zero config value selects the compatibility ceiling (1024), while
the API's existing zero-backlog default remains 16. FLEditor's default setting
is 16. This preserves existing native/core callers that explicitly request a
larger backlog unless they opt into a smaller configured cap.

## Validation

- `fleditor-theme-smoke` covers persistence, reset-to-default, bounds and port
  range normalization.
- `flvm#146` covers the configured TCP backlog cap in the transport core.
- Existing virtual UDP/TCP runtime and FlatL E2E cases remain regression gates.
- JavaScript syntax checks cover the Settings controller and run integration.
- A real Emscripten rebuild and browser Settings interaction must be confirmed
  on the user's Termux/browser environment; a native build alone does not
  validate the exported WASM configuration path.

## Boundary

This phase adds the FLEditor UI and configuration path. It does not add a
cross-tab network, external gateway, remote WebSocket tunnel, live metrics for
active endpoints, or changes to native TCP/UDP behavior.


## Live statistics implementation

The transport core exposes `flat_virtual_net_get_stats()` as a read-only snapshot.
The WASM host exports `flat_wasm_virtual_net_stats_json()`; the FLEditor Networking
section polls it once per second while visible and also provides a manual Refresh
button. Metrics include active UDP endpoints, queued datagrams/bytes, TCP listeners,
TCP peer handles, pending accepts, queued bytes and cumulative backpressure events.
Backpressure counters are reset with the module-lifetime virtual network.
