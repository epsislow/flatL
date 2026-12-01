# 114 — Remote Tunnel TCP bridge

## Goal

Compose TCP_OPEN orchestration and bounded bidirectional forwarding behind one event-loop-owned host adapter.

## Delivered

- `FlatTunnelTcpBridge` owns a `FlatTunnelTcpOpenManager` and `FlatTunnelTcpForwarder`.
- Routes authenticated `TCP_OPEN`, `TCP_DATA`, `TCP_SHUTDOWN_WRITE`, `TCP_CLOSE` and peer disconnect lifecycle events.
- Queues `TCP_OPENED` success/failure, including the numeric destination port on success.
- Transfers connected descriptor ownership into the forwarder; forwarder cleanup informs the open manager without recursive close.
- Propagates bounded data backpressure (`-2` on inbound `TCP_DATA`, callback retry for outbound `TCP_DATA`).
- Drives DNS/connect and stream I/O from one owner-thread poll method.
- Adds `flvm#162` with real loopback TCP open, bidirectional payload forwarding, half-close and channel cleanup.

## Host obligations / boundaries

- The relay host still wires the bridge callbacks to `FlatTunnelWsRelay`; the relay implementation is not silently modified.
- `send_message` must synchronously copy/queue messages. Control messages must be accepted; data backpressure must be returned as `1`.
- If inbound `TCP_DATA` returns `-2`, the host must retain/retry that frame; it must not discard it.
- Bridge and relay callbacks must be serialized on the relay event-loop thread.
- TCP listeners/accept, `WINDOW_UPDATE`, UDP forwarding and relay executable/config/CLI remain future stages.

## Validation

`bin/run_tests 'flvm[160-162]' -v -e`, strict ASan/UBSan for the bridge harness, `make -j2 all`, docs and FLEditor smoke checks.
