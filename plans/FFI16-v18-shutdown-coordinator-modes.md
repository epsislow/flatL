# FFI16-v18 — Shutdown coordinator DRAIN/CANCEL modes

## Goal

Extend the existing `FlatShutdownCoordinator` so participants receive the
runtime's actual shutdown mode. Keep one coordinator for native transports,
HTTP, FFI workers, and future asynchronous producers. Do not introduce a
parallel FFI shutdown path.

## Coordinator contract

- `DRAIN` invokes each participant's graceful callback in phase order. It
  closes admission and allows already accepted work to finish.
- `CANCEL` invokes forced cancellation for every participant, in phase order,
  including participants whose graceful hook returned complete. A graceful
  hook's completion does not prove that all owned resources are gone; forced
  hooks must therefore be idempotent and safe after DRAIN.
- A participant may provide both callbacks. Legacy `request_stop` remains a
  fallback for either mode to preserve existing registrations.
- `poll()` is repeatable and is called outside `scheduler_mutex`. A return of
  1 means pending, 0 means complete, and a negative result records an error.
- A participant request/poll failure is NOT treated as successful quiescence.
  The coordinator remains incomplete and the runtime must not publish STOPPED
  or destroy resources based on that failed participant.
- DRAIN may be escalated to CANCEL once. CANCEL cannot be downgraded.
- Participants are registered before shutdown begins; late registration is
  rejected.

## Runtime integration

`flat_runtime_shutdown_request()` begins the coordinator for both modes and
polls once immediately. `flat_runtime_shutdown_status()` polls again, allowing
asynchronous participants to make progress on repeated status checks.
`runtime_refresh_lifecycle_locked()` cannot publish STOPPED until the
coordinator reports complete, in addition to the existing task/lease checks.

Current transport participants preserve accepted work on DRAIN. Their forced
close/cancel behavior is invoked only on CANCEL. HTTP follows the same split:
accepted requests may finish during DRAIN; CANCEL aborts the active set on
WASM and relies on task cancellation/progress callbacks for native transfers.

## FFI integration boundary

The FFI manager is not registered in this increment. Later work must implement
its participant callbacks with these rules:

- DRAIN: reject new FFI work; finish accepted calls and callback tasks; join
  workers; release activity leases only after producers cannot re-enter.
- CANCEL: reject new work; cancel callback waiters and wake blocked C threads;
  request producer stop; join workers; release leases only after safe quiescence.
- Neither mode may free a callback trampoline/context while native code can
  still enter it.

## Tests

`test/core/shutdown_coordinator_smoke.c` covers phase order, graceful callback,
repeat polling, DRAIN-to-CANCEL escalation, no duplicate cancellation for a
completed participant, prohibition on downgrade/late registration, and failure-safe completion
  (a failed participant keeps the coordinator incomplete).

Run:

```sh
test/core/shutdown_coordinator_smoke.sh
make flvm -B -j2
bin/run_tests 'schedule[39,40]' -v -o
bin/run_tests schedule -v -o
bin/run_tests task -v -o
bin/run_tests sync -v -o
bin/run_tests 'flvm[41,43,81]' -v -o
```

Also verify FLEditor WASM graceful Stop and forced Stop paths. The coordinator
is platform-neutral; WASM participants must not assume native worker threads.

## Status

The v19 follow-up hardens failure semantics: request or poll errors remain
visible and prevent coordinator completion. FFI manager registration remains
separate work because `FlatFfiRuntime` is currently VM-owned while the
coordinator is FlatRuntime-owned; the integration must account for every VM
instance without making FFI a core dependency. Termux and WASM validation
pending.

> FFI16-v20 note: participant registration lifetime is explicit. `unregister` is allowed before shutdown or after successful `poll()` completion, never while pending/failed.

## FFI16-v21 follow-up

The runtime/VM ownership bridge is now present: runtime-created VMs receive a
non-owning owner pointer, and asynchronous FFI calls acquire/release generic
runtime activity leases. This is the first actual FFI use of the scheduler's
external-activity mechanism. The FFI manager is not yet a registered shutdown
coordinator participant; arbitrary native calls cannot be force-interrupted,
so CANCEL remains blocked until their leases drain. See
`FFI16-v21-runtime-owned-call-activity-leases.md`.
