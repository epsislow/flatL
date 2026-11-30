# Virtual TCP Multi-client and Lifecycle Hardening

## Goal

Harden the in-memory TCP core before adding the FLEditor networking controls.
The core must support many simultaneous independent clients and repeated
listener lifecycles without consuming endpoint capacity or retaining unbounded
stopped-listener allocations.

## Multi-client behavior

- One listener can queue and accept many clients up to its configured backlog.
- Each accepted client/server peer pair owns an independent inbound byte
  stream; writes from one client must never appear on another peer.
- Interleaved traffic and embedded NUL bytes remain byte-exact.
- Closing one client is isolated to its corresponding server peer.
- Stopping a listener rejects new connections and drops only pending,
  not-yet-accepted connections. Already accepted peers remain usable.

## Listener lifecycle correction

The previous implementation retained stopped listener objects in the network's
linked list so `listener_state()` could continue to report state 2. That also
retained one object and one `tcp_handle_count` slot for every listener ever
created, even after stop. A long-running FLEditor session repeatedly creating
and stopping listeners could eventually exhaust the configured handle limit.

Archive 483 now unlinks and frees a listener on stop and decrements
`tcp_handle_count`. To preserve useful diagnostics without unbounded
allocations, the network stores only the most recent 64 stopped listener IDs in
a fixed-size ring. During that bounded history:

- `flat_virtual_net_tcp_listener_state()` returns 2 (stopped);
- `flat_virtual_net_tcp_pending_accepts()` returns OK with zero;
- `flat_virtual_net_tcp_accept()` returns EMPTY.

After an ID ages out of the ring, state is unknown (0), pending/accept return
NOT_FOUND. Listener IDs remain monotonically allocated and are not reused.

## Tests

`flvm#149` extends the existing transport-core harness with:

1. 24 simultaneous clients connected before the server accepts any of them;
2. per-client local/remote endpoint metadata checks;
3. interleaved, isolated byte streams including embedded NULs;
4. independent replies to every client;
5. closing one peer without affecting other accepted peers;
6. listener stop rejecting new connects while accepted peers remain active;
7. 100 listen/stop cycles with a small handle capacity;
8. bounded stopped-listener state history behavior.

Run:

```sh
bin/run_tests 'flvm[149]' -v -e
```

## Validation — archive 483

- `flvm#149`: PASS.
- `flvm[15,141-149]`: PASS (10/10).
- Direct C11 build with `-Wall -Wextra -Werror`: PASS.
- Direct AddressSanitizer + UndefinedBehaviorSanitizer run with leak detection:
  PASS.
- `make -j2 all`: PASS.
- `make docs`: PASS (57 sections).
- `make fleditor-examples-smoke`: PASS (32 files).
- JSON validation for `doc_src/index.json` and FLEditor examples manifest:
  PASS.

The native TCP backend is unchanged. This archive does not yet add FLEditor
Networking Settings; those controls remain the next UI phase.


## Follow-up — archive 484

The next milestone from this plan is now implemented in archive 484: FLEditor
Networking Settings persist simulator/TCP/UDP toggles and bounded resource
limits, and the settings are applied to the idle WASM virtual network before
each run. See [plan 100](100_FLEDITOR_VIRTUAL_NETWORK_SETTINGS.md). Live
resource counters and the optional remote tunnel remain pending.
