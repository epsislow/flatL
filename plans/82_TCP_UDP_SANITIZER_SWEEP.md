# TCP/UDP sanitizer sweep — archive 458

## Scope

This checkpoint validates the current TCP/UDP resolver, socket lifecycle, stress,
and deterministic UDP allocation-failure harnesses under GCC AddressSanitizer
and UndefinedBehaviorSanitizer. It is validation-only: no production transport,
runtime, native API, or test behavior was changed.

## Toolchain and runtime settings

The dedicated native harnesses were compiled with:

```text
-O0 -g0 -fsanitize=address,undefined -fno-omit-frame-pointer
```

They were executed with:

```text
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
```

The sanitizer configuration used a separate configuration-keyed object cache;
normal objects were not reused for sanitizer-linked harnesses.

## AddressSanitizer + UndefinedBehaviorSanitizer results

All of the following dedicated harnesses completed successfully with no ASan,
LeakSanitizer, or UBSan report:

- `flvm#115` — queued TCP resolver cancellation and runtime teardown.
- `flvm#116` — active TCP resolver cancellation and worker join.
- `flvm#117` — parallel active TCP resolver workers and repeated teardown.
- `flvm#123` — UDP resolver saturation, cancellation and teardown.
- `flvm#127` — UDP close races with writable callbacks and DNS resolution.
- `flvm#128` — UDP socket churn, parallel resolver work and lifecycle stress.
- `flvm#129` — UDP queued-send allocation fault recovery.
- `flvm#130` — UDP resolver-job allocation fault recovery.
- `flvm#131` — UDP pending-receive allocation fault recovery.
- `flvm#132` — UDP receive/error event construction allocation fault recovery.

## Normal-build regression

After the sanitizer runs, the ordinary (non-sanitized) build and test path was
rebuilt and exercised:

- `make -j2 all` — PASS.
- `make docs` — PASS (55 sections).
- `bin/run_tests 'flvm[115-132]' -e -v` — PASS (18/18; 1294 discovered).

The sanitizer build initially exceeded the outer command limit while compiling
with debug information. It was resumed using `-O0 -g0` and four parallel jobs;
all ten dedicated harnesses above then completed. The timed-out attempt is not
counted as a test result.

## Boundaries and remaining validation

- This is ASan/UBSan evidence for the ten named harnesses, not for every TCP/UDP
  test or the complete FlatL suite.
- ThreadSanitizer has not been run for this checkpoint.
- Windows/Winsock and Termux sanitizer runs remain unverified and should be
  performed on those target environments.
- Allocations internal to `flat_obj_build()` and the event broker are still not
  individually fault-injected by `flvm#132`.
