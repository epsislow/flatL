# Stage917 — DBLM LMDB map-size options implementation

## Status

Implemented the optional `mapSize` open option. Native targeted tests pass. The WASM build was not run in this environment because `emcc` is unavailable.

## Public API

The Native DBLM open call is now:

```flat
 db = dblm.open('inventory.lmdb')
 db = dblm.open('inventory.lmdb', {mapSize: 268435456})
```

- The second argument is optional and must be an object.
- `mapSize` is the only supported property and is expressed in bytes.
- The value must be positive, integral, exactly representable by FlatL NUMBER (maximum `9007199254740991`), and fit the target's `SIZE_MAX` / LMDB `mdb_size_t`.
- Unknown keys, more than one option, non-object options, non-numeric values, zero, negative, fractional and out-of-range values are rejected as `dblm.open.options`.
- `dblm.open(path)` remains source-compatible and preserves LMDB's existing default for new environments.

## Runtime behavior

- DBLM opens LMDB without forcing a map size first, allowing LMDB to load the persisted map size of an existing environment.
- DBLM calls `mdb_env_info()` after `mdb_env_open()` and before starting its initialization transaction.
- If the requested map size is larger, DBLM calls `mdb_env_set_mapsize()` before any transaction is active.
- If the requested size is smaller than the current map size, open fails with `dblm.open.map_size`; DBLM never silently shrinks an environment.
- If the requested size matches the active size, open succeeds.
- The process-wide environment registry records both the active LMDB map size and the explicit requested size. Repeated opens with the same explicit option succeed, including a request whose actual mapping was rounded by LMDB.
- When the environment is already published/shared, a smaller request fails with `dblm.open.map_size`, while a larger request fails with `dblm.open.map_size_busy`. DBLM does not remap an environment that other handles may be using.
- A successful DBLM initialization transaction commits after the requested capacity is applied, allowing LMDB to persist the map-size increase under its normal rules.
- No automatic growth/retry is added for `MDB_MAP_FULL`; cross-process `MDB_MAP_RESIZED` recovery remains out of scope.

## Implementation files

- `include/flat_dblm_runtime.h`: add the requested map-size argument to the runtime open API.
- `src/lib/mod_dblm.c`: parse and validate the optional options object.
- `src/lib/flat_dblm_runtime.c`: apply map-size changes before the first transaction and enforce shared-registry compatibility.
- `src/lib/native_registry.c`: update the exposed native signature.
- `test/cases/dblm/094_map_size_configured_persists/` through `103_map_size_negative_rejected/`: add coverage for large writes, persistence, shrink rejection, shared environment conflicts, option validation and numeric range.
- `examples/dblm/22_map_size_options.fl` and its FLEditor mirror.
- `doc_src/natives/dblm.md` and regenerated `docs/doc_site/js/doc-data.js`.

## Validation performed

Build:

```sh
make -j2 flc flvm run_tests
make -j2 flvm
```

The first build invocation reached its command timeout while compiling `flvm`; the follow-up `make -j2 flvm` completed successfully. Existing unrelated warnings in `mod_dbsl.c` and bundled LMDB were emitted.

Targeted tests:

```sh
bin/run_tests 'dblm[94-103]' -v -e -b -c
bin/run_tests 'dblm[1,78,94-100]' -v -e -b -c
```

Results:
- `dblm[94-103]`: Passed 10, Failed 0.
- Compatibility/concurrency selection `dblm[1,78,94-100]`: Passed 9, Failed 0.
- `make docs`: passed; 89 documentation sections generated.
- `node --check docs/doc_site/js/doc-data.js`: passed.

The 2 MiB value in test #94 is written with an explicitly configured 8 MiB map, then read after closing and reopening without options. The same 8 MiB option is also accepted on a later reopen.

## Platform boundary

The implementation validates against the target's `SIZE_MAX`, which is the width of the bundled LMDB `mdb_size_t` in the normal build, and the exact integer range of FlatL NUMBER. This avoids a hard-coded 32-bit/64-bit maximum. Native compilation and tests were performed on the current Linux environment. No claim is made for WASM validation in this stage because the Emscripten compiler was unavailable.

## Non-goals retained

- No default map-size increase.
- No automatic map growth after `MDB_MAP_FULL`.
- No resizing of an already shared process-wide environment.
- No cross-process map-resized recovery loop.
- No changes to planner budgets or JSON_QUERY wildcard behavior.
