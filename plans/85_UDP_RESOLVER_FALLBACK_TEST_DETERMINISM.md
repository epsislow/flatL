# UDP resolver fallback — deterministic candidate-list regression (archive 462)

## Problem observed on Termux

`flvm#133` in archive 461 still depended on dual-stack `localhost` resolution.
The test performed a preliminary `getaddrinfo("localhost")` lookup, then the
runtime resolver performed another lookup. The test could skip when only one
address family was available, and the two independent lookups were not a sound
way to control the exact candidate list. Pinning a preferred family did not
remove that environmental dependency.

## Change

The native test hook `flat_runtime_udp_test_resolver_candidates()` now injects
an explicit two-entry numeric candidate list for the next resolver job. The
runtime worker uses the injected list in the same candidate-attempt loop used
for normal `getaddrinfo()` results. The hook is only intended for native
regression tests; normal hostname resolution continues to use `getaddrinfo()`
and preserves the operating system's returned candidate order.

`flvm#133` now binds sender and receiver to IPv4 loopback, injects
`192.0.2.1` followed by `127.0.0.1`, and forces the first send attempt to fail
through `flat_runtime_udp_test_fail_next_send()`. The second candidate reaches
the receiver. The test verifies exact binary payload delivery and checks that
no transient `socket/error` event was published. It no longer requires IPv6,
dual-stack localhost, or repeated resolver lookups to return matching order.

The test continues to exercise hostname-send queueing (`udpSendTo(...,
"localhost", ...)`) and the resolver worker's candidate iteration, while the
candidate-list hook replaces only the OS-dependent result list. Actual system
DNS resolution remains covered by the other UDP hostname tests.

## Validation in the available POSIX workspace

- `flvm[115-119]` — 5/5 PASS.
- `flvm[120-124]` — 5/5 PASS.
- `flvm[125-128]` — 4/4 PASS.
- `flvm[129-133]` — 5/5 PASS.
- `flvm#133` — five additional consecutive runs PASS.
- `make -j2 all` — PASS.
- `make docs` — PASS; 55 sections generated.

Termux validation subsequently reported by the user: `flvm[129-133]` PASS
(5/5). Real Windows/Winsock execution remains pending. The candidate injection is test infrastructure, not a change to
production resolver ordering or public FlatL language behavior.
