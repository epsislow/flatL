# TCP/UDP ThreadSanitizer sweep — archive 459

## Scope

This checkpoint adds focused ThreadSanitizer evidence for the TCP/UDP resolver,
concurrent sender, close-race, stress and deterministic UDP allocation-failure
harnesses. It is validation-only: no production transport, runtime, native API,
or test behavior was changed.

## Toolchain and runtime settings

Host toolchain: GCC 14.2.0.

The native harnesses were compiled and linked with:

```text
-Wall -Wextra -std=c11 -Iinclude -D_GNU_SOURCE
-O1 -g -fsanitize=thread -fno-omit-frame-pointer
```

The tests were executed with:

```text
TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1
```

The Makefile's configuration-keyed native object cache separated these objects
from the ordinary and ASan/UBSan builds. A small local detector smoke test with
an intentional data race confirmed that this host's TSan runtime reports races.
That smoke test was not added to the repository.

## Focused results

All twelve selected native harnesses passed with no ThreadSanitizer race report:

- `flvm#115` — queued TCP resolver cancellation and runtime teardown.
- `flvm#116` — active TCP resolver cancellation and worker join.
- `flvm#117` — parallel active TCP resolver workers and repeated teardown.
- `flvm#121` — runtime-owned UDP receive events and event-queue WAIT backpressure.
- `flvm#122` — concurrent UDP senders, per-producer ordering, queue isolation and close.
- `flvm#123` — UDP resolver saturation, cancellation and runtime teardown.
- `flvm#127` — UDP close races with writable callbacks and DNS resolution.
- `flvm#128` — UDP socket churn, parallel resolver work and lifecycle stress.
- `flvm#129` — UDP queued-send allocation fault recovery.
- `flvm#130` — UDP resolver-job allocation fault recovery.
- `flvm#131` — UDP pending-receive allocation fault recovery.
- `flvm#132` — UDP receive/error event construction allocation fault recovery.

Each harness was run as a separate focused `bin/run_tests` selection. Summary:

| Selection | Result |
|---|---:|
| `flvm[115-117]` | 3/3 PASS |
| `flvm[121-122]` | 2/2 PASS |
| `flvm[123]` | 1/1 PASS |
| `flvm[127-132]` | 6/6 PASS |
| **Total** | **12/12 PASS** |

## Exclusions and limitations

- TCP/UDP example compilation and native host demo execution (`flvm#118`,
  `#119`, `#124`, `#125`) are not part of this focused concurrency matrix. An
  exploratory contiguous `flvm[115-132]` run reached `flvm#119` and exceeded
  the outer command time limit; that run is not counted as a test result.
- The result is not proof that all TCP/UDP code is race-free. It covers only the
  twelve named native harnesses on this POSIX host.
- Termux and Windows/Winsock TSan validation remain open.
- The ordinary Termux run reported by the project maintainer for
  `flvm[115-132]` passed 13 tests with zero failures; that is separate from the
  host TSan result and uses the test runner's platform/category selection.

## Boundary

Validation and engineering documentation only. No production source, public
API, or test behavior changed in this checkpoint.
