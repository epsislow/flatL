# Raw TCP/UDP socket transports

**Status:** 80.1 contract defined; 80.2 TCP foundation implemented; 80.3 TCP server/client integration implemented through async DNS, common connect deadlines, bounded multi-address fallback, 16-client concurrency, resolver saturation, queued and active-job cancellation, and resolver teardown; 80.4.1 UDP low-level nonblocking foundation implemented; 80.4.2 runtime/native/event integration implemented; outbound queues, async DNS, request/reply examples, send-error handling, close-race coverage, socket/resolver stress and deterministic queued-send, resolver-job, pending-receive and receive/error event allocation-fault recovery implemented through 80.4.14; Windows/Winsock validation and full-suite validation remain  
**Scope:** general native sockets that are not WebSocket

## Current state

The FlatL `sockets` native module currently exposes WebSocket client/server
operations. The native implementation is in `src/lib/mod_sockets.c`, with
declarations in `include/flat_sockets_native.h`. It does not currently expose
raw TCP stream or UDP datagram operations.

The project already has reusable infrastructure:
- `FlatIoReactor` for portable readiness notification (`poll`/`WSAPoll`);
- `FlatIoService` for runtime-owned I/O callbacks;
- runtime numeric socket event sources using the shared `sourceKind='socket'`;
- bounded runtime event delivery and task subscription through `task.spawnFor`;
- runtime teardown that stops and joins the I/O service before destroying
  transport-owned registries.

These are foundations, not proof that raw TCP/UDP semantics already exist.

## Design principles

1. **Keep transport semantics distinct.** TCP is an ordered byte stream with
   partial reads/writes and no message boundaries. UDP is a datagram transport
   that preserves datagram boundaries and may lose, duplicate, or reorder
   packets. Neither should inherit WebSocket frames, UTF-8 validation, ping,
   pong, or close-frame behavior.
2. **Use numeric handles.** Expose stable runtime-owned numeric IDs to FlatL;
   never expose native descriptors or pointers.
3. **Use bounded queues.** Define per-socket and runtime-wide limits for queued
   bytes, queued datagrams, and pending events. Backpressure must be explicit
   and retryable.
4. **Do not execute FlatL code on the I/O thread.** The I/O service performs
   nonblocking transport work and publishes events. The scheduler runs handlers.
5. **Make lifecycle explicit.** Define connect/listen/accept, read/write,
   half-close, close, cancellation, peer disconnect, error and runtime teardown.
6. **Keep host capabilities explicit.** Native POSIX and Windows support are
   separate from browser WASM. Browser WASM cannot open arbitrary TCP/UDP
   sockets; do not imply otherwise.
7. **Preserve the event-source contract.** Use numeric source IDs and
   `sourceKind='socket'`; event payloads must identify the transport and
   operation without conflating TCP chunks and UDP datagrams.

## 80.1 — API and lifecycle contract

This section is a design contract, not an implementation claim. The names below
are the proposed FlatL surface; they are not available in archive 423.

### Shared rules

- TCP and UDP handles are positive NUMBER values allocated by the runtime.
  They are opaque IDs, not file descriptors and not pointers.
- Handles are runtime-scoped. A handle from one `FlatRuntime` cannot be used
  in another runtime.
- A socket handle owns its native descriptor, buffers, event source, and
  transport state. A listener owns its listening descriptor and accepted-peer
  registry, but each accepted peer receives its own socket handle and source.
- Native socket calls are valid only from runtime-owned task VMs, matching the
  existing `sockets` module boundary.
- Network I/O is nonblocking after registration. No FlatL handler executes on
  the I/O service thread.
- All inbound and outbound storage is bounded. A queue-full result is normal
  backpressure, not a panic. Invalid handles, invalid arguments, and terminal
  transport failures remain errors.
- `task.spawnFor()` subscriptions use `sourceKind='socket'`. Event payloads
  include a `transport` field (`'tcp'` or `'udp'`) so a shared source namespace
  does not erase transport identity.

### TCP client API

Proposed functions:

