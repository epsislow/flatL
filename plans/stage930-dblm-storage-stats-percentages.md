# Stage930 — DBLM storage capacity percentages

## Scope

Extend `dblm.storageStats(db)` with two derived fields:

- `usedPercent`: `100 - (freeMapBytes * 100 / mapSize)`.
- `freePercent`: `freeMapBytes * 100 / mapSize`.

The values are complementary and remain in `[0, 100]`. Because `freeMapBytes` is already clamped to zero when the page extent reaches/exceeds the configured map, `usedPercent` is capped at 100%. If `mapSize` is zero, both percentage fields are `null`. The values are estimates of LMDB page-extent usage, not live payload occupancy or a prediction that a write will fit.

No new LMDB calls or transaction are needed; the fields are derived from the existing snapshot. All previous fields and their meanings remain unchanged.

## Tests and examples

- Test #131 checks that both percentage fields are numeric, bounded to 0–100, and remain available after writes.
- Native and FLEditor `26_storage_stats.fl` examples display both percentages.
- `doc_src/natives/dblm.md` and generated documentation describe the fields and limitations.

## Validation

Record the exact build, focused test, and documentation results below before packaging.
