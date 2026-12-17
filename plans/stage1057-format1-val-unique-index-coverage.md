# Stage1057 — Format-1 Val API Unique Index Coverage

## Scope

Add regression coverage for `jsonFormat:1` `setVal()` and `setPathVal()` when READY secondary indexes are defined with `unique=true`. No production implementation or public API changes are intended.

## Existing implementation reviewed

Both `setVal()` and `setPathVal()` encode the updated value as FLJ1 and route the mutation through `flat_dblm_set_flj1()`. That shared writer calls `dblm_index_update_record_ex()` before writing the primary record. The index update extracts old/new index values, checks each new unique value with `mdb_get()`, and rejects a value already owned by a different primary key (`MDB_KEYEXIST` -> `dblm.index.unique`). The uniqueness preflight occurs before old postings are removed or new postings are inserted. For autocommit writes, an error aborts the LMDB write transaction; explicit transactions remain caller-owned on operation failure.

## Added tests

- #257: `setVal()` rejects a unique value already owned by another primary key.
- #258: `setPathVal()` rejects a unique value already owned by another primary key.
- #259: `setVal()` may retain the same unique value for the same primary key while replacing other fields; verify lookup and `indexCheck()`.
- #260: `setPathVal()` may leave a unique indexed value owned by the same primary key while changing another field; verify lookup and `indexCheck()`.
- #261: after `setVal()` releases unique values, another record can claim them using `setPathVal()`; verify both unique indexes and integrity.
- #262: `setVal()` and `setPathVal()` maintain unique index entries inside explicit write transactions across abort and commit.

## Existing semantic coverage retained

- #244 distinguishes a stored JSON `null` from a missing primary key (`getVal` on missing key errors).
- #246 verifies JSON null values through `getPathVal()`.
- #249 verifies a missing path errors.
- #250 verifies a missing primary key errors.
- #255 verifies general `setVal()` / `setPathVal()` index maintenance for scalar and multi-value non-unique indexes.

No duplicate null/missing tests are added in this stage because the above tests already cover those distinctions.

## Validation

Run focused tests first:

```sh
bin/run_tests 'dblm[257-262]' -v -o
```

Then the complete DBLM suite:

```sh
bin/run_tests dblm -v -o
```

## Non-goals

- No changes to unique-index implementation, LMDB transaction ownership, durability, FLJ1 encoding, or `jsonFormat:0`.
- No unique-index rollback test for a caller-owned transaction that continues after a failed operation; this stage verifies normal autocommit conflict behavior and successful explicit-transaction commit/abort paths.
