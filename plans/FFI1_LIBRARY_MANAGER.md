# FlatL FFI1 — Architecture and Library Manager

**Status:** FFI1 Library Manager implemented; focused host regression passed. Termux/Android validation pending.
**Baseline:** merged `flatL-main` archive supplied on 2026-12-23.
**Module:** `ffi` (Foreign Function Interface).

## 1. Purpose

Add a new FlatL module for calling functions from external native libraries. The FFI must let FlatL manage library and call lifetimes explicitly, and must not require external libraries to know about FlatL or call FlatL cancellation callbacks.

This plan starts with the library manager. Symbol lookup, C signatures, argument conversion, invocation and isolated execution are later increments.

## 2. Closed naming decisions

- The new module is named **`ffi`**.
- Existing `native` terminology and Native Modules / Native Executor keep their current meaning; FFI must not be added under `native`.
- `ext` is deliberately left unused/reserved for a possible broader external-extension or plugin namespace.
- Public examples and future APIs use the `ffi.*` namespace consistently.

## 3. Boundary from existing Native Modules / plugin loader

The repository already has a separate Native Module plugin loader in `src/lib/native_plugin_host.c`. It loads FlatL-specific plugins, calls `flat_native_plugin_init`, registers FlatL native handlers, and intentionally keeps successful plugin libraries resident for process lifetime because published handler pointers refer into them. That mechanism is not the public FFI and must not be silently changed to use FFI handles or unload semantics.

The new `ffi` module loads ordinary external libraries for user-directed function calls. It has its own Library/Call Handle registry and lifetime rules. It must not require the external library to implement `flat_native_plugin_init` or any FlatL-specific ABI.

## 4. Core object model

There are two distinct public object types:

1. **Library Handle** — a user-owned reference to a loaded library generation.
2. **Call Handle** — a user-owned reference to one invocation started through FFI.

The library manager and call manager have separate lifetimes. Closing a library handle must not implicitly cancel an already-started call. An active call pins the exact library generation from which its function pointer was resolved.

## 5. Library lifecycle decisions

A library generation has these states:

```text
OPEN -> RETIRED -> UNLOADED
```

- `OPEN`: accepts new public handles and new calls.
- `RETIRED`: accepts neither new public handles nor new calls through that generation; existing active calls may finish.
- `UNLOADED`: the native loader handle has been released and the generation is no longer usable.

`ffi.open(path)` behavior:

- Every successful call returns a distinct Library Handle.
- Repeated opens of the same canonical library identity while its generation is `OPEN` share that generation and increment its public-handle reference count.
- Closing one handle invalidates only that handle; other handles remain usable.
- When the last public handle is closed, the generation becomes `RETIRED`.
- A later `ffi.open(path)` after retirement creates a new generation, even if the retired generation is still pinned by active calls.
- The retired generation is unloaded only after its active-call reference count reaches zero.
- A new generation and an old retired generation may temporarily coexist for the same library identity.

The registry identity must be based on a canonicalized library identity and load options, not merely the caller's raw path string. The implementation must document platform-specific canonicalization limits and must not silently merge distinct libraries.

## 6. Reference and synchronization rules

Each generation tracks at least:

- public Library Handle references;
- active Call Handle / in-flight invocation references;
- lifecycle state (`OPEN`, `RETIRED`, `UNLOADED`);
- generation identity/number;
- native loader handle and diagnostic load identity.

Required invariants:

- A generation cannot unload while any call can still execute code from it.
- Symbol/function pointers are valid only while their owning generation is pinned.
- Closing a Library Handle is independent from closing another handle to the same generation.
- A closed handle cannot be reused; repeated close of the same consumed handle reports an invalid/already-closed handle error rather than decrementing a count twice.
- Registry transitions, handle validation, refcount updates and final unload are synchronized.
- Do not hold the registry lock while executing external code, waiting for a call, or invoking platform loader callbacks unless a later platform audit proves a narrow loader operation requires it.
- Generation IDs prevent stale handles from accidentally referring to a newly opened generation (ABA protection).

## 7. Agreed API direction

Library operations:

```flat
lib = ffi.open("libexample.so")
ffi.close(lib)
```

Call operations, to be specified and implemented in a later increment:

```flat
call = ffi.start(lib, "process", args)
ffi.wait(call)
ffi.close(call)       // wait for completion, then release the Call Handle
ffi.forceClose(call)  // forceful termination only where execution is isolated
```

