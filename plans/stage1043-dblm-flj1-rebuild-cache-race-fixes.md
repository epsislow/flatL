# Stage1043 — DBLM FLJ1 Rebuild Replay and Catalog Cache Synchronization Fixes

## Scope

Fix the format-1 online index-rebuild replay inconsistency, protect the shared
catalog-cache lease fields, make catalog-cache diagnostic counters thread-safe,
and clarify the reserved `jsonFormat:2` direction. Do not change the FLJ1 wire
format, ordinary `dblm.set()` / `dblm.get()` semantics, LMDB durability,
autocommit behavior, or allocator strategy.

## Runtime changes

- Online rebuild journals continue to store the latest new value as JSON text,
  as specified since Stage1021. During REPLAY, `jsonFormat:1` now strictly
  parses that journal JSON, encodes it to FLJ1, extracts index keys from the
  FLJ1 storage representation, and writes FLJ1 bytes into the rebuild source
  DBI. Format 0 keeps the historical JSON-text replay path.
- The rebuild source DBI therefore keeps the same selected storage format as
  the primary DBI throughout SCAN and every REPLAY pass. Repeated updates to a
  key no longer turn a format-1 source record into JSON text before a later
  replay reads it as FLJ1.
- `FlatDblmGlobalEnv.catalog_lease_version`, `catalog_lease_epoch`, and
  `catalog_lease_generation` are now read, acquired, replaced, and dropped
  under `dblm_lock()`. A separate caller reference is acquired while the
  lease pointer is protected; cache loading remains outside the global lock.
- Catalog-cache diagnostics (`hits`, `misses`, registry hit/miss time) and the
  take/reset operation are synchronized by the catalog-cache mutex. Diagnostic
  synchronization is only used when profiling is enabled for increments;
  ordinary cache lookup behavior is unchanged.
- Documentation now clarifies that `jsonFormat:2` is accepted/persisted but
  has no value codec yet and `dblm.set()` rejects writes. The future design is
  schema-based object storage reusing already compiled FlatL `<schemas>`
  definitions through separate APIs: `dblm.addObjDef(db, defName,
  "<schema-name>")`, `dblm.setObj()`, `dblm.getObj()`, and `dblm.delObj()`.
  The schema reference is a name lookup, not a schema body; DBLM is intended to
  resolve the compiled FlatL definition and persist its metadata. The first
  key segment is intended to identify the registered DBLM object definition.
  These APIs and format-2 storage are design intent only, not implemented by
  this stage.

## Tests

- Added DBLM case #242. It scans an online index rebuild over FLJ1 records,
  replays an update, updates the same key again, forces another replay, then
  verifies the final unique-index posting and `indexCheck()` integrity.
- Extended the standalone catalog-cache registry test with 16 concurrent
  threads performing 20,000 cache hits each while diagnostics are enabled; the
  final hit counter must equal 320,000 exactly.

## Validation performed

- `make -j2 CC=clang bin/flvm`: passed; one existing vendored LMDB unused-
  parameter warning remains.
- GCC `-Wall -Wextra -Werror -fsyntax-only` for
  `flat_dblm_runtime.c` and `flat_dblm_catalog_cache.c`: passed.
- `make test-dblm-catalog-cache-registry`: passed 10/10, including the new
  concurrent diagnostic-counter test.
- `bin/run_tests 'dblm[242]' -v -e -o`: passed 1/1.
- `bin/run_tests 'dblm[112,224,225,240,241,242]' -v -e -o`: passed 6/6.
- `bin/run_tests 'dblm[219]' -v -e -o`: passed 1/1.
- `bin/run_tests 'dblm[213,216,224,225,240,241,242]' -v -e -o`: passed 7/7.
- One broader combined invocation including #219 exceeded its command time
  limit after #216; #219 was then run independently and passed. No full DBLM
  suite pass is claimed.
