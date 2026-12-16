# Stage1039 – DBLM get borrowed LMDB view

## Goal

Remove the intermediate copy of stored FLJ1 bytes from LMDB into `FlatStringPool` in the `jsonFormat:1` `dblm.get()` path. Preserve the public result as an owned FlatL STRING containing JSON text.

## Design

- Add an internal callback-based `flat_dblm_get_view()` runtime operation.
- The callback receives `MDB_val.mv_data` only while the LMDB read transaction is valid.
- For autocommit handles, the runtime opens a read-only transaction, invokes the callback, then aborts the read transaction.
- For explicit transactions, the callback runs inside the caller-owned transaction and does not close it.
- The callback validates and serializes FLJ1 directly to JSON text without constructing a `FlatValue` tree.
- Add `flat_pool_alloc_take()` so the final malloc-compatible JSON buffer can be adopted by `FlatStringPool` without another full-buffer copy.
- Format 0 continues to use the existing `flat_dblm_get()` path unchanged.

## Lifetime contract

The borrowed LMDB value pointer must never escape the callback. The callback must finish validation and serialization before returning. The public FlatL string owns its final bytes independently of the LMDB transaction.

## Validation

- Native Clang build.
- Existing FLJ1 `dblm.get()` tests #226 and #240.
- New test #241 verifies autocommit and explicit read-transaction behavior, including result validity after commit.
- Benchmark with `test/bench/dblm_json_set_get_compare.sh`; compare `get_seq` and `get_reverse` against Stage1038.

## Scope

No public FlatL API change. No change to `jsonFormat:0`, LMDB durability, transaction semantics, or `dblm.set()`.
