# FFI VM tests

The VM-level suite is enabled with `make ffi=1 test-ffi-vm`. The target builds
`fixture.c` using the platform library format and passes its path to FlatL through
the `FLAT_FFI_TEST_LIBRARY` process environment variable. The test programs read
that value with `env.get()`; they do not hardcode `.so`, `.dll`, or `.dylib`.

Fixture names are `libflat_ffi_test.so` on Linux/Android, `flat_ffi_test.dll`
on Windows, and `libflat_ffi_test.dylib` on macOS.

Coverage currently includes:
- `s32` arguments/results and repeatable `ffi.wait()`;
- `u32`, `b`, and `f64` scalar ABI conversions;
- `str` as one pointer argument with an explicit length supplied separately;
- `cstr` as one NUL-terminated pointer argument;
- `ptr` arguments;
- `sX` and `uX` native-width integer arguments/results;
- call-owned library pinning after the public symbol and library handles close.

The fixture target selects the platform-specific shared-library format. Actual
Windows and macOS execution still requires validation on those platforms.

FFI9 adds:
- closing a signature immediately after `ffi.start()` while the asynchronous call
  is still in flight; the call must remain valid because its ABI call frame is
  prepared and owned by the call handle;
- standalone runtime checks for invalid signature text, independent signature
  IDs, repeated/stale signature close, invalid library/symbol/call handles, and
  cleanup after failed operations.

Run the runtime-level regression with `make ffi=1 test-ffi-runtime`.

FFI12 adds fixed-width integer boundary round-trips (`s16`, `u16`, `s32`,
`u32`, `s64`, `u64`) and native-width `intptr_t` / `uintptr_t` boundary checks.
The VM conversion layer rejects `sX` / `uX` inputs outside the current process
pointer width rather than silently narrowing them.

FFI13 adds `mod_ffi#8` for opaque C structure pointers. C allocates and owns a
private record, FlatL passes its address through the existing `ptr` type to
independent accessors, then calls the C destructor. No C struct is passed or
returned by value; aggregate ABI descriptors remain out of scope.

FFI14 adds ELF/Linux/Android exported-symbol discovery through
`ffi.exports(lib)`, `ffi.symbolInfo(lib, name)`, `ffi.find(lib, pattern)`,
and `ffi.hasSymbol(lib, name)`. Discovery is metadata-only: it does not call
symbols or infer signatures. Results use string fields `name`, `kind`,
`address` (hexadecimal), and `size` (decimal). `mod_ffi#9` covers function and
global-object entries, exact lookup, missing-symbol detection, and substring
filtering. PE and Mach-O enumeration are not implemented in this stage.

FFI15 adds `mod_ffi#10` for symbol-handle lifetime guarantees: two opens of
one library generation produce independent public library handles; two
resolved symbols pin the generation independently; closing one symbol and all
library handles must not invalidate the other symbol, which remains callable
until its own symbol handle is closed.


FFI15 also adds `mod_ffi#11` for generation isolation across reopen: a symbol
from a retired generation remains callable while the same library path is
reopened into a new generation. Both symbol handles are called after their
public library handles have closed, then released independently.

FFI15-v3 extends the standalone Library Manager regression with synchronized
race tests for `symbol_pin()` versus `symbol_close()` plus `library_close()`,
and for `symbol_open()` versus `library_close()`. Each race accepts only the
mutex-serialized outcomes: either the pin/open wins and owns the generation
until released, or close wins and the operation fails with no leaked handles
or pins. The tests repeat each interleaving 96 times and verify manager counters
return to zero after every iteration.

Documentation: `doc_src/natives/ffi.md` (published in the offline documentation viewer via `doc_src/index.json`).


FFI15-v4 hardens call-handle result retrieval: `ffi.wait()` now obtains the
call result and its declared result type while holding one retained call-handle
reference. This prevents a concurrent `ffi.close()` from removing the handle
between result retrieval and type lookup. The standalone
`make ffi=1 test-ffi-call-races` regression runs several waiters against a
slow native fixture while another thread closes the call handle; successful
waiters must all observe the same result and type, while waiters that lose the
lookup race must receive the ordinary unknown-handle error. The close operation
must wait for the worker and any active waiters before releasing the call.


FFI15-v5 adds an end-to-end race regression for `ffi.start()` against
`ffi.closeSymbol()` and `ffi.closeLibrary()`. Across 96 synchronized rounds,
start must either acquire its own generation pin and complete the delayed
native call successfully, or fail with the normal closed-symbol error if
closure wins. Every round checks that no generation, public handle, or active
pin remains afterward. Run with `make ffi=1 test-ffi-start-close-races`.


FFI15-v6 adds a teardown-order regression: a delayed native call is active when
`flat_ffi_call_manager_destroy()` is invoked, while its Symbol Handle and public
Library Handle remain open. Call-manager destruction must wait for the worker
and release its generation pin; only then is the Library Manager destroyed.
The test checks that teardown blocks long enough for the delayed fixture to
finish. Run with `make ffi=1 test-ffi-destroy-active`. The caller must quiesce
external API entry during manager destruction; concurrent calls into a manager
being destroyed are outside the contract.

All cases declare `mods = "ffi"` in `case.toml`. The general test runner
skips them automatically when `flvm --mods` does not include `ffi`; no
FFI-specific skip code is needed.


FFI16-v23 extends `make ffi=1 test-ffi-call` with runtime activity admission
and lease accounting. A rejected acquire must fail `ffi.start()` before a
worker is launched and must not invoke release. Two accepted calls must each
acquire a distinct lease and release it exactly once after the native function
returns, including when their public Symbol and Library handles have already
been closed. The test verifies that no lease remains outstanding.


FFI16-v30 adds `mod_ffi#12`: a C worker invokes a `void(s32, f64)` callback;
the trampoline publishes a copied argument list through the existing runtime
event broker, and `task.spawnFor(callback, 'ffi', 'callback', #handler)` runs
the FlatL handler on the scheduler. The callback handle is the event source ID;
`ffi.callbackCode()` exposes the C function pointer and `ffi.closeCallback()`
cancels its subscriptions before releasing the closure.
