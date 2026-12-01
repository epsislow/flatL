# Plan 121 — Remote Tunnel UDP DNS resolution and destination pinning

## Goal

Extend the bounded Remote Tunnel UDP bridge to support exact-allowlisted DNS names without introducing synchronous DNS into the relay event loop or weakening destination policy.

## Delivered

- Extended the shared asynchronous resolver with explicit stream/datagram socket hints; existing TCP_OPEN defaults remain stream.
- Added opt-in UDP DNS worker, queue and timeout configuration.
- Resolved UDP hostnames asynchronously using `SOCK_DGRAM` / `IPPROTO_UDP` hints.
- Required exact hostname/port allowlist approval before queueing DNS.
- Rejected the full answer set if any returned numeric address fails destination policy.
- Selected a result matching the bound UDP socket family when available.
- Pinned the selected numeric address to one hostname/port per UDP channel after successful send; repeated sends reuse the exact numeric address.
- Retained a copied datagram while DNS or a resolved `sendto` is pending; later datagrams on that channel return retryable backpressure to preserve FIFO.
- Bounded DNS requests and payload memory; included DNS-pending bytes in UDP bridge statistics and exposed cumulative admitted DNS lookup count.
- Added `flvm#164` bridge integration coverage and `flvm#165` datagram resolver/policy coverage.
- Kept FLT1 payloads and protocol version unchanged; numeric-only behavior remains available when DNS is disabled.

## Boundaries

- DNS is opt-in (`dns_workers=0` disables hostname resolution).
- One DNS-pending datagram and one active hostname pin are supported per UDP channel.
- A different hostname replaces that channel's active pin; this is not a multi-host cache or TTL refresh mechanism.
- UDP remains best-effort and does not use TCP WINDOW_UPDATE or retransmission.

## Validation

- `make -j2 all`
- `bin/run_tests 'flvm[141-165]' -v -e`
- Focused UDP bridge and UDP DNS resolver tests
- `make docs`
- `make fleditor-smoke`
- `make fleditor-examples-smoke`

## Archive 511 validation result

- `make -j2 all`: PASS.
- `bin/run_tests 'flvm[141-165]' -v -e`: 25/25 PASS.
- `make docs`: PASS, 77 sections.
- `make fleditor-smoke`: PASS.
- `make fleditor-examples-smoke`: PASS, 35 examples.
- Focused UDP bridge and DNS resolver tests under AddressSanitizer + UndefinedBehaviorSanitizer with leak detection: PASS.
