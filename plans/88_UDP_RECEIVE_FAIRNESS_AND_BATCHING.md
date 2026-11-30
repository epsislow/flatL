# UDP receive fairness and batching

## Scope

Audit the runtime's receive-side batching so a continuously readable UDP socket
cannot monopolize the single I/O service thread, and verify that batching does
not reorder or lose datagrams for an individual socket.

## Existing implementation

`src/common/flat_runtime_udp.c` defines `UDP_BATCH_MAX` as 16. Each I/O
callback processes at most 16 queued outbound datagrams and at most 16 inbound
datagrams for the socket represented by that readiness event. The receive loop
then returns to `FlatIoService`, which dispatches the other readiness events
from the current reactor batch before waiting again. This keeps one busy socket
from draining its entire kernel receive queue in one callback.

The reactor currently returns up to 64 ready descriptors per wait. This stage
focuses on the per-socket UDP callback budget and the interaction of multiple
ready UDP sockets; it does not change the generic reactor's descriptor scan
policy or its 64-event capacity.

## Decision

Keep `UDP_BATCH_MAX` at 16. The callback already yields after this bounded
receive batch, and the existing I/O service dispatches the remaining ready
socket events. No runtime behavior change is justified by the current audit.

## Regression

`flvm#138` registers two runtime UDP sockets, queues 53 ordered datagrams on
the first socket (more than three receive batches), and makes the second socket
readable as well. It verifies that the second socket receives its datagram,
all 53 first-socket datagrams are delivered exactly once in per-socket order,
and both sockets remain open.

Run:

```sh
bin/run_tests 'flvm[138]' -e -v
```

The test was repeated 20 times on the current POSIX workspace.

## Validation boundary

The native loopback test is validated on the current POSIX workspace. Termux
and Windows/Winsock execution remain separate validation items.
