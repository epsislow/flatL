# FFI16-v20 — Shutdown participant registration lifetime

## Goal

Establish a safe ownership boundary for shutdown participants before wiring per-VM FFI managers into the runtime coordinator.

## Decisions

- `FlatShutdownCoordinator` never owns participant contexts; callers own them.
- A participant may be unregistered before shutdown begins.
- After shutdown begins, a participant may be unregistered only after the coordinator has observed its `poll()` return `0` and marked it complete.
- Pending and failed participants cannot be detached. A failed participant is not proof of quiescence and continues to block runtime destruction.
- Unregister matches both the stable participant name and the exact context pointer.
- The coordinator API is generic and has no dependency on FFI, libffi, or optional native modules.

## Why this stage does not yet register `FlatFfiRuntime`

`FlatFfiRuntime` is embedded in each `VmState`, while the shutdown coordinator belongs to `FlatRuntime`. `VmState` teardown destroys its FFI runtime. A participant context pointing directly at that embedded object would become dangling if VM teardown ran before coordinator completion. In addition, the current VM creation options do not expose a `FlatRuntime` owner to standalone VMs. The registration bridge must therefore be designed around the actual runtime-owned task VM lifecycle, not guessed from a single pointer.

This stage adds the coordinator detach primitive and tests its context-lifetime contract. The next stage must establish the runtime/VM ownership bridge, then register each eligible FFI manager only when `FLAT_WITH_FFI` is enabled. The core coordinator remains compiled and usable with `ffi=0`.

## Validation

`test/core/shutdown_coordinator_smoke.c` covers:

- unregister before shutdown;
- unregister after confirmed completion;
- rejection of duplicate/unknown unregister;
- rejection while a participant is pending;
- failed participants remaining attached and blocking completion.

## Non-goals

- No callback queue or FFI callback execution changes.
- No forced release of active leases.
- No runtime destruction while participants are pending or failed.
- No FFI dependency in the coordinator or base runtime.
