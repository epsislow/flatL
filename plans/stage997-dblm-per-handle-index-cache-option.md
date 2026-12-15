# Stage997 — DBLM Per-Handle Catalog Cache Option

## Goal

Expose the Stage993/994 process-local immutable catalog cache as an opt-in
policy on each `dblm.open()` handle, without making it an environment-wide
setting.

## Public API

```flatl
db_cached = dblm.open('store', {indexCache: 1})
db_uncached = dblm.open('store', {indexCache: 0})
```

- `indexCache` accepts numeric `0` or `1`.
- Omitted `indexCache` defaults to `1`, preserving Stage994 behavior.
- The setting is local to the returned DBLM handle. It is not persisted and
  does not participate in shared-environment compatibility checks.
- Two handles for the same canonical LMDB path may use different settings
  concurrently; this must not produce mismatch or busy errors.
- Existing environment-wide options such as Key Tags mode, numeric index mode,
  query budgets, and rebuild journal limits retain their existing semantics.

## Runtime semantics

- Autocommit `set` and `del` select the catalog-definition lookup strategy
  using the invoking database handle's setting.
- With `indexCache: 1`, the operation reads epoch/generation from its own LMDB
  transaction snapshot and acquires the immutable registry version keyed by
  environment identity + epoch + generation.
- With `indexCache: 0`, the operation decodes catalog definitions directly
  from that same LMDB transaction snapshot and does not acquire or populate
  the global immutable catalog cache.
- The switch changes only decoded catalog-definition reuse. It does not disable
  the separate shared DBI-handle registry or other DBLM caches.
- Explicit transactions always use the Stage897 transaction-local catalog
  snapshot cache, whether the originating database handle has `indexCache: 0`
  or `indexCache: 1`.
- Existing C callers of `flat_dblm_open_ex()` remain source-compatible and
  receive the default-enabled policy. The native FlatL API uses an extended
  entry point to pass the per-handle option.

## Tests

- Added case #217, opening two handles on one environment with opposite
  `indexCache` settings.
- Verify that a schema generation change is consumed correctly by both
  handles and that autocommit set/delete maintain the same secondary index.
- Verify an explicit write transaction created from the `indexCache: 0`
  handle uses its Stage897 transaction-local cache and rolls back correctly.
- Existing case #216 continues to cover omitted-option default behavior and
  generation changes across handles.
- GCC syntax-only checks passed for `src/lib/flat_dblm_runtime.c` and
  `src/lib/mod_dblm.c`.
- Reduced native build of `flvm`, `flc`, and the List plugin succeeded.
- Manual native execution: #216 passed; #217 passed.
- Full Termux suite remains pending Stage997 integration validation.

## Scope boundaries

- No query/read-path catalog cache integration.
- No cache statistics API.
- No change to Stage992 epoch/generation publication or Stage993 registry
  ownership/retirement.
- No LMDB persistence format, transaction batching, `noSync`, durability,
  DBI DROP policy, or query semantics changes.
- The 500,000-record / 25,000-autocommit-update comparison is deferred to
  Stage998. It must compare both policies using identical data and verify
  index consistency before reporting timings.
