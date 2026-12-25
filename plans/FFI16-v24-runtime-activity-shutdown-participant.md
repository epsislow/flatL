# FFI16-v24 — Runtime external-activity shutdown participant

## Goal

Make the existing runtime activity leases an explicit participant in the
`FlatShutdownCoordinator`, so `ffi.start()` worker leases are polled through
the same shutdown lifecycle as transports. Keep the participant generic: the
core runtime and coordinator must not depend on FFI or libffi.

## Implementation

- Register one runtime-owned `external-activity` participant at phase 30.
- Its DRAIN and CANCEL request hooks are intentionally non-interrupting. The
  runtime lifecycle transition closes admission before coordinator callbacks
  run; the participant does not attempt to stop arbitrary native C functions.
- Its poll hook reports pending while any runtime activity lease remains and
  completes only after all lease owners call `flat_runtime_activity_release()`.
- The participant context is the `FlatRuntime` itself, whose lifetime already
  encloses the coordinator. No per-VM FFI manager pointer is registered, so no
  embedded `VmState` lifetime hazard is introduced.
- Extend schedule test #40 to assert that new activity acquisition is rejected
  after both DRAIN and CANCEL, while accepted work continues to hold shutdown
  open until its lease is released.

## Semantics

- DRAIN: stop new activity; accepted native calls finish naturally.
- CANCEL: escalate shutdown but do not claim to interrupt arbitrary C code.
  Runtime destruction remains blocked until accepted native calls release
  their leases.
- A participant failure or pending lease prevents coordinator completion.
- `ffi=0` behavior remains generic and fully supported.

## Validation

Run `make ffi=0 flvm -B -j2`, schedule #40, and the schedule/task/sync/flvm
smoke suites. With FFI enabled, run `make ffi=1 test-ffi-call`,
`make ffi=1 test-ffi-runtime`, and `make ffi=1 test-ffi-vm`.
