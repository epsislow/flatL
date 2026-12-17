# Stage1058 – DBLM Index Consistency

## Scope

Add focused runtime coverage for format-1 multi-value secondary-index maintenance. No production implementation, public API, FLJ1 format, transaction semantics, durability, or performance behavior is changed.

## Existing coverage reviewed

- #79 covers basic multi-value extraction, duplicate values within one record, values shared across records, non-scalar array members, delete, rebuild, and a non-unique index.
- #185/#186 cover larger multi-value extraction and deduplication.
- #224 covers format-1 scalar and array indexes with full `set()` updates, deletion, and rebuild.
- #238 covers format-1 text `setPath()` array append/prepend and deletion.
- #255 covers `setVal()` / `setPathVal()` index maintenance for scalar and array-valued fields, but does not exercise a detailed sequence of array-element mutations with postings shared across records.
- #257–#262 cover format-1 unique scalar indexes and transaction behavior.

## Added tests

### #263 – format-1 multi-value index updates

- Index a multi-value array containing duplicate scalars, `null`, an object, and a nested array.
- Verify only distinct scalar values are indexed.
- Verify a value shared by two records has two postings.
- Mutate array elements using `setPathVal()` append, prepend, and numeric replacement.
- Replace the whole indexed array with `setPathVal()`.
- Replace the full document with `setVal()`.
- Verify shared postings survive updates to one record and stale postings disappear.
- Run `indexCheck()` after each mutation phase.

### #264 – format-1 unique multi-value conflict

- Build a unique multi-value index where one record repeats the same value.
- Verify same-record duplicates are deduplicated and index build succeeds.
- Attempt to add a value owned by another record through `setPathVal()` and expect `dblm.index.unique`.

## Validation

Run in Termux:

```sh
bin/run_tests 'dblm[263-264]' -v -o
bin/run_tests dblm -v -o
```