| Function | Contract |
|---|---|
| `sockets.tcpSupported()` | Returns whether the current host/runtime provides raw TCP. |
| `sockets.tcpConnect(host, port, timeoutMs?)` | Allocates and returns a socket ID immediately. Connection proceeds asynchronously; `open` or `error` is published later. The optional timeout covers DNS plus TCP handshake; default 10,000 ms, maximum 300,000 ms. |
| `sockets.tcpSend(socketId, data)` | Queues the exact bytes in `data` in order. Returns `true` when accepted, `false` on bounded-queue backpressure. Does not wait for remote receipt. |
| `sockets.tcpShutdownWrite(socketId)` | Requests an orderly write-half shutdown after already queued bytes flush. Further sends are rejected. Reads may continue. |
| `sockets.tcpClose(socketId)` | Force-closes the connection and releases queued data. It does not promise to flush pending writes. |
| `sockets.tcpState(socketId)` | Returns `connecting`, `open`, `read_eof`, `write_closing`, `closing`, `closed`, `failed`, or `unknown`. |

`tcpConnect()` must not block a scheduler worker while waiting for DNS or the
TCP handshake. DNS resolution must therefore run outside the calling VM and
outside the I/O service callback thread. The initial design uses a bounded
runtime-owned resolver work queue; resolver workers return results to the
runtime, and the I/O service remains available to unrelated sockets. Queue
saturation is a normal connect failure. Resolution must be covered by the
connect timeout/cancellation lifecycle. The initial implementation supports
hostname resolution and IPv4/IPv6 addresses, subject to the host's resolver
capabilities.

### TCP server API

| Function | Contract |
|---|---|
| `sockets.tcpListen(host, port, backlog?)` | Starts a nonblocking listener and returns a listener ID. Port `0` requests an ephemeral port. |
| `sockets.tcpSource(listenerId)` | Returns the stable event source ID for incoming accepted connections. |
| `sockets.tcpBoundPort(listenerId)` | Returns the actual bound port, including when port `0` was requested. |
| `sockets.tcpStop(listenerId)` | Stops accepting new connections. It does not implicitly close already accepted peers. |
| `sockets.tcpListenerState(listenerId)` | Returns `listening`, `closing`, `closed`, or `unknown`. |

The I/O service accepts connections and creates one runtime-owned socket handle
per peer. A `connection` event on the listener source carries an object with
`transport`, `listenerId`, `socketId`, `sourceId`, `remoteAddress`,
`remotePort`, `localAddress`, and `localPort`. The peer's own source publishes
its subsequent data and lifecycle events. Stopping a listener leaves accepted
peers alive, matching the existing WebSocket server shutdown boundary.

### TCP stream semantics

- `open` payload: `{transport:'tcp', socketId, localAddress, localPort,
  remoteAddress, remotePort}`.
- `receive` payload: `{transport:'tcp', data, eof:false}` for a non-empty
  stream chunk, or `{transport:'tcp', eof:true}` for read-side EOF.
- `error` payload: `{transport:'tcp', operation, category, message}`.
- `close` payload: `{transport:'tcp', reason}`.
- A `receive` event carries one arbitrary non-empty byte chunk read from the
  stream. Chunk boundaries have no application meaning and are not stable
  across operating systems, packetization, or callback timing.
- One application write may produce multiple receive events; several writes
  may be coalesced into one receive event. Applications must implement their
  own framing (length prefix, delimiter, fixed-size records, etc.).
- `tcpSend()` preserves byte order across accepted calls. A `true` result means
  the bytes were copied into the bounded local output queue, not that the peer
  received or processed them.
- Partial OS writes are handled internally by the transport. The queued suffix
  remains pending until written or the connection is closed.
- A remote FIN is a read-side EOF, not automatically a full-duplex close. The
  runtime publishes a `receive` event with `{transport:'tcp', eof:true}` after
  all preceding data chunks. The local write side may remain usable until the
  application calls `tcpShutdownWrite()` or `tcpClose()`, or a terminal error
  occurs.
- `close` means the runtime has completed local connection teardown. It is
  distinct from read-side EOF. `error` carries a stable error category and a
  diagnostic message; platform-specific error numbers are optional metadata.
- `tcpShutdownWrite()` queues a FIN after all bytes already accepted by
  `tcpSend()`. It is idempotent only if the API contract later explicitly says
  so; otherwise repeated or invalid-state calls return a native error.

### UDP API

Proposed functions:

