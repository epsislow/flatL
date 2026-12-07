# Archive 706 — Runtime integration of Core Shutdown Coordinator

## Scope

Connect the Core coordinator to `FlatRuntime` and migrate the existing raw TCP/UDP runtime-wide close operation into a single registered participant.

## Implementation

- `FlatRuntime` owns one `FlatShutdownCoordinator` for its entire lifetime.
- Runtime creation allocates the coordinator and registers `raw-transport` in phase 10.
- The participant request callback closes runtime-owned TCP peers/listeners and UDP sockets through existing runtime adapters. It does not destroy adapter objects; normal runtime destruction remains responsible for adapter teardown.
- CANCEL marks tasks and changes lifecycle under `scheduler_mutex`, then invokes coordinator begin/poll after releasing that mutex. This is required because close operations publish socket lifecycle events back into the runtime.
- DRAIN behavior is unchanged.
- Coordinator registry memory is destroyed only after `flat_runtime_destroy()` has established that the runtime has no active work.

## Dependency direction

`flat_runtime.c` depends on the generic Core coordinator contract. The coordinator does not include or call TCP/UDP module APIs. The registered callback is the adapter boundary, so no TCP-to-UDP or native-to-native dependency is introduced.

## Current limitation

The first migrated participant groups raw TCP and UDP cleanup because both operations are currently synchronous close-all APIs. Its poll therefore completes immediately. Future asynchronous native participants will use independent registrations and return PENDING until their own cleanup is complete. This archive does not yet migrate HTTP, virtual transports, WebSocket, DNS, MQ, or tunnel resources.

## Verification

- `sh test/core/shutdown_coordinator_smoke.sh`
- `make -j2`
- `bin/run_tests flvm[41]`

The full test suite was not run.
