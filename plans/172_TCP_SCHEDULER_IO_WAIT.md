# Stage 729 — Cooperative TCP scheduler I/O wait

## Scope

Add the scheduler-side wait/wakeup contract needed by a future cooperative TLS handshake native. This stage does not add `tls.handshake()` and does not change TCP payload handling.

## Implemented

- `FlatTaskRecord` can record one pending TCP peer ID and requested readiness mask.
- `FlatTaskNativeBridge.tcp_wait_io` parks the currently running task and requests a retry after wake.
- `flat_runtime_tcp_notify_io()` wakes matching waiters and republishes them through the existing ready queue/dispatch machinery.
- The TCP I/O callback notifies the scheduler before taking the TCP registry mutex.
- Explicit peer close notifies waiters with terminal readiness. `ERROR` and `HANGUP` wake any waiter, independent of its requested READ/WRITE mask.
- A task holding a Channel transaction cannot park for TCP I/O (`-10`, `tcp.wait.channel-transaction`).
- Cancellation clears the TCP wait marker.

## Concurrency rules

- TCP notification is called without the TCP registry mutex held.
- Scheduler wakeup takes only `scheduler_mutex` and the ready-queue lock; it does not call back into TCP.
- The reactor uses `poll`/`WSAPoll` level-triggered readiness, so readiness remains observable if it races wait registration.
- The task bridge uses the existing retry/yield mechanism; no thread is blocked waiting for socket I/O.

## Tests

`flvm#214` checks that a mismatched readiness mask does not wake a waiter and that a matching mask does. Existing `flvm#108` and `flvm#213` are run as TCP event and cancellation regressions.

## Not yet implemented

- No FlatL native exposes this wait callback yet.
- No automatic ciphertext feed/drain is wired into `FlatRuntimeTcp`.
- No `tls.handshake(connection)` native exists yet.
- Client-side TLS handshake and encrypted TCP read/write remain future stages.