| Function | Contract |
|---|---|
| `sockets.udpSupported()` | Returns whether the current host/runtime provides raw UDP. |
| `sockets.udpBind(host, port, maxDatagramBytes?)` | Binds a datagram socket and returns its socket ID. Port `0` requests an ephemeral port. |
| `sockets.udpBoundPort(socketId)` | Returns the actual bound port. |
| `sockets.udpSendTo(socketId, host, port, data)` | Queues/sends one datagram to the destination. Returns `true` when accepted, `false` on bounded-queue backpressure. |
| `sockets.udpClose(socketId)` | Closes the datagram socket and releases queued data. |
| `sockets.udpState(socketId)` | Returns `bound`, `closing`, `closed`, `failed`, or `unknown`. |

Each UDP `receive` event represents exactly one datagram and carries
`{transport:'udp', data, remoteAddress, remotePort, localAddress, localPort}`.
UDP `error` payloads use `{transport:'udp', operation, category, message}`;
`close` payloads use `{transport:'udp', reason}`.
Datagrams are never concatenated or split into multiple application events.
The configured maximum datagram size is enforced before publication. A
truncated datagram is never silently presented as complete: the transport
reports a distinct truncation/error condition and drops that datagram.

UDP send success means local acceptance by the socket API/queue only. It does
not imply delivery, ordering, uniqueness, or remote processing. Reliability,
retransmission, acknowledgements, and deduplication remain application-level
protocol concerns.

### Data representation

- `data` is a binary-safe FlatL STRING. Its stored byte length is sent exactly,
  including embedded zero bytes; no additional UTF-8 encoding or validation is
  performed by the raw transport.
- Receive payloads expose binary-safe STRING values, consistent with the
  existing FlatL byte-buffer APIs. Applications that expect text must decode/
  validate the byte sequence explicitly.
- TCP receive chunks and UDP datagrams are copied into runtime-owned event
  payloads before the I/O callback releases its temporary storage.
- Payload size and aggregate event memory are bounded. The exact defaults and
  configurable limits are to be fixed in 80.2/80.3 after reviewing the runtime
  event broker's existing limits and memory accounting.

### Backpressure and event delivery

- TCP outbound queue limits are per connection and runtime-wide. A `false`
  return from `tcpSend()` means no bytes from that call were accepted; retrying
  the same payload after capacity becomes available is safe.
- UDP outbound queue limits are per socket and runtime-wide. A `false` return
  means the datagram was not accepted; retrying does not duplicate a queued
  datagram.
- Inbound data must not be read indefinitely when event delivery is blocked.
  The transport retains bounded pending data and disables READ readiness when
  its inbound budget is exhausted, then re-enables it when the event queue
  drains. The existing event broker retains pre-subscription socket `receive`
  and listener `connection` events in its bounded replay queue; transport
  adapters must retry `-2` publication results and handle `-3` overflow. If a hard limit is reached despite this flow control, the socket
  reports an explicit overflow error and is closed rather than silently
  dropping TCP stream bytes.
- UDP cannot apply sender-side backpressure to remote peers. If its bounded
  receive budget is exhausted, the socket reports overflow/drop accounting;
  it must not misrepresent missing datagrams as a continuous stream.
- A future `drain`/writable notification may be added if retry loops using
  `task.sleep()` prove insufficient. It is not part of the first API contract.

### DNS, timeout, errors and cancellation

- Host arguments accept IPv4 literals, IPv6 literals, and DNS hostnames.
  Address family selection is automatic; an explicit family selector is not
  part of the first API.
- TCP connect timeout covers name resolution and connection establishment.
  Cancellation/close during resolution or connect prevents a late completion
  from publishing `open` for a closed handle.
- UDP destination resolution must use the same bounded resolver work queue; it
  must not block a VM or the I/O callback. Resolved destinations may be cached
  only within the owning runtime/socket lifecycle.
- Error payloads expose stable categories such as `resolve`, `timeout`,
  `refused`, `reset`, `unreachable`, `overflow`, `truncated`, and `io`, plus a
  human-readable message. Native OS error codes are diagnostic metadata, not
  portable program logic.
- Runtime destruction first stops/joins the I/O service, then closes and frees
  raw transport registries, descriptors, queues, and event-source mappings.
  Destruction is forceful and does not promise to flush queued application data.

### Registry decision

Use a **separate raw-socket registry** initially, with a shared runtime handle
allocator/source contract only if an audit shows it can be introduced without
coupling WebSocket peer/listener lifecycle to raw TCP/UDP. Do not merge raw TCP
or UDP records into the WebSocket registry: WebSocket peers have frame state,
HTTP upgrade state, close-frame semantics, and different queue accounting.

