# 110 — Remote Tunnel bounded asynchronous DNS resolver

## Goal

Resolve an authorized TCP destination without blocking the native relay event
loop, validate every numeric result against `FlatTunnelDestinationPolicy`, and
return the exact checked addresses for a later pinned connect.

## Implemented in archive 495

- `FlatTunnelResolver` owns 1–4 native resolver workers and a bounded request
  queue (`max_pending` includes queued, active and completed results).
- Hostname and port authorization is checked before enqueue.
- DNS runs through `getaddrinfo(AF_UNSPEC, SOCK_STREAM, IPPROTO_TCP)` on workers.
- Results are normalized to `FlatTcpAddress`, deduplicated and checked against
  the destination policy. One denied address rejects the complete answer.
- Completion callbacks are delivered only by caller-thread `poll()`.
- Monotonic request IDs, bounded result count, best-effort cancellation,
  deadline reporting and deterministic worker join are implemented.
- `flvm#158` validates localhost resolution, address policy, denial before
  queueing, completion polling and cancellation.
- FLEditor examples now include separate paired TCP server/client modules and
  an orchestrating `main.fl` using only the in-memory virtual network.

## Explicit limitations

- OS `getaddrinfo()` is not interruptible. Cancellation discards the eventual
  result; destroy joins the worker and can wait for DNS to return. Deadline
  status is determined when the system resolver returns.
- Archive 496 adds `FlatTunnelConnector`, which consumes the numeric results,
  rechecks every candidate against the destination policy, and connects without
  another DNS lookup. Relay channel integration remains pending.
- The resolver is native-only and is deliberately absent from the WASM source
  graph. Browser samples use the independent local virtual network.
- TCP forwarding, half-close, channel quotas, UDP, WINDOW_UPDATE and the
  FLEditor Remote Tunnel Connect/Disconnect UI are not implemented here.