`ffi.close()` is handle-type-aware (Library Handle or Call Handle). The exact error/result representation, timeout overloads and status API are to be frozen with the Call Handle design before implementation.

## 8. Execution control and safety decisions

The FFI must not assume that external code cooperates with FlatL. No external-library callback such as `cancelRequested()` is required for basic cancellation or lifecycle management.

- A graceful Call Handle close waits for the in-flight native function to return and then releases the Call Handle; it does not interrupt or forcibly unwind native stack frames. A timeout may bound the caller's wait, but does not stop the native function.
- A direct in-process native call cannot be safely force-terminated in the general case. `ffi.forceClose(call)` must not use `pthread_cancel`, `TerminateThread`, asynchronous thread termination, or equivalent unsafe thread killing.
- Strong forced termination requires an isolated worker process. Terminating that process can stop non-cooperative native code without destroying the FlatL process, subject to the documented limits on external side effects already performed.
- Library unload is always deferred until no active invocation can execute code from that generation.
- Existing FlatL task cancellation and worker shutdown contracts remain authoritative. FFI must integrate with them rather than introducing a competing task-cancellation state machine.

Relevant existing contracts: `09_CANCELLATION_SHUTDOWN_SPEC.md`, `15_CANCELLATION_REQUEST_RUNTIME.md`, `16_RUNTIME_SHUTDOWN_STATE_MACHINE.md`, and `17_RUNTIME_WORKER_POOL.md`. In particular, current request-only cancellation observes scheduler-safe boundaries and does not interrupt an arbitrary blocking native handler.

## 9. Platform policy

The implementation must use a platform-loader abstraction rather than exposing `dlopen` types in public headers.

- POSIX targets: use the platform dynamic-loader API where available.
- Windows: use the corresponding Windows loader API behind the same abstraction.
- WebAssembly/Emscripten: ordinary native dynamic-library loading is not assumed to exist. The module must report unsupported capability unless a separately designed static/host-provided binding path is available.
- Android/Termux is a first-class validation target for the initial implementation.

The supported-platform matrix must be explicit in code, tests and documentation; a compile-time stub must fail clearly rather than pretending a library was loaded.

## 10. Implementation sequence

1. **FFI1 — Library Manager:** platform loader abstraction, opaque generation and Library Handle structures, registry, canonical identity, repeated-open sharing, independent handle close, RETIRED generations, refcounts, deferred unload, invalid/stale-handle checks, and C-level regression harness.
2. **FFI2 — Symbol Resolution:** `ffi.symbol(lib, name)` and generation-pinned symbol handles; symbol lifetime cannot outlive its Library Handle/call pin.
3. **FFI3 — Function Signatures:** explicit C ABI types, argument/result descriptors, validation, conversion and pointer ownership rules.
4. **FFI4 — Call Handles:** `ffi.start`, `ffi.wait`, graceful `ffi.close(call)`, call status/result/error and direct-execution semantics.
5. **FFI5 — Isolated Execution:** worker process, IPC, serialization contract, timeout, process termination and recovery behavior for non-cooperative native calls.

Each increment must include a complete updated archive and a stage patch. Do not combine unrelated Native Module refactors with FFI work.

## 11. Implementation checkpoint (2026-12-23)

- Repeated open of one canonical identity returns distinct handles backed by one `OPEN` generation.
- Closing one of several handles leaves the remaining handles usable.
- Closing the final public handle retires the generation and rejects new operations through stale handles.
- Reopening after retirement creates a distinct generation; the old generation remains alive while pinned.
- The old generation unloads exactly once after its final active-call pin is released.
- Concurrent open/close operations do not underflow counts, resurrect retired generations, unload twice, or return stale handles.
- Failed loads and partial initialization leave no published handle or leaked registry entry.
- Unsupported platforms return a clear, deterministic error.
- Focused tests run on the developer host; Termux validation is reported separately and is not claimed until the user runs it.

## 12. Explicit non-goals for FFI1

- No symbol lookup or function invocation yet.
- No automatic C header parsing or signature inference.
- No assumption that arbitrary native calls can be interrupted in-process.
- No forced thread termination.
- No change to existing `native` modules, Native Executor, plugin ABI or task cancellation semantics.
- No dynamic library loading in WASM unless a separate supported mechanism is designed.


## 14. Numbering

Stages use the identifiers FFI1, FFI2, FFI3, FFI4 and FFI5. Do not use v-suffixes or letter suffixes for FFI stage names.
