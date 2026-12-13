# Stage916 — DBLM LMDB map-size options design

## Status

Design checkpoint only. No runtime source, public API, defaults, or tests are changed in this stage.

## Baseline verified in Stage915

- The public native API is currently `dblm.open(path)`. `flat_native_dblm_open()` accepts exactly one argument and forwards only the path to `flat_dblm_open()`.
- `flat_dblm_open()` calls `mdb_env_create()`, sets `maxreaders=256` and `maxdbs=256`, and then calls `mdb_env_open()`. It does not configure the map size.
- The bundled LMDB implementation defines `DEFAULT_MAPSIZE` as 1,048,576 bytes (1 MiB) for a new environment. The comment in `mdb.c` explicitly says applications should set the size.
- Existing environments persist `mm_mapsize`. When no explicit map size is configured on the `MDB_env`, LMDB adopts the persisted size while opening.
- `mdb_env_set_mapsize()` is documented to be called after `mdb_env_create()` and before `mdb_env_open()`, or later only when no transactions are active. A larger map size is persisted to other processes after a write transaction commits. LMDB only persists increases.
- The `mdb_env_set_mapsize()` implementation also supports applying a larger size after `mdb_env_open()` and before DBLM starts its first transaction. This gives DBLM a safe place to preserve the persisted size of existing environments and then apply an explicit increase.
- DBLM maintains a process-wide registry keyed by canonical environment path. Repeated opens of the same path reuse the already-published `MDB_env`; therefore per-open map-size options must be checked against the already-open environment rather than silently ignored.

## Proposed public API

Extend the existing call compatibly:

```flat
 db = dblm.open('inventory.lmdb')
 db = dblm.open('inventory.lmdb', { mapSize: 268435456 })
```

- The second argument is optional and must be an object when supplied.
- `mapSize` is an integer byte count represented as a FlatL NUMBER.
- Unknown option names, non-numeric values, fractional values, zero, negative values, and values outside the supported platform/LMDB size range are rejected with a stable `dblm.open.options` / `dblm.open.map_size` error family.
- `mapSize` is a requested minimum capacity, not a hard cap on database file growth and not a promise that the filesystem has that much free space.
- Keep `dblm.open(path)` source-compatible. With no option, existing databases continue using their persisted map size; a new database retains LMDB's current default until a project-level default is deliberately chosen in a separate decision.

## Map-size application semantics

1. Create the `MDB_env` and configure the existing reader/DBI limits.
2. Open the environment without forcing a map size, allowing LMDB to load the persisted map size for an existing database.
3. Before opening any transaction, query the current map size with `mdb_env_info()`.
4. If `mapSize` is absent, leave the current map size unchanged.
5. If `mapSize` is greater than the current map size, call `mdb_env_set_mapsize()` before the first transaction. This also raises the capacity of a newly created environment beyond LMDB's 1 MiB default.
6. If `mapSize` is smaller than the current map size, reject it rather than silently shrinking an existing environment. Shrinking can discard reserved growth headroom and has no value for the stated use case. LMDB's own lower-bound behavior is not a substitute for a stable DBLM contract.
7. If the requested size is equal to the current size, continue without remapping.
8. The first successful write transaction will persist a map-size increase according to LMDB's documented behavior.

This policy deliberately implements explicit capacity selection and growth at open time only. It does not add automatic growth/retry after `MDB_MAP_FULL`.

## Process-wide registry and repeated opens

- When the canonical path is already open in this process, inspect the active environment's actual map size.
- An omitted `mapSize` reuses the active environment unchanged.
- An explicit `mapSize` equal to the active size is accepted.
- An explicit `mapSize` smaller than the active size is rejected.
- An explicit `mapSize` larger than the active size is rejected with a clear `dblm.open.map_size_busy` / configuration-conflict error in this stage. DBLM must not remap an environment that may have active transactions/cursors or be concurrently used by other handles.
- The caller can close all handles and reopen the environment with the larger option to apply the increase safely.
- This avoids a race in which one handle changes the address mapping underneath another handle.

## Cross-process considerations

- LMDB persists map-size increases only after a write transaction commits. Another process can observe a larger persisted map and receive `MDB_MAP_RESIZED` when beginning a transaction with an old mapping.
- This stage will not add an automatic `MDB_MAP_RESIZED` recovery loop. The runtime's cross-process policy must be handled separately and must ensure no transaction is active before adopting a new map size.
- The option is not a filesystem quota. Disk exhaustion, address-space exhaustion, and platform-specific mapping limits can still cause LMDB or OS errors.

## Platform and numeric constraints

- Validate conversion from FlatL NUMBER without overflow or precision loss. Since FlatL NUMBER is a double, accept only integral values exactly representable in the supported integer range.
- Check the target `mdb_size_t` width and `SIZE_MAX` before conversion.
- Validate against LMDB page-size rounding and platform mapping constraints; do not silently wrap or truncate.
- Do not hard-code a universal maximum until Native 32-bit, Native 64-bit, Windows, and Emscripten/WASM constraints are confirmed.
- `mapSize` is measured in bytes. Documentation examples should use explicit byte values and optionally show MiB conversion in prose.

## Tests required for the implementation stage

1. `dblm.open(path)` remains backward-compatible.
2. Opening a new environment with an explicit larger `mapSize` allows writes that exceed the bundled 1 MiB default.
3. Close and reopen without an option; verify the persisted larger capacity is retained.
4. Close and reopen with the same `mapSize`; verify success.
5. Reopen with a smaller `mapSize`; verify a deterministic validation error and no environment damage.
6. Open the same canonical path twice with omitted/equal options; verify shared-environment behavior remains unchanged.
7. Open the same path again with a conflicting smaller/larger option; verify the documented deterministic conflict behavior.
8. Reject malformed options, unknown keys, non-integer values, zero, negative values, and out-of-range values.
9. Verify failed open/configuration leaves no leaked registry reservation, environment, or handle slot.
10. Run targeted DBLM tests through `bin/run_tests`; do not run the full suite by default.

## Documentation and example requirements

- Update the Native `dblm` API reference with the optional second argument and exact option semantics.
- Add a runnable example showing a new environment opened with an explicit `mapSize`, followed by close/reopen.
- Keep the matching FLEditor example/docs synchronized where DBLM Native API docs are mirrored.

## Explicit non-goals

- No automatic map growth after `MDB_MAP_FULL`.
- No change to LMDB durability flags.
- No change to planner memory budgets or JSON_QUERY wildcard behavior.
- No default map-size increase until a separate default-size decision is made with Native/WASM/platform constraints in hand.
- No runtime resizing while an environment is already published in the process-wide registry.

## Decision for the next implementation stage

Implement the optional `mapSize` open option using the monotonic, open-time-only policy above. Before coding, confirm the platform maximum supported by this repository's Native and WASM targets and whether a project-level default should be selected; absent that decision, preserve the current default for calls without options.

## Stage917 implementation outcome

The design was implemented in Stage917. The public signature is now `dblm.open(path, options?)` with `mapSize` in bytes. Native validation uses the exact FlatL NUMBER integer range and target `SIZE_MAX`; the runtime applies a requested increase after opening the LMDB environment and before its first transaction. Existing/persisted capacity is never shrunk. Shared in-process environments reject a larger requested size with `dblm.open.map_size_busy` and accept a repeated matching option. Targeted Native tests #94–103 and compatibility/concurrency tests #1 and #78 passed. See `plans/stage917-dblm-lmdb-map-size-options-implementation.md` for files, test commands, results, and the WASM validation limitation.
