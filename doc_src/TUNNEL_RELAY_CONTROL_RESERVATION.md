# Remote Tunnel relay control queue reservation

The native WebSocket relay reserves outbound queue capacity for FLT1 control
operations. Bulk `TCP_DATA` frames cannot consume the configured reserve, so
`TCP_OPENED`, `TCP_CLOSE`, `TCP_SHUTDOWN_WRITE`, errors, and other control
operations retain queue headroom during sustained data transfer.

`FlatTunnelWsRelayConfig.control_reserve_bytes` and
`control_reserve_frames` configure the reserve. Zero selects defaults (up to
64 KiB and 16 frames), scaled down for smaller queue configurations. The
reserve must remain smaller than the peer byte/frame limits and total byte
limit. Invalid explicit configurations are rejected at relay startup.

The reservation is a capacity guarantee, not a priority scheduler: frames
remain FIFO to preserve protocol ordering. Control frames may use the full
normal queue; data frames are restricted to the normal capacity minus the
reserve. `FlatTunnelWsRelayStats.queued_control_bytes` and
`queued_control_frames` expose current control occupancy.

Inbound backpressure is handled by the follow-up stage documented in
`TUNNEL_RELAY_INBOUND_BACKPRESSURE.md`: the gateway can now return a retryable
receive result, and the relay retains the complete WebSocket message while it
pauses consumption of later frames.
