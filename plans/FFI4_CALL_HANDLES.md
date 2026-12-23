# FFI4 — Call Handles

## Goal

Add asynchronous native function invocation using the FFI1 library lifecycle, FFI2 symbol handles and FFI3 signature descriptors. FFI4 introduces call handles, argument/result marshalling and a safe in-process execution lifecycle. It does not provide forceful interruption of arbitrary native code; isolated execution is FFI5.

## FlatL-facing API direction

The FlatL API uses numeric handle values, not first-class object values:

```flat
lib = ffi.open("libexample.so")
sym = ffi.symbol(lib, "login")
sig = ffi.signature("b(str, str, s32, s32)")

call = ffi.start(sym, sig, [name, password, sizeA, sizeB])
result = ffi.wait(call)
ffi.close(call)
```

- `lib`, `sym`, `sig` and `call` are numeric FlatL values containing opaque IDs.
- `sym` is a numeric Symbol Handle, not a symbol object.
- `sig` is a numeric Signature Handle, not a signature object.
- These IDs are validated by the owning FFI runtime/manager. They are not pointers, addresses, object references or user-editable indices.
- The C implementation may use opaque structs internally, but the FlatL-visible representation remains numeric.
- `ffi.start()` associates a Symbol Handle and Signature Handle for that invocation. A symbol is not permanently bound to one signature; a signature can be reused with different symbols.
- A successful `ffi.start()` returns a numeric Call Handle.
- `ffi.wait(call)` may be called repeatedly and returns the same completed result (or the same stored error) each time.
- `ffi.close(call)` is graceful: if the call is running, it waits for completion, then releases the Call Handle. It does not kill the worker or interrupt the native function.
- No `ffi.forceClose()` in FFI4. Safe strong termination is deferred to FFI5 process isolation.

Library and symbol operations retain the existing FFI1/FFI2 lifecycle contracts. The exact FlatL-visible release spelling for library, symbol and signature handles must be consistent and documented; `ffi.close(handle)` is the current preferred direction, with handle kind validated by the runtime.

## Signature grammar and FlatL type names

The grammar remains:

```text
result-type(argument-type, ...)
```

Use FlatL numeric subtype names, not C-style `i32`/`i64` aliases:

- `b` (FlatL boolean subtype; do not use `bool`)
- `s16`, `s32`, `s64`, `sX`
- `u16`, `u32`, `u64`, `uX`
- `f32`, `f64`
- `void` (result only)
- `ptr`, `str`, `cstr`

The exact ABI mapping for `sX` and `uX` must be frozen before implementation: confirm whether they represent pointer-sized signed/unsigned integers on each supported target and map them consistently. Do not silently equate them with C `long` or `size_t` without confirming FlatL's own definition.

The default C ABI is used. Variadic functions, structs/unions, callbacks, arrays, long double, non-default calling conventions and automatic C header parsing remain unsupported unless separately designed.

## String and pointer ABI decisions

### `ptr`

- One ABI argument: a generic pointer value.
- No pointee type, size, ownership, mutability or lifetime is inferred.
- FFI does not free borrowed pointers.

### `str`

- One ABI argument: pointer to the FlatL string's logical byte data.
- It does **not** expand into pointer-plus-length and does not add a hidden ABI argument.
- FFI does not append a NUL byte for `str`.
- If FlatL's internal representation is NUL-terminated, the terminating NUL is not part of the logical string bytes and must not be included as payload data. The pointer still addresses the first logical byte.
- The C function receives no automatic length. If it needs a length, the caller supplies it as a separate explicit argument in the declared signature, in the correct position and width.
- The string storage must remain valid and stable for the entire asynchronous native call. FFI4 must pin or copy the FlatL string data into call-owned storage so VM/pool mutation or release cannot invalidate the pointer while the worker is running. The implementation choice (pin versus copy) must preserve the above ABI semantics.

### `cstr`

- One ABI argument: pointer to NUL-terminated bytes.
- FFI guarantees a terminating NUL for the duration of the call; if the FlatL source representation does not already provide a suitable terminator, FFI creates call-owned terminated storage.
- The C function determines length using C-string semantics; embedded NUL terminates the visible string.
- The caller must not assume the C function may retain the pointer after the call. Returned pointers remain borrowed unless a separate ownership API is designed.

### Explicit length example

For a C function conceptually declared as:

```c
b login(const char *name, const char *password,
           int32_t sizeA, int32_t sizeB);
```

The FFI signature explicitly describes all four ABI arguments:

```flat
b(str, str, s32, s32)
```

`sizeA` and `sizeB` are supplied by the FlatL caller. FFI does not synthesize either length or append hidden arguments. The caller is responsible for ensuring the lengths match the byte sequences expected by the C API.

## Call lifecycle and ownership

