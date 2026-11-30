# FlatRuntime Socket Backend Contract

## Purpose

This plan defines how existing FlatL TCP/UDP socket operations can use native
or virtual transports without changing FlatL source code. The target is a
WASM Virtual Socket Backend, with an optional remote WebSocket tunnel later.
There is no requirement for FLEditor to run or install a standalone gateway.

## Layers

1. **FlatTaskNativeBridge** — stable public language/task API. Existing
   `sockets.tcp*` and `sockets.udp*` signatures remain unchanged.
2. **FlatRuntime TCP/UDP facades** — own FlatL-visible handles, runtime-wide
   event source IDs, validation, lifecycle and event publication.
3. **Transport backend** — native POSIX/Winsock or WASM virtual network. The
   optional remote tunnel is an adapter under the WASM virtual backend.

The virtual backend owns only private endpoint/peer identities and packet/byte
queues. It must not allocate FlatL source IDs or publish directly into the VM.
FlatRuntime remains responsible for translating backend completions into the
existing socket event payloads.

## Native backend

Native POSIX/Winsock remains the default for native builds and must retain its
current resolver, reactor, queue, shutdown and error behavior. The simulator
work must not change native semantics or introduce a mandatory abstraction
rewrite before a backend is actually integrated.

## WASM virtual backend

- Browser WASM has no raw TCP/UDP sockets. The current build leaves these task
  bridge callbacks unset; this is the capability gap being addressed.
- Local simulation uses an in-memory `FlatVirtualNet` shared by the runtimes
  that are intentionally connected to the same virtual network.
- Virtual UDP preserves one datagram per receive, including empty datagrams,
  remote endpoint metadata, FIFO order and explicit bounded backpressure.
- Virtual TCP now models listener/accept, paired peers, ordered byte streams,
  partial reads, bounded all-or-nothing send backpressure, half-close and
  abortive close. `FlatRuntimeVirtualTcp` allocates runtime-owned source IDs,
  publishes the existing connection/open/receive/error/close events and pauses
  stream consumption when a WAIT subscriber is full. The TCP task bridge
  selects this adapter when a virtual network is attached; native builds still
  use the existing OS TCP backend otherwise.
- Virtual network APIs are serialized/event-loop owned unless a later explicit
  synchronization contract is added.
- A runtime's logical handles and event source IDs remain independent of
  virtual endpoint IDs. A stale virtual event must never target a reused handle.

## Optional WebSocket tunnel adapter

- It is not required for local simulation or offline FLEditor use.
- It transports the same logical operations between remote virtual peers or a
  separately operated relay.
- Its WebSocket is internal runtime infrastructure and must not be exposed as
  an application socket or source ID.
- It needs bounded `bufferedAmount` handling, framing, session lifecycle,
  endpoint authorization and deterministic close on disconnect.
- A relay that bridges to real native TCP/UDP is optional infrastructure; it
  is not shipped as a mandatory local executable.

## Existing event compatibility

TCP and UDP events retain the contracts documented in
`doc_src/RAW_SOCKET_TRANSPORTS.md`:

- TCP receive is an ordered byte stream, not message framed.
- TCP write shutdown and remote EOF are independent.
- UDP receive contains exactly one datagram, including zero bytes, with remote
  and local endpoint metadata.
- Backpressure must be explicit; accepted queueing is not proof of remote
  delivery.
- Backend callbacks publish through FlatRuntime's event broker and never
  invoke FlatL VM/task handlers synchronously.

## Integration sequence

1. Implement/test the virtual network core independently (UDP and initial TCP
   transport core are implemented).
2. Integrate UDP into FlatRuntime and WASM event publication (implemented and
   user-validated with the full Termux WASM rebuild).
3. Integrate virtual TCP peer/listener lifecycle into FlatRuntime and its event
   broker (implemented in archive 481; `flvm#147`).
4. Enable TCP bridge callbacks in WASM (implemented in source and Makefile;
   fresh Termux Emscripten build and browser E2E remain pending) and add a
   FlatL-level TCP echo example.
5. Add optional WebSocket tunnel adapter.

This ordering ensures local simulation is useful before remote networking exists.


### Archive 482 follow-up

The FlatL-level virtual TCP echo/half-close test `flvm#148` now validates the existing `sockets.tcp*` API through `FlatRuntimeVirtualTcp`. The same runnable program is available in FLEditor starter examples. The native TCP backend remains unchanged. The fresh Termux Emscripten build and actual browser execution for TCP are still pending user validation.
