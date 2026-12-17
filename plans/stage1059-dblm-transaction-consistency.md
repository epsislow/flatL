# Stage1059 – DBLM Transaction Consistency

## Scope

Add focused DBLM tests for consistency of primary JSON documents and secondary indexes across explicit write transactions, commits, aborts, repeated writes, and read snapshots. No production implementation changes, benchmark work, or performance optimization is in scope.

## New tests

- `dblm#265`: In `jsonFormat:1`, mix text JSON `set`/`setPath` and native-value `setVal`/`setPathVal` in one write transaction. Verify transaction-local index lookups and `indexCheck`, then verify committed documents and indexes.
- `dblm#266`: Mix `set`, `setVal`, `setPath`, `setPathVal`, and `del` in one write transaction. Verify transaction-local indexes, abort, and prove that original documents and index postings are restored.
- `dblm#267`: Apply several successive writes to the same primary key through both text and Val APIs. Verify only the final value and final index postings remain after commit.
- `dblm#268`: Hold a read snapshot while a writer commits a new document and index values. Verify the reader sees the old document and matching old index entries, while a fresh read sees the new document and postings.
- `dblm#269`: Verify a unique-index conflict from `setVal` inside an explicit write transaction reports `dblm.index.unique`. This is an expected-panic test; VM cleanup owns aborting the still-open transaction when execution terminates. It does not claim that a caller can continue using that transaction after the panic.

## Validation

Compile each new FlatL program with `bin/flc`. Runtime validation requires `bin/flvm` and should be run on the user's Termux environment:

```sh
bin/run_tests 'dblm[265-269]' -v -o
bin/run_tests dblm -v -o
```

## Constraints

- Preserve all existing public API semantics.
- Do not change DBLM runtime or LMDB transaction behavior unless a test demonstrates a defect.
- No benchmarks or performance changes.
- Build from the complete Stage1058 archive and deliver a complete Stage1059 archive plus incremental patch.
