# Stage931 — DBLM storage statistics FLEditor discovery

## Scope

Finish the Stage930 FLEditor documentation/example integration for
`dblm.storageStats()`:

- Add `dblm/26_storage_stats.fl` to the curated FLEditor example manifest so it
  appears in the example picker.
- Update the FLEditor examples index and DBLM README to describe
  `usedPercent` and `freePercent`, including the distinction between page
  extent and live payload occupancy.
- Add a focused Node smoke test that checks the public API documentation,
  native registry signature, source/mirror parity, README wording and manifest
  discovery.

No runtime behavior, LMDB semantics, or public API signatures change in this
stage. DBLM environment directories remain runtime filesystem data in
FLEditor; IndexedDB persistence/export is not introduced. Cross-process map
resize/adoption remains out of scope.

## Validation

- `make fleditor-dblm-docs-smoke`
- `make fleditor-examples-smoke`
- JSON parse and `node --check` for the modified JavaScript test.