### Platform capability boundary

- Native POSIX: TCP/UDP supported through nonblocking sockets and the existing
  reactor backend.
- Native Windows: TCP/UDP supported through Winsock and the existing
  `WSAPoll` reactor backend; startup/cleanup ownership must be explicit.
- Browser WASM: arbitrary TCP/UDP sockets are unsupported by browser security
  boundaries. `tcpSupported()` and `udpSupported()` return `false`; calls fail
  with stable capability errors. A future host-provided bridge is a separate
  capability, not a claim of browser raw-socket support.

## Proposed implementation phases

### 80.1 — API and lifecycle contract
- [x] Specify TCP client connect and TCP server listen/accept.
- [x] Specify stream read semantics, including partial reads, EOF and half-close.
- [x] Specify queued writes, partial writes, ordering and backpressure.
- [x] Specify UDP bind, send-to and receive-from with datagram boundaries.
- [x] Specify address representation, DNS resolution, timeout and error reporting.
- [x] Specify handle ownership, cancellation and runtime destruction.
- [x] Decide to keep raw TCP/UDP registry separate from WebSocket registry initially.

### 80.2 — TCP transport foundation
- [x] Add portable nonblocking TCP socket creation for IPv4/IPv6 address families.
- [x] Add numeric-address parsing, nonblocking connect, listen and accept primitives.
- [x] Add byte-oriented read/write results, partial-write retry contract, EOF and write-half shutdown.
- [x] Add a bounded all-or-nothing ring buffer for stream input/output accounting.
- [x] Add `flvm#107` loopback coverage for client/server lifecycle, binary-safe bytes, half-close and ring-buffer capacity/wraparound.
- [ ] Add fault-path tests for refused connections, invalid descriptors, and listener/accept failures.
- [ ] Add asynchronous DNS resolver queue and connect timeout/cancellation integration in 80.3; synchronous DNS is intentionally absent from this low-level layer.
- [ ] Validate the Windows Winsock implementation on a Windows runner.

**80.2 implementation boundary:** the new C primitives are not yet linked into the VM/runtime and do not expose FlatL natives or runtime-owned handles. Runtime ownership, event-source integration, bounded runtime-wide accounting, and DNS worker integration remain in 80.3.

### 80.3 — Runtime integration
- [x] Add a lazily created runtime-owned raw TCP listener/peer registry, separate from WebSocket and independent of the optional HTTP module.
- [x] Register TCP listeners and accepted peers with a dedicated `FlatIoService`.
- [x] Allocate listener/peer event source IDs through the runtime-wide socket source allocator.
- [x] Publish listener `connection` and peer `open`, `receive`, `close`, and overflow `error` events through `sourceKind='socket'`.
- [x] Add bounded per-peer (1 MiB) and runtime-wide (16 MiB) outbound byte queues; `tcpSend` reports backpressure without accepting rejected bytes.
- [x] Flush partial writes and honor write-half shutdown after queued bytes drain.
- [x] Stop/join the TCP I/O service and release listener/peer resources during runtime teardown.
- [x] Add `flvm#108` for listener events/address metadata, binary receive, per-peer backpressure, queued reply, EOF, close and teardown of a still-open peer.
- [x] On `WAIT` publication backpressure, retain one bounded TCP receive chunk per peer, disable READ readiness, retry when a subscriber consumes an event, then re-enable READ; `ERROR` remains a hard overflow that closes the peer.
- [x] Add nonblocking runtime-owned TCP client connect for numeric IPv4/IPv6 addresses, peer event sources, open/error/close lifecycle and cancellation through `tcpClose`.
- [x] Expose TCP client and server operations as FlatL `sockets.tcp*` natives (`tcpConnect`, `tcpPeerSource`, `tcpListen`, `tcpSource`, `tcpBoundPort`, `tcpStop`, `tcpSend`, `tcpShutdownWrite`, `tcpClose`, and state inspection), independent of optional HTTP/WebSocket build flags.
- [x] Test listener/source/ephemeral-port lifecycle through a FlatL VM (`flvm#109`).
- [x] Test a real binary-safe TCP echo through `task.spawnFor` connection/receive handlers (`flvm#110`).
- [x] Test asynchronous `localhost` resolution against an IPv4 loopback listener, binary delivery, address fallback and deadline ordering (`flvm#112`).
- [x] Stress two resolver workers with 16 concurrent hostname clients; verify distinct peer/source IDs and bidirectional binary event delivery (`flvm#113`).
- [x] Deterministically saturate all 32 waiting DNS queue slots, verify the 33rd connect is rejected with cleared output IDs, then release workers and verify all admitted jobs terminate with one error/close pair (`flvm#114`).
- [x] Cancel a hostname connect while its job is still queued; verify it publishes exactly one close and no late error/duplicate close after workers resume (`flvm#115`).
- [x] Destroy a runtime with resolver workers paused and queued hostname jobs; verify teardown wakes and joins workers and releases queued jobs/peers (`flvm#115`).
- [x] Add inbound publication pause/retry and binary-safe regression coverage in `flvm#108`.
- [x] Add a runtime-owned bounded asynchronous DNS resolver queue (2 workers, 32 queued jobs), hostname support, logical `tcpClose()` cancellation and teardown joins.
- [x] Add connect timeout/deadline handling across DNS and TCP handshake.
- [x] Retry across multiple resolved addresses after asynchronous connect failure, preserving the common deadline.
- [x] Add a 16-client concurrent hostname-connect and bidirectional event-isolation test.
- [ ] Add active-`getaddrinfo()` cancellation/teardown race coverage, broader transport fault injection, and Windows runtime validation.

