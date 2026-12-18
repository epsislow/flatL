# Stage 1068 — DBMAR Remote Protocol and Runtime Audit

## Status

**Contract defined; runtime audit completed; no DBMAR runtime behavior changed.**

## Deliverables

- `docs/dbmar-remote-protocol-v1.md` defines the HTTP/JSON request and response envelopes, scalar encoding, operation mapping, authorization/ownership, ordering, transaction continuity, uncertainty, limits, errors, and versioning.
- `test/dbmar/remote-protocol-v1/vectors.json` contains canonical envelope examples for success, SQL failure, and a large signed integer value.

## Runtime audit findings from Stage1067 source

### A. Fixed capacities are compile-time constants

`include/flat_dbmar_runtime.h` currently defines:

- `FLAT_DBMAR_MAX_CONNECTIONS = 64` per `FlatDbmarRuntime` instance;
- `FLAT_DBMAR_MAX_STATEMENTS = 128` per runtime instance;
- `FLAT_DBMAR_MAX_PARAMS = 256` per statement.

These are local runtime capacities, not a suitable implicit server-wide policy. Stage1069 must define manager-level limits explicitly and report capacity failures distinctly. The current statement capacity is shared across all connections within one runtime instance.

### B. Prepared-statement bind storage is process-global

`src/lib/flat_dbmar_runtime.c` declares `static FlatDbmarStmtBindState g_stmt_bind[FLAT_DBMAR_MAX_STATEMENTS]`. Bind state is indexed by a statement's runtime slot, not by runtime instance. `flat_dbmar_runtime_init()` clears every global slot, and statement cleanup also clears the corresponding global slot.

**Impact:** two `FlatDbmarRuntime` instances in one process can overwrite or clear each other's parameter buffers when their statements occupy the same slot. Concurrent runtimes are therefore unsafe even before considering HTTP request concurrency. Stage1069 must move bind state into runtime/statement-owned storage or otherwise provide collision-free ownership; a global mutex alone would serialize access but would not fix simultaneous live statements sharing a slot.

### C. Runtime data structures have no internal synchronization

The public runtime functions directly search and mutate `entries[]`, `statements[]`, `next_id`, `next_statement_id`, and statement state. There is no runtime mutex around these operations. The runtime's `last_error_*` fields are also shared mutable state.

**Impact:** concurrent calls against one runtime can race in allocation, lookup, bind/step/finalize, close, and error reporting. Stage1069 must introduce explicit synchronization at the manager boundary and define a single lock/serialization policy for every operation on a given `dbid`.

### D. IDs are 32-bit counters local to one runtime

`FlatDbmarRuntime` stores `next_id` and `next_statement_id` as `uint32_t`; both start at 1 and increment. They are not globally unique, generation-safe, or session-scoped. The remote protocol therefore treats IDs as opaque wire strings and requires Stage1069's manager to generate IDs that cannot be confused across clients, closed/reopened handles, or service lifetime.

### E. Connection close and statement cleanup are runtime responsibilities today

`flat_dbmar_runtime_destroy()` finalizes occupied statements then closes open connections. `flat_dbmar_close()` and statement finalization manipulate the same arrays directly. Stage1069 must ensure manager lifecycle states prevent new operations while close/cleanup is in progress, and must define cleanup ordering for statements attached to a connection.

### F. Error state is runtime-wide

The runtime stores only one `last_error_message`, `last_error_code`, and `last_error_valid`. Some operations copy diagnostics into caller buffers, but shared `last_error_*` state cannot safely represent concurrent independent requests. The manager/protocol boundary must capture errors per operation before releasing that connection's serialization guard.

## Stage1069 prerequisites

1. Eliminate process-global statement bind-state indexing and make bind memory belong to a runtime statement.
2. Add a manager-owned synchronization model; serialize all operations for one connection, including statement operations and close.
3. Make connection and statement identifiers generation-safe and scoped to authenticated owner/session.
4. Add explicit lifecycle states (`OPEN`, `CLOSING`, `CLOSED`) and safe close ordering.
5. Capture per-operation error data; do not expose mutable runtime-wide last-error state as a concurrent response source.
6. Decide whether the native runtime remains one instance per manager or is refactored to independent per-connection contexts. Document capacity accounting and test at least two simultaneously live runtimes.

## Scope boundary

Stage1068 adds protocol/audit documentation and test vectors only. It does not modify the existing native DBMAR API, runtime implementation, Makefiles, connector linkage, SQL semantics, or WASM behavior. No claim is made that the remote protocol is implemented or that concurrent remote connections are already safe.
