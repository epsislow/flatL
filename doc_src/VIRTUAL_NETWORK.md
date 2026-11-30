# Virtual Network (WASM simulator)

## Purpose

FlatL's browser/WASM runtime cannot open arbitrary operating-system TCP or UDP
sockets. The virtual network provides an in-memory simulator so programs can
use the existing `sockets.tcp*` and `sockets.udp*` API without installing a
local service or connecting to an external gateway.

The simulator is not external network access. It routes only between virtual
endpoints attached to the same `FlatVirtualNet` instance. Browser tabs and
separate browsers do not share that memory automatically.

## UDP core primitive

`include/flat_virtual_net.h` and `src/net/flat_virtual_net.c` provide a
transport-only UDP routing core:

- logical host/port endpoints and private monotonic socket IDs;
- exact host routing and wildcard destination binds (`*` / `0.0.0.0`);
- configurable ephemeral port allocation (default 49152–65535);
- one queued item per datagram, including zero-length datagrams;
- FIFO receive order and remote endpoint metadata;
- per-endpoint datagram-count and byte-budget limits;
- explicit `BACKPRESSURE`, `NO_ROUTE`, bind-conflict and capacity results;
- truncation consumes/discards the whole datagram and reports its original size.

Host names are logical labels. The core performs no DNS, socket syscalls,
WebSocket communication or FlatL event publication. It is owned by one
serialized event loop; callers provide synchronization if they later choose a
multi-threaded ownership model.

## Runtime integration status

`include/flat_runtime_virtual_udp.h` and
`src/common/flat_runtime_virtual_udp.c` provide a runtime-owned adapter attached
through `flat_runtime_virtual_udp_attach(runtime, network)`. The network remains
externally owned and must outlive every attached runtime. Separate runtimes can
share the same network object. Attach the network before starting tasks or
running VMs on that runtime; the virtual network is currently single-event-loop
owned and is not a cross-thread transport.

The runtime allocates source IDs and publishes the established
`socket/receive` payload (`transport`, `data`, `remoteAddress`, `remotePort`,
`localAddress`, `localPort`). The `FlatTaskNativeBridge` UDP callbacks now select
the virtual adapter when attached. Native builds without an attached virtual
network continue to use the existing OS UDP implementation; the native UDP
transport implementation itself is unchanged.

After a receive event is consumed with `flat_runtime_event_next()`, the runtime
automatically resumes delivery from the virtual endpoint. The adapter uses
peek/consume, so a full event queue does not lose the next datagram. `flvm#144`
verifies two runtimes exchanging normal and empty datagrams, then fills the
256-entry subscription queue and checks automatic delivery resumption while
draining it.

FLEditor's `flat_runtime_run_scheduled()` now attaches a module-lifetime
in-memory virtual network automatically under `FLAT_WASM_BUILD`. Each one-shot
runtime owns its adapter and closes its endpoints during teardown; the shared
network object survives between runs in the loaded WASM module. This makes the
local simulator the default for FLEditor's existing one-shot runner without a
separate gateway or application-level setup.

The complete source snapshot used for archive 479 includes the project's
actual `Makefile.wasm`. Its `VM_SRC` explicitly includes
`src/common/flat_runtime_virtual_udp.c` and `src/net/flat_virtual_net.c`, while
keeping native POSIX/Winsock TCP/UDP transport sources out of the browser
build. Both virtual sources remain included with either `http=0` or `http=1`.
The source graph and strict `-DFLAT_WASM_BUILD` compile checks passed in the
archive workspace. The user subsequently confirmed that the complete Termux
`rebuild` including the WASM build succeeded and that all 145 then-registered
`flvm` tests passed. This is the first confirmed real Emscripten build for the
virtual UDP integration.



## FlatL-level request/reply example — archive 477

`docs/fleditor_site/examples/virtual_udp_request_reply.fl` is included in the
FLEditor starter examples manifest. It uses only the existing FlatL APIs:
`sockets.udpBind`, `sockets.udpSource`, `sockets.udpSendTo`,
`task.spawnFor`, and `channel`. A server-side receive handler replies with the
application payload `pong:ping`; the client validates that exact response.
There is no protocol-specific ACK behavior. In FLEditor WASM the one-shot
runtime attaches the in-memory virtual network automatically. This example
requires the virtual backend; it is not intended to resolve its logical host
names through a native OS UDP network.

