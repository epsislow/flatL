# Stage 1069 — Native DBMAR Connection Manager Progress

## Status

**In progress — statement bind-state ownership and wrap-safe runtime-local ID allocation implemented. Manager synchronization and lifecycle coordination remain pending.**

## Increment 1: statement-owned bind state

The process-global statement bind array was removed. Each `FlatDbmarStatementEntry` owns its parameter binding state, which is released when the statement is finalized, its connection is closed, or the runtime is destroyed. This prevents separate runtime instances using the same statement slot from overwriting one another's parameter buffers.

## Increment 2: wrap-safe runtime-local handles

Connection and statement IDs remain `uint32_t` runtime-local handles for compatibility with the existing DBMAR API. Allocation now scans live slots before choosing an ID, skips zero, and handles counter wrap-around without assigning an ID already held by a live entry. Allocation failure is reported distinctly and cleans up the just-created Connector/C object.

This is a local stale-handle safeguard, not the final remote identity design. The Connection Manager must still wrap these IDs in generation-safe, owner/session-scoped identifiers as required by the Stage1067 architecture and Stage1068 protocol.

## Verification

- `cc -std=c11 -DFLAT_WITH_DBMAR=1 -Iinclude $(pkg-config --cflags libmariadb) -Wall -Wextra -Werror -fsyntax-only src/lib/flat_dbmar_runtime.c` — passed.
- `make flvm dbmar=1 dbmar_compile=1` — attempted twice; both attempts exceeded the available 120-second command window while compiling/linking the full target. No successful full build is claimed.
- DBMAR integration tests were not run in this environment.

## Remaining Stage1069 work

1. Introduce a manager API that owns runtimes and opaque generation-safe external IDs.
2. Add per-connection operation serialization and safe close-vs-in-flight operation coordination.
3. Define and test statement ownership validation at the manager boundary.
4. Capture operation-local errors before releasing the serialization guard.
5. Add native tests for two simultaneous runtimes, ID wrap-around, stale handles, cross-connection statement misuse, and close races.
