# TCP/UDP ownership audit and UDP resolver fallback — archive 460

## Scope

This checkpoint follows the focused ASan/UBSan and TSan sweeps with a source-level
review of the native TCP/UDP runtime ownership and lock boundaries. The review
also produced one behavioral fix in the UDP hostname resolver path.

## Ownership and synchronization observations

### UDP runtime

- `FlatRuntimeUdp.mutex` protects the socket registry, per-socket send queue and
  pending receive state, aggregate queue counters, resolver queue state, and
  resolver lifecycle/test counters.
- A queued `UdpResolveJob` is owned by the resolver queue until a worker removes
  it. After dequeue, that worker owns the job and frees its hostname, payload,
  and job record exactly once. Runtime destruction marks the resolver stopping,
  joins workers, drains jobs that remained queued, and only then destroys the
  I/O service and socket registry.
- UDP close removes the socket from the registry while holding the UDP mutex,
  removes its descriptor from the reactor, clears queued datagrams, then frees
  the descriptor and socket after releasing the mutex. Late resolver work
  revalidates the socket ID before sending; late error publication rechecks that
  the socket remains open.
- The I/O service invokes callbacks without holding its own service mutex. UDP
  callbacks re-find the socket by stable token under the UDP mutex rather than
  retaining a socket pointer across unlocked intervals.
- Receive-event publication owns temporary collection/string pools until the
  event broker has copied the payload. A `WAIT` result retains a separate
  pending datagram buffer owned by the socket; event consumption retries it
  before rearming read readiness.

### TCP runtime

- `FlatRuntimeTcp.mutex` protects listener/peer registries, peer lifecycle and
  connection state, resolver queue state, connect deadlines, and outbound
  buffers.
- A resolver worker owns a dequeued `TcpResolveJob`; the peer registry owns
  the peer and any attached resolved-address array. Resolver completion
  revalidates the peer ID and resolving state under the mutex before attaching
  a descriptor.
- The timer worker removes expired peers under the TCP mutex, then frees the
  peer and publishes timeout/close events after releasing the lock. Resolver
  workers are joined before TCP peers and listeners are freed during teardown.
- TCP event publication deep-copies temporary payloads into broker-owned event
  nodes before temporary collection/string pools are released.

### Lock-order review

- The transport callbacks acquire the TCP/UDP subsystem mutex before calling
  into the I/O service or event broker. The I/O service releases its mutex
  before invoking callbacks, so the reviewed callback path does not introduce
  an inverse service-mutex-to-subsystem-mutex nesting.
- `flat_runtime_event_next()` releases the runtime event lock before calling
  TCP/UDP `event_consumed()` resume hooks. The reviewed resume path therefore
  does not nest runtime-event-lock then transport-subsystem-lock.
- Runtime teardown rejects active runs/tasks/subscriptions before destroying
  TCP/UDP services. Each transport then stops and joins its own resolver/timer
  workers and I/O service callbacks before freeing callback context.

These are source-level ownership/lock-order findings for the inspected paths,
not a formal proof of race freedom or a substitute for platform testing.

## Finding fixed: transient UDP hostname candidate errors

Before this checkpoint, `udp_resolver_worker()` tried each DNS candidate by
calling the public `flat_runtime_udp_send_to()`. A hard send failure for one
candidate immediately published a `send` error event, even though the resolver
then continued and a later candidate could successfully send the same
application datagram. The caller could therefore observe both a successful
send and a misleading error event for one operation.

The resolver now calls an internal already-resolved-address helper with
per-candidate error publication disabled. It continues through candidates and
publishes one aggregate asynchronous `resolve`/`unreachable` error only if no
candidate accepts the datagram. Numeric-address calls retain their existing
immediate `send` error behavior.

`flvm#133` creates a dual-stack `localhost` candidate sequence, binds the UDP
socket to the family of a later candidate, injects a hard failure on the first
attempt, and verifies that the later candidate delivers the exact binary
payload without publishing a transient error. The test skips explicitly when
the host does not expose both IPv4 and IPv6 localhost candidates.

The regression was verified against the old behavior: temporarily enabling
per-candidate error publication made `flvm#133` fail on the unexpected error
queue entry; restoring the fix made it pass.

## Validation

- `make -j2 all` — PASS.
- `flvm[115-119]` — 5/5 PASS.
- `flvm[120-124]` — 5/5 PASS.
- `flvm[125-128]` — 4/4 PASS.
- `flvm[129-133]` — 5/5 PASS.
- `flvm#133` — five additional consecutive runs PASS.
- `make docs` — PASS; generated site contains 55 sections.

The focused ranges were intentionally run separately to avoid the command-time
limit seen with larger grouped selections.

## Remaining validation boundaries

- Windows/Winsock behavior remains unverified on a real Windows host.
- Termux validation of the new resolver fallback regression remains pending.
- TSan/ASan coverage is focused and does not prove all transport paths race- or
  memory-safe.
- The resolver still relies on the platform `getaddrinfo()` result ordering;
  the implementation tries supported candidates in the order returned.

## Boundary

This archive changes only UDP hostname-candidate error reporting and adds one
regression test plus engineering documentation. No public native signature or
FlatL language syntax changes.

## Follow-up — deterministic regression ordering (archive 461)

Termux validation of archive 460 showed that `flvm#133` relied on two independent `getaddrinfo("localhost")` calls returning the same IPv4/IPv6 ordering. That is not guaranteed across platforms. The regression now uses `flat_runtime_udp_test_resolver_first_family()` to pin the first candidate family for this test only. Default resolver behavior remains the platform's native order. The sender/receiver are bound to the other family, so the first candidate fails and the next-family fallback must deliver the datagram. The test continues to assert exact binary payload delivery and no intermediate socket error event.

## Follow-up — explicit candidate-list injection (archive 462)

Termux showed that the archive-461 family-order hook still depended on a
host exposing two localhost families. Archive 462 replaces that approach with
`flat_runtime_udp_test_resolver_candidates()`, which supplies two explicit
numeric candidates to the next native-test resolver job. `flvm#133` now forces
the first attempt to fail and sends the second candidate to an IPv4 loopback
receiver. It asserts exact binary delivery and no transient error event, with
no dual-stack or resolver-order assumption. Production `getaddrinfo()` order
is unchanged. See `plans/85_UDP_RESOLVER_FALLBACK_TEST_DETERMINISM.md`.