`flvm#145` compiles this same FlatL program with `flc`, attaches a virtual
network to a runtime, executes the bytecode through the cooperative scheduler,
and checks the successful request/reply output.


## Virtual TCP transport core — archive 480

`FlatVirtualNet` now also contains a transport-only TCP model. It uses the same
shared network object as UDP, but TCP listener/peer handles and port namespace
are protocol-specific. The current core exposes:

- `flat_virtual_net_tcp_listen()` with fixed or ephemeral ports and bounded
  pending-accept backlog;
- `flat_virtual_net_tcp_connect()` and `flat_virtual_net_tcp_accept()` to
  create a paired client/server peer inside the virtual network;
- `flat_virtual_net_tcp_send()` with ordered byte-stream delivery and
  all-or-nothing bounded backpressure;
- `flat_virtual_net_tcp_peek()` / `flat_virtual_net_tcp_consume()` so a future
  runtime adapter can preserve stream bytes when its event queue is full;
- `flat_virtual_net_tcp_shutdown_write()` for independent write-half closure;
- `flat_virtual_net_tcp_close()` for abortive close, and listener stop semantics
  that reject new connects and close pending peers while preserving accepted
  connections;
- readiness callbacks for pending accepts and peer data/EOF/close conditions.

Each peer has a configurable maximum inbound byte queue (default 1 MiB), and
the network has a configurable aggregate queued-byte budget (default 16 MiB).
Storage is allocated lazily and grows only as bytes arrive, rather than
reserving the full queue for every idle peer. A receive reads any available
prefix of the byte stream; it never implies application message framing. After
a half-close, queued bytes are read before EOF is reported. An abortive close
discards unread remote bytes and reports CLOSED. The network remains
single-event-loop owned; callbacks run synchronously and must not call FlatL VM
handlers directly.

`flvm#146` validates listener/connect/accept, late readiness registration,
byte-exact ordered delivery, partial reads, per-peer and aggregate all-or-nothing
send backpressure, ring-buffer wraparound, independent half-close,
reverse-direction traffic after half-close, abortive close, listener backlog and
pending-connect cleanup on listener stop.

This is the transport core only. It is not yet connected to
`FlatRuntimeVirtualTcp`, the existing `sockets.tcp*` task bridge, or the FLEditor
WASM runtime. That is the next integration phase; the native TCP implementation
remains unchanged.


## Virtual TCP runtime adapter — archive 481

`FlatRuntimeVirtualTcp` connects the in-memory TCP core to the existing FlatL
`sockets.tcp*` task bridge. Attach an externally owned `FlatVirtualNet` with
`flat_runtime_virtual_tcp_attach(runtime, network)`. The network may be shared
by multiple runtimes and must outlive all attached adapters.

The adapter allocates source IDs through the owning runtime and publishes the
standard socket events: listener `connection`, peer `open`, stream `receive`,
`error` and `close`. A receive payload has `transport: "tcp"`, `data` and `eof`;
TCP remains a byte stream, so one event is only an available byte prefix and
does not imply message framing. Connection metadata includes listener ID, peer
socket/source IDs, and local/remote address and port.

Receive delivery uses `tcp_peek` / publish / `tcp_consume`. If an event
subscription with WAIT policy is full, the adapter pauses without consuming
bytes. `flat_runtime_event_next()` resumes the peer after a receive event is
consumed. Fatal publication errors close the affected peer rather than silently
dropping bytes. `tcp_send` maps full virtual stream queues to the same nonblocking
backpressure result as the native bridge: `0` accepted, `1` backpressure, `-1`
error.

FLEditor's one-shot WASM runner attaches both virtual UDP and TCP adapters to
the same module-lifetime in-memory network. The TCP adapter source is included
in `Makefile.wasm`; a new Termux Emscripten rebuild and browser TCP E2E are still
required before claiming the TCP WASM path validated. Native POSIX/Winsock TCP
remains unchanged when no virtual network is attached. `flvm#147` validates
two-runtime connection events, byte-exact stream delivery, event-queue
backpressure recovery, bidirectional traffic after one-sided shutdown, EOF and
teardown.


## FlatL TCP echo and half-close — archive 482

