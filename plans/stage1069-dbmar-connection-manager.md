# Stage 1069 — Native DBMAR Connection Manager Foundation

## Status

**In progress — first isolation defect fixed; manager synchronization and generation-safe IDs remain pending.**

## Source baseline

Started from the complete Stage1068 archive (archive sequence 90).

## Implemented in this increment

### Prepared-statement bind-state ownership

`src/lib/flat_dbmar_runtime.c` previously stored all parameter bind buffers in the process-global array `g_stmt_bind[]`, indexed only by the statement slot number. Two independent `FlatDbmarRuntime` instances could therefore overwrite or clear each other's bind buffers when they allocated a statement in the same slot.

The bind-state allocation now belongs to each `FlatDbmarStatementEntry` through its private `bind_state` pointer:

- each prepared statement allocates its own bind storage;
- bind, parameter application, and cleanup resolve that storage through the owning statement;
- finalization, connection-close cleanup, and runtime destruction release the allocation;
- allocation failure closes the newly prepared statement and reports `dbmar.memory`;
- runtime initialization no longer clears process-global statement slots because no such shared storage remains.

The pointer is private implementation state; it does not change the FlatL `dbmar` language API or SQL semantics.

## Validation performed

- `gcc -std=c11 -Wall -Wextra ... -fsyntax-only src/lib/flat_dbmar_runtime.c` with the bundled Connector/C headers: passed.
- Full `make flvm dbmar=1 dbmar_compile=1` was attempted twice but did not complete within the available build window; therefore no full executable build or DBMAR integration test result is claimed for this increment.

## Remaining work in Stage1069

1. Add a regression test with two simultaneously live `FlatDbmarRuntime` instances, each preparing and binding a statement in the same slot, then interleave execution and cleanup.
2. Define and implement manager-owned per-connection serialization, including statement operations and close.
3. Define lifecycle transitions (`OPEN`, `CLOSING`, `CLOSED`) so close cannot race with an operation.
4. Replace manager-facing local 32-bit IDs with generation-safe opaque IDs while preserving the existing public DBMAR API internally.
5. Capture per-operation error data before releasing the connection serialization guard; do not use runtime-wide `last_error_*` as a concurrent response source.
6. Add tests for two runtimes, same-connection operation ordering, close races, statement ownership, and ID reuse/staleness.

## Explicit non-goals in this increment

- No HTTP listener or remote protocol handler.
- No WASM transport changes.
- No change to public `dbmar.open/close/exec/prepare/bind/step/...` behavior.
- No change to Connector/C linkage, DSN syntax, transaction behavior, or durability.
- No claim that the runtime is thread-safe yet. The bind-state isolation fix prevents cross-runtime memory ownership collisions, but concurrent calls against one runtime remain unsupported until manager serialization is implemented.

## Manager boundary increment (revision 3)

The first manager boundary now exists in `include/flat_dbmar_manager.h` and `src/lib/flat_dbmar_manager.c`. It owns one runtime, assigns opaque 64-bit slot+generation IDs, and serializes open/close/exec with a manager mutex. Generation exhaustion retires a slot instead of wrapping. Only open/close/exec are currently routed through this boundary; prepared-statement APIs remain a required follow-up. The single mutex is intentionally coarse and serializes independent connections until correctness tests justify finer-grained locking.