### 80.4 — UDP transport

#### 80.4.1 — Native nonblocking transport foundation
- [x] Add portable nonblocking IPv4/IPv6 UDP bind and bound-address lookup.
- [x] Add atomic one-datagram send-to and receive-from primitives.
- [x] Preserve datagram boundaries, empty datagrams and sender address metadata.
- [x] Report receive truncation distinctly; never expose a partial datagram as complete.
- [x] Add `flvm#120` loopback coverage for multiple senders, binary payloads, packet boundaries, empty datagrams, truncation and optional IPv6 loopback.
- [ ] Validate Winsock behavior on a Windows runner and validate on Termux.

#### 80.4.2 — Runtime and FlatL integration
- [x] Add a runtime-owned UDP registry with numeric socket IDs and a dedicated I/O service.
- [x] Add bounded per-socket and runtime-wide outbound datagram queues; queue-full rejects the entire datagram.
- [x] Publish exactly one `receive` event per complete datagram, including sender/local address metadata.
- [x] Define and implement oversize/truncation reporting without publishing partial payloads.
- [x] Expose `udpBind`, `udpSource`, `udpBoundPort`, `udpSendTo`, `udpClose`, and `udpState` FlatL natives.
- [x] Add runtime tests for event backpressure, deterministic outbound queue saturation, FIFO drain, close and runtime teardown.
  - [x] Add concurrent-sender stress, independent socket queue isolation and close-with-pending lifecycle coverage (`flvm#122`).
  - [x] Add deterministic immediate and queued hard-send-error injection; publish `socket/error` and verify one socket failure does not block another socket.
  - [x] `flvm#121` covers binary-safe receive events, one pending datagram under WAIT backpressure, resume after consumption, deterministic outbound queue saturation, FIFO drain, close and runtime teardown. Concurrent senders and broader send-error cases remain.

### 80.5 — Cross-platform and documentation
- [ ] Validate POSIX and Windows implementations independently.
- [x] Keep arbitrary TCP operations unavailable in browser WASM and compile out native-only runtime bridge callbacks/lifecycle references so the WASM target links without native TCP transport symbols.
- [ ] Document any future supported host bridge.
- [x] Add runnable FlatL examples for TCP echo/client-server and UDP request/reply; `flvm#124` compiles the UDP pair and `flvm#125` runs it through a POSIX native runtime supervisor.

## Non-goals for the first raw-socket increment

- TLS and certificate management.
- Reliable delivery or application-level acknowledgements over UDP.
- Multicast/broadcast unless a later requirement justifies them.
- Exposing arbitrary OS socket options before the core lifecycle is stable.

## Acceptance criteria

- TCP stream data is never presented as implicit message-framed data.
- UDP datagram boundaries and sender addresses are preserved.
- Every queue is bounded and backpressure is observable.
- A failed or closed socket does not prevent unrelated sockets from progressing.
- Runtime destruction joins I/O callbacks before freeing socket registries.
- Automated tests use the repository `bin/run_tests` framework.