- A call pins the exact library generation for the full native invocation, even if the public Library Handle and Symbol Handle are closed after `ffi.start()`.
- Symbol address acquisition and generation pinning must be atomic with respect to concurrent `ffi.close(sym)`; copying a raw function pointer and then releasing the symbol pin is not safe.
- The call owns its marshalled argument storage until the worker has completed.
- Numeric and boolean (`b`) arguments are copied into call-owned ABI-aligned storage before the worker starts.
- `ptr` arguments are borrowed; the caller must keep the pointed-to memory valid for the entire call.
- `str` and `cstr` backing storage is kept valid for the entire call as described above.
- Pointer/string results are borrowed by default. FFI does not guess whether the native function allocated them or which deallocator to use.
- Signature metadata must remain valid for the call duration. Either signature handles are pinned/refcounted while calls use them, or the call takes an immutable deep copy of the parsed descriptor.
- A Call Handle stores completion state and exactly one terminal result or error. Repeated wait observes the same terminal state.
- `ffi.close(call)` waits outside manager/registry locks. No registry lock may be held while waiting for the worker or executing external code.
- Manager shutdown must not destroy call state, signature metadata, symbol entries or library generations still referenced by running calls.

## Execution model

- FFI4 executes native functions on a dedicated worker thread per call (or an equivalent bounded worker mechanism that preserves independent Call Handle semantics).
- POSIX targets use pthreads; Windows uses the corresponding native thread API behind a platform abstraction.
- The worker calls the function using libffi's call interface (`ffi_prep_cif` / `ffi_call`) rather than handwritten per-platform ABI invocation code.
- libffi is the standard FFI call engine for supported native targets. Build integration and dependency detection must be explicit; unsupported targets must fail clearly rather than silently using an incompatible fallback.
- Do not use `pthread_cancel`, `TerminateThread`, asynchronous thread termination or equivalent mechanisms to stop arbitrary in-process native code.
- Existing FlatL task cancellation and worker shutdown contracts remain authoritative. FFI4 must integrate without creating a competing cancellation state machine.

## Error and result semantics to define before implementation

- Invalid/stale/wrong-kind numeric handles.
- Signature/argument count mismatch.
- FlatL value type mismatch and numeric range overflow (reject; do not silently truncate).
- Unsupported signature type or ABI mapping on the current platform.
- Native function completion versus native process crash/undefined behavior (in-process FFI cannot contain a segmentation fault or arbitrary memory corruption).
- How `ffi.wait()` exposes native return values, `void`, and call errors in FlatL.
- Whether `ffi.wait()` supports a timeout. A timeout may stop waiting but must not imply native execution stopped.
- Whether calls are one-shot and whether a completed Call Handle remains readable until explicitly closed (preferred: yes).
- Whether the runtime exposes a nonblocking status/poll API in FFI4 or defers it.

## Tests

- Correct calls for each supported scalar ABI type and return type, including `b`.
- Zero-argument and `void` functions.
- `str` passes exactly the logical bytes and does not expose a trailing NUL as payload; explicit length parameters remain ordinary caller-supplied arguments.
- `cstr` is always NUL-terminated during the call, including when source storage needs a temporary copy.
- Embedded NUL behavior: supported for `str`; C-string semantics for `cstr`.
- Argument count/type/range validation before starting native execution.
- Repeated `wait()` returns the same result/error.
- Closing a running call waits for completion and releases resources exactly once.
- Closing library/symbol handles after `start()` does not invalidate an active call.
- Concurrent close/start and close/wait races do not unload a library or free argument storage while native code is running.
- Reuse one Symbol Handle with different Signature Handles and one Signature Handle with different symbols.
- Existing FFI1 and FFI2 tests remain green.

## Explicit non-goals

- No forceful termination of in-process native calls.
- No process isolation or IPC (FFI5).
- No automatic length argument for `str`.
- No automatic C header parsing, struct layout inference, callbacks or variadic calls.
- No automatic freeing of pointers returned by native functions.
- No change to Native Modules, Native Executor, plugin host or existing task cancellation semantics.

## Open decisions before implementation

1. Confirm the exact `sX`/`uX` ABI meaning and target-width mapping.
2. Freeze the FlatL-facing `ffi.close()` behavior for each handle kind, and whether dedicated `ffi.closeSymbol()` / `ffi.closeSignature()` names are needed to avoid ambiguity.
3. Freeze `ffi.wait()` result/error representation in FlatL, including `void` and native error reporting.
4. Decide whether `ffi.wait(call, timeout)` is needed in FFI4; if present, timeout only limits waiting.
5. Decide whether FFI4 exposes `ffi.status(call)` / `ffi.done(call)` or keeps only blocking `wait()`.
6. Decide how string and pointer arguments are expressed in the `ffi.start()` argument list and how a `str` value is distinguished from a pointer value at runtime.
7. Confirm required libffi versions and build behavior on Termux, Ubuntu/WSL, MSYS2 UCRT64, Windows/MSVC and other supported targets.