`docs/fleditor_site/examples/virtual_tcp_echo_half_close.fl` is a runnable
FLEditor example using the same `sockets.tcp*` API as native programs. It binds
a logical listener, registers a `socket/connection` handler, connects a client,
and installs receive subscriptions for both peers. The client sends two writes
(`FlatL virtual ` and `TCP echo`) and then calls `sockets.tcpShutdownWrite()`.
The server accumulates no message framing: it echoes each received byte chunk
as it arrives, waits for the client's EOF event, then shuts down its own write
side. The client accumulates received chunks and validates the complete echo
when EOF arrives.

This demonstrates that TCP receive events are stream chunks, not application
messages: the example concatenates all chunks before comparing the response.
The server can still send its response after the client's write-half shutdown.
No OS socket, DNS, gateway, or external service is involved; both logical
endpoints run on the same in-memory network attached by FLEditor's WASM host.

`flvm#148` compiles this exact FlatL source with `flc`, attaches a virtual
network to a `FlatRuntime`, and drives it with the cooperative scheduler. It
checks the echo bytes, two client writes, and EOF in both directions. The
existing native TCP backend remains unchanged and is selected when no virtual
network is attached.

## TCP multi-client and listener lifecycle hardening — archive 483

`flvm#149` extends the core checks beyond a single client. It opens 24 client
connections against one listener before accepting them, then verifies each
client/server pair has an isolated byte stream, including embedded NUL bytes,
and that interleaved writes and replies never cross between peers. Closing one
client must not affect any other accepted connection. Stopping the listener
must reject future connects while leaving already accepted peers usable.

The lifecycle test also performs 100 listen/stop cycles with a deliberately
small endpoint capacity. This exposed and fixes a listener-handle leak: stopped
listener objects are now unlinked and freed, and their active-handle capacity
is returned immediately. To preserve useful state queries without retaining
unbounded tombstone objects, the network remembers only the most recent 64
stopped listener IDs. For those IDs, `listener_state()` reports stopped,
`pending_accepts()` reports zero, and `accept()` reports EMPTY; older IDs become
unknown. This history is diagnostic only and does not reserve listener capacity.

Validation: `flvm#149` and `flvm[15,141-149]` pass. The direct TCP core harness
also passes AddressSanitizer, UndefinedBehaviorSanitizer and leak detection.


## FLEditor Networking Settings — archive 484

FLEditor now has a dedicated **Networking** section in its Settings dialog.
Preferences persist under `flatl-fleditor-network-prefs` and include simulator
enabled/disabled, independent TCP and UDP switches, maximum endpoints per transport,
UDP datagram-count and byte limits per endpoint, TCP byte limits per peer and
for the whole network, maximum listen backlog, and ephemeral port range.

The settings controller normalizes numeric values to the limits accepted by
`flat_virtual_net_create()`. Before each Run, FLEditor calls the exported
`flat_wasm_virtual_net_configure()` function. The WASM runtime recreates the
idle module-lifetime network using the selected configuration and attaches
only enabled protocol adapters. Changes are deliberately applied at the next
Run boundary; active runtime queues and connections are never resized in place.
When the simulator is disabled, no virtual socket adapters are attached and
WASM socket calls follow the existing unsupported-backend error path. This
setting does not alter native POSIX/Winsock builds.

`FlatVirtualNetConfig.max_tcp_backlog` caps listener backlog values. Its zero
value preserves the existing API compatibility ceiling (1024); FLEditor
defaults to 16. The API's existing zero-backlog default remains 16.

`fleditor-theme-smoke` now checks preference persistence, bounds, and reset.
`flvm#146` checks the configured backlog cap. This archive's Emscripten build
and interactive browser settings behavior still require confirmation on the
user's Termux/browser environment. Live active-endpoint counters and the
optional remote tunnel are not part of this phase.


## Runtime statistics and FLEditor status

`flat_virtual_net_get_stats()` returns a point-in-time snapshot containing active
UDP endpoints, queued UDP datagrams/bytes, active TCP listeners and peer handles,
pending accepts, queued TCP bytes, configured resource limits, and cumulative
UDP/TCP backpressure counts. The snapshot is read-only and does not drain queues
or invoke transport callbacks. Backpressure counters reset when the virtual
network is recreated.

FLEditor exposes this snapshot in Settings → Networking. The live panel refreshes
while that section is open and the WASM module is available. Peer handles count
both sides of a virtual TCP connection; they are not deduplicated into logical
connection pairs. Queue-byte totals describe payload bytes currently buffered,
not allocator capacity or total browser memory use.