### Archive 428 — browser WASM TCP link guard
- [x] Compile out native-only TCP runtime task-bridge callbacks, callback assignments and runtime registry destruction under `FLAT_WASM_BUILD`.
- [x] Leave optional TCP bridge callbacks unset in WASM so native `sockets.tcp*` calls fail through the existing unsupported-runtime path.
- [x] Move the native-only TCP registry local variable into the non-WASM branch to remove the Emscripten unused-variable warning.
- [x] Verify a `FLAT_WASM_BUILD` compile of `flat_runtime.c` has no unresolved `flat_runtime_tcp_*` symbols.

**Archive 428 boundary:** this fixes the WASM link dependency without adding arbitrary TCP capability to browsers. A complete `make fleditor-wasm` run still needs validation in an environment with `emcc`; the current environment has no Emscripten compiler installed.


### Archive 432 — TCP connect deadlines

- [x] Add optional `timeoutMs` to `sockets.tcpConnect(host, port, timeoutMs?)`.
- [x] Apply one monotonic deadline across hostname resolution and nonblocking TCP handshake.
- [x] Expire in-flight DNS/connect peers from a runtime-owned timer worker.
- [x] Publish one timeout error followed by close; `tcpClose()` continues to cancel pending work by ID.
- [x] Retry subsequent DNS addresses after asynchronous connect failure, preserving the original connect deadline and trying at most 16 unique IPv4/IPv6 candidates.


### Archive 433 — TCP DNS address fallback

- [x] Preserve a bounded, deduplicated list of up to 16 IPv4/IPv6 addresses returned by DNS.
- [x] Attempt candidates in resolver order; immediate socket/connect/poller failures advance to the next candidate.
- [x] When a nonblocking connect fails asynchronously, close/remove its descriptor and continue with the next candidate.
- [x] Keep the original monotonic connect deadline across all candidate attempts.
- [x] Publish `open` only after a candidate connects; publish one `error` then `close` only after all candidates fail or the common deadline expires.
- [x] Extend `flvm#112` with deterministic loopback fallback coverage using a refused first port and a listening second port.
- [ ] Multi-client stress/fault injection and Windows runtime validation remain open.


### Archive 437 — active TCP resolver lifecycle

- [x] Add test-only pause/observation controls for resolver workers after dequeue and before `getaddrinfo()`.
- [x] Verify `tcpClose()` wins while a worker owns a dequeued job: after worker release, no late `error` or duplicate `close` is published.
- [x] Verify runtime destruction wakes and joins a worker that owns a dequeued job before resolver synchronization and peer state are freed.
- [x] Keep all test controls behind `FLAT_RUNTIME_TESTING`; no production API changes.
- [x] Add repeated two-worker active-job cancellation/runtime-teardown stress (`flvm#117`).
- [ ] Windows runtime validation, OS-resolver-in-progress teardown validation where feasible, and full-suite validation.

**Boundary:** this deterministic gate exercises worker/job ownership before entering the OS resolver. It does not make `getaddrinfo()` interruptible or simulate an OS resolver call that blocks indefinitely. If `getaddrinfo()` is already running, runtime destruction waits for that worker to return and then joins it.


### Archive 438 — parallel active resolver teardown stress

- [x] Add `flvm#117`, repeating 12 runtime lifecycles with both resolver workers holding dequeued DNS jobs.
- [x] In every iteration, cancel one active peer, verify exactly one `close` and no `error`, then destroy the runtime while both workers are still held.
- [x] Keep the test behind `FLAT_RUNTIME_TESTING`; no production TCP API or resolver behavior changes.
- [ ] Windows runtime validation, broader platform stress, and full-suite validation.

**Archive 438 boundary:** this strengthens deterministic coverage of simultaneous resolver-worker shutdown and peer cleanup. The gate remains immediately before `getaddrinfo()`; the OS resolver call itself is not interruptible.


### Archive 444 — UDP concurrent senders and queue lifecycle

- [x] Add `flvm#122` with four concurrent producer threads submitting 128 datagrams to one socket.
- [x] Verify FIFO ordering within each producer while allowing unspecified interleaving between concurrent producers.
- [x] Verify a second socket drains independently while the first socket has queued datagrams.
- [x] Verify closing a socket with queued datagrams discards the queue and does not emit those datagrams later.
- [ ] Broader injected send-error cases and Windows runtime validation remain open.

