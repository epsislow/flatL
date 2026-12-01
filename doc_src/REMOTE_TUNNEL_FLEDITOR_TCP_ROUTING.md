# FLEditor Remote Tunnel TCP runtime routing

FLEditor's local Virtual Network Simulator and its optional Remote Tunnel client
are independent transports. The runtime TCP socket API is transport-neutral:
programs continue to use `sockets.tcpConnect`, `sockets.tcpSend`,
`sockets.tcpShutdownWrite`, `sockets.tcpClose` and the normal `socket` events.

The runtime virtual TCP adapter now supports an optional external transport
provider. Its route callback chooses local VirtualNet, external transport, or
rejects the connection. When it chooses the external transport, the runtime
creates a connecting peer and returns its socket/source IDs immediately. The
normal `open` event is emitted only after the external provider confirms the
connection. This preserves the asynchronous nature of DNS and relay connection
setup without changing FlatL source code.

External receive providers must honor event queue backpressure. A return value
of `-2` means the frame was not consumed and must be retained for retry. Once a
FlatL receive event is consumed, the runtime invokes the provider's `resume`
callback so it can retry the same frame. Providers must preserve per-channel
FIFO order and must not silently drop or duplicate bytes.

The external peer API is an adapter contract, not yet the complete FLEditor
browser tunnel integration. The browser FLT1 client must still map runtime peer
IDs to channel IDs, send `TCP_OPEN` and `TCP_DATA`, deliver `TCP_OPENED` and
incoming `TCP_DATA`, and propagate close/half-close. Persisted Host/Port routing
rules and strict/fallback policy must be applied before choosing the transport.
UDP forwarding is separate. Disconnecting Remote Tunnel must not disable or
mutate the local simulator.


## Runtime integration (archive 522)

The FLEditor browser FLT1 client now dispatches authenticated application
messages into a per-program `FlatTunnelRuntimeTcpClient`. The per-run bridge
uses the persistent WebSocket client for outbound FLT1 frames and is detached
before the program runtime is destroyed. Relay channel IDs are closed when the
program ends, while the authenticated WebSocket session remains available for
subsequent runs.

Before each run, FLEditor copies its persisted TCP routing configuration into
bounded native route state: exact Host rules, inclusive port ranges, default
transport, local/remote availability and the selected open-time fallback.
The runtime checks this policy when each new TCP connection is created. The
local simulator can be disabled while Remote Tunnel TCP remains usable; in
that mode local routes are rejected unless a configured fallback selects an
available remote transport. Conversely, disabling or disconnecting Remote
Tunnel does not disable local TCP simulation.

A tunnel loss fails active remote peers and publishes socket error/close
events. A program stop closes its relay channels but does not disconnect the
module-lifetime WebSocket client. UDP routing remains separate and is not
implemented by this TCP integration stage.

The native bridge and settings synchronization tests pass. A full Emscripten
link and browser-to-real-relay test still require an Emscripten toolchain and a
live relay/destination; they are not claimed here.
