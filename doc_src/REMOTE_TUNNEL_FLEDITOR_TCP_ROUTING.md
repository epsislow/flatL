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