**Archive 444 boundary:** the concurrency test uses deterministic `WOULD_BLOCK` injection to exercise the runtime queue; it does not simulate kernel-level transient send errors beyond `WOULD_BLOCK`.


### Archive 443 — bounded UDP outbound queues

- [x] Queue complete UDP datagrams when the nonblocking send reports `WOULD_BLOCK`; preserve FIFO order and datagram boundaries.
- [x] Bound each socket to 128 queued datagrams / 256 KiB and the runtime to 2,048 datagrams / 4 MiB. Empty datagrams consume a packet slot.
- [x] Reject a whole datagram with the existing `false` backpressure result when either queue limit is reached; never enqueue a partial payload.
- [x] Drain queued datagrams from writable readiness in bounded batches and restore the correct READ/WRITE interest after receive-side WAIT backpressure clears.
- [x] Release queued buffers and aggregate accounting on socket close and runtime teardown.
- [x] Extend `flvm#121` with deterministic `WOULD_BLOCK`, saturation, and FIFO-drain coverage; repeat the runtime UDP regression ten times.
- [x] Update native sockets and transport documentation and regenerate the documentation site.
- [ ] Concurrent-sender stress, broader send-error/lifecycle cases, Windows validation and UDP hostname resolution remain future work.

**Archive 443 boundary:** `udpSendTo()` accepts numeric IPv4/IPv6 destinations only. A successful return means the OS sent the datagram immediately or the complete datagram was accepted into the bounded runtime queue; it is not a delivery guarantee.


### Archive 446 — asynchronous UDP hostname destinations

- [x] Accept IPv4/IPv6 literals through the existing immediate nonblocking path.
- [x] Resolve UDP destination hostnames on a bounded runtime-owned worker pool (2 workers, 32 queued jobs); never call `getaddrinfo()` on the VM or I/O callback thread.
- [x] Preserve each datagram as one owned job until resolution completes, then pass it into the same bounded per-socket outbound queue.
- [x] Try up to 16 IPv4/IPv6 resolver candidates and publish a structured `socket/error` event if resolution or all candidate sends fail.
- [x] Closing the socket before a resolver job completes prevents the late job from sending; runtime destruction wakes and joins resolver workers and frees queued jobs.
- [x] Extend `flvm#121` with a binary-safe `localhost` hostname send regression.
- [x] Add deterministic UDP resolver queue saturation/active-worker cancellation tests (`flvm#123`).
- [ ] Validate Winsock behavior on Windows.

**Archive 446 boundary:** the UDP resolver currently has its own bounded worker queue rather than sharing the TCP resolver implementation. This avoids coupling TCP peer/connect lifecycle to UDP datagram jobs, but duplicates worker-pool mechanics; a later refactor can extract a common resolver service after both paths have stronger lifecycle tests. DNS resolution itself is not interruptible, so teardown joins workers after any in-flight `getaddrinfo()` returns.


### Archive 447 — UDP resolver saturation and teardown lifecycle

- [x] Add deterministic resolver worker hold/wait hooks restricted to native runtime tests.
- [x] Verify the two active workers and 32 queued resolver jobs are bounded; the next hostname send is rejected atomically.
- [x] Verify closing a UDP socket prevents active and queued hostname jobs from sending after resolution.
- [x] Verify runtime destruction wakes held resolver workers, discards queued jobs and joins active workers.
- [x] Add `flvm#123` and update the test target.
- [ ] Windows/Winsock execution remains outstanding.

**Archive 447 boundary:** DNS lookup itself remains non-interruptible. Socket close invalidates work at the send boundary; runtime teardown signals workers and joins any in-flight `getaddrinfo()` call.


### Archive 448 — UDP request/reply examples

- [x] Add a FlatL UDP server that receives datagrams and sends an application-defined `reply:` payload to the sender address/port.
- [x] Add a FlatL UDP client that binds an ephemeral port, sends a request to `localhost`, and verifies the ordinary reply payload (not a protocol-specific ACK).
- [x] Add a POSIX native-runtime supervisor with a UDP readiness probe and live request/reply run.
- [x] Add `flvm#124` compile coverage and `flvm#125` live runtime integration coverage.
- [x] Add FLEditor source references while explicitly excluding native UDP examples from the browser WASM runnable manifest.
- [ ] Windows/Winsock live demo validation remains open; the supervisor is POSIX-only.


