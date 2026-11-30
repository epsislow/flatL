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
- Virtual TCP will model listener/accept, ordered byte streams, partial send,
  half-close and close without pretending that browser OS sockets exist.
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

1. Implement/test the virtual network core independently.
2. Integrate UDP into FlatRuntime and WASM event publication.
3. Implement virtual TCP peer/listener lifecycle.
4. Enable existing TCP/UDP bridge callbacks in WASM.
5. Add optional WebSocket tunnel adapter.

This ordering ensures local simulation is useful before remote networking exists.
