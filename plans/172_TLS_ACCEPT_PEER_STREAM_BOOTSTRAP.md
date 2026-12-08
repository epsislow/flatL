# 172 – TLS Accept Peer Stream Bootstrap

## Scope

This stage makes accepted TLS peers explicit runtime objects and creates their
server-side `FlatTlsStream` before the peer can be observed by the I/O service.
It does not yet drive the handshake or carry application plaintext.

## Changes

- `TcpPeer` records whether it is a TLS transport and whether its server
  handshake is pending.
- The accepted peer receives a cloned immutable listener policy.
- A server `FlatTlsStream` is created from that snapshot and attached directly
  to the peer while the TCP registry lock is held, before poller registration.
- The stream is released by the peer attachment destructor during normal peer
  cleanup.
- TLS peers are intentionally not registered with the raw TCP I/O callback.
  This prevents ciphertext from being published as raw application receive
  data before the TLS-aware pump exists.
- Plain TCP accept and registration behavior remains unchanged.

## Follow-up

The next stage must register TLS peers with a TLS-aware callback path, process
ciphertext on READ, drain ciphertext on WRITE, and gate `connection`/`open`
publication on both TLS OPEN and the final handshake flight being flushed.
Until then, TLS listener peers remain pending and are not application-visible.