### Archive 449 — UDP send errors and socket isolation

- [x] Publish `socket/error` with `operation: "send"`, `category: "io"` for immediate hard OS send failures.
- [x] Publish the same error asynchronously when a queued datagram fails during writable-event draining.
- [x] Discard the failed datagram atomically and release per-socket/runtime queue accounting.
- [x] Continue draining unrelated sockets after one socket's send failure.
- [x] Add a native-test-only one-shot send-failure hook and `flvm#126` covering queued and immediate failure paths.
- [ ] Windows/Winsock fault-injection execution remains open.


### Archive 450 — UDP close ordering and resolver races

- [x] Make asynchronous UDP error publication conditional on the socket still being registered, under the UDP registry lock. This linearizes `socket/error` against `udpClose()` so a delayed resolver/receive failure cannot publish after the close transition.
- [x] Keep immediate send failure publication inside the registry critical section so its error event is ordered before a concurrent close event.
- [x] Add `flvm#127` to close a socket while a queued datagram has WRITE interest pending; verify the queued datagram is discarded, exactly one `close` is published, and no late `error` appears.
- [x] Add deterministic active-resolver close coverage: hold a dequeued hostname job, close its socket, release the worker, and verify exactly one `close` with no late `error` or duplicate lifecycle event.
- [ ] Windows/Winsock execution and full-suite validation remain open.

**Archive 450 boundary:** the deterministic resolver gate pauses after a worker dequeues a hostname job and before entering `getaddrinfo()`. It verifies close-vs-job ownership and late-event suppression, but does not make the OS resolver interruptible or simulate an indefinitely blocked resolver call. Kernel-level callback timing remains covered through the runtime's serialized registry/poller interaction rather than a synthetic callback thread pause.


### Archive 451 — UDP socket and resolver stress

- [x] Add `flvm#128` with 96 repeated bind/close cycles; verify socket IDs and event-source IDs remain strictly unique and socket state transitions to unknown after close.
- [x] Exercise eight independent UDP sockets with hostname sends while both resolver workers are held; close half while jobs are active/queued, then release workers and verify closed sockets receive exactly one `close` and no delayed `error`.
- [x] Verify remaining sockets remain independently registered and can be closed after concurrent resolver work drains.
- [x] Repeat `flvm#128` ten times and run `flvm[15,107-128]` successfully on the Linux development host.
- [ ] Run the same stress case on Termux and under ASan/UBSan; Windows/Winsock validation remains open.

**Archive 451 boundary:** this increment stresses handle/source allocation, resolver concurrency, cancellation and repeated descriptor lifecycle. It does not yet inject allocator failures into every UDP allocation site; that deserves a separate deterministic fault-injection increment rather than pretending ordinary stress proves out-of-memory cleanup.


### Archive 454 — UDP queued-send allocation fault recovery

- Added a `FLAT_RUNTIME_TESTING`-only allocation fault hook for the two
  runtime-owned queued-datagram allocations: queue node and payload buffer.
- Added `flvm#129` to force the nonblocking send path into its queue, fail each
  allocation boundary independently, and verify that the same socket accepts
  a later datagram and delivers its exact binary payload after WRITE resumes.
- The hook is absent from production builds; no public FlatL native or runtime
  behavior changes.
- This is focused queue-allocation coverage, not a claim that every UDP
  allocation site or every out-of-memory path is fault-injected.


### 80.4.13 — UDP pending-receive allocation fault recovery

- Route the retained-datagram buffer allocation through the existing test-only UDP allocation wrapper. Production builds still use the standard allocator and expose no new API.
- Add `flvm#131`: fill the receive event queue, inject failure when the runtime tries to retain the first datagram after `WAIT`, then send a second datagram. Verify that the socket remains live, the next pending datagram is retained, and draining the queue resumes delivery byte-for-byte.
- The datagram whose retention allocation fails has already been consumed from the OS socket and cannot be replayed; the test explicitly validates recovery on the next datagram rather than claiming lossless recovery from an out-of-memory condition.
- Validation on the current host: `make -s test-runtime-udp-pending-alloc-faults` and `flvm#131`. Termux sanitizer and Windows/Winsock validation remain open.
