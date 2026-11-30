# I/O reactor readiness-batch fairness

## Scope

Prevent starvation when more descriptors are continuously ready than the
caller-provided event capacity. The current FlatIoService asks the reactor for
up to 64 events per wait; the reactor may have substantially more registrations.

## Finding

`flat_io_reactor_wait()` snapshots registrations in table order and previously
scanned from index zero on every call. If the first 64 descriptors remained
readable, every wait could return those same 64 events and never report a
readable descriptor registered later. This is a generic reactor issue, not
specific to UDP.

## Implementation

- Keep the existing caller-supplied capacity and bounded event batch.
- Remember the descriptor immediately following the last emitted event.
- Begin the next scan at that descriptor, wrapping around the snapshot.
- Store the cursor by descriptor identity, not array index, because
  `flat_io_reactor_remove()` fills holes by swapping in the final registration.
- If the remembered descriptor was removed, safely fall back to the beginning
  of the current snapshot.
- Do not alter readiness masks, tokens, descriptor ownership, or API signatures.

The cursor is updated only after at least one readiness event is returned.
Wake-only and timeout waits therefore do not advance it.

## Regression

`flvm#139` registers 130 readable socket pairs while requesting batches of 64.
All descriptors remain readable during three consecutive waits. The union of
the three batches must include every registration. The former fixed-from-zero
scan repeatedly returned only the first 64 and fails this test.

Run:

```sh
bin/run_tests 'flvm[139]' -e -v
```

The deterministic native scenario is POSIX-only in this increment; the
Windows test target currently reports a successful deferred scenario.

## Validation boundary

This fixes bounded-batch starvation for the portable poll/WSAPoll reactor.
It does not change OS-level readiness semantics or guarantee fairness among
callbacks that themselves block. Callbacks must remain bounded and nonblocking.


## Follow-up validation (archive 469)

`flvm#140` validates the fairness fix through the actual UDP runtime and
`FlatIoService`: 70 runtime-owned UDP sockets are made readable together,
which exceeds the service's 64-event batch. Every socket must publish exactly
one byte-exact receive event. The test passed six total executions and the
combined `flvm[134-140]` range passed 7/7 on the current POSIX workspace.
Termux and Windows/Winsock validation remain open.
