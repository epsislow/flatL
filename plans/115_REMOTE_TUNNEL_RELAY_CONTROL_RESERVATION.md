# Plan 115 — Remote Tunnel relay control queue reservation

## Scope

Prevent bulk outbound `TCP_DATA` from exhausting the WebSocket relay's bounded
queue capacity needed by control operations.

## Delivered

- Configurable per-peer/total byte headroom and frame headroom for FLT1 control.
- `TCP_DATA` classification from the decoded FLT1 frame; all other operations
  retain access to reserved capacity.
- Current control queue occupancy exposed in relay stats.
- FIFO ordering is preserved; reservation does not reorder frames.
- Small queue configurations scale default reserves down safely.

## Follow-up delivered

The inbound limitation described when this plan was written is resolved by
[Plan 116 — Remote Tunnel relay inbound backpressure](116_REMOTE_TUNNEL_RELAY_INBOUND_BACKPRESSURE.md).

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-162]' -v -e`
- `make docs`
- `make fleditor-smoke`
- `make fleditor-examples-smoke`
