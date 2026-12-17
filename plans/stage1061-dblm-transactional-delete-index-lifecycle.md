# Stage1061 – DBLM Transactional Delete & Index Lifecycle

## Scope

Extend correctness coverage for the transaction boundaries used by DBLM deletion and Key Tags maintenance. The deletion APIs `delWhere`, `delPrefixKeys`, and `clear` create and commit their own write transactions; they are not nested into a caller-owned explicit transaction. This stage verifies their publication against pre-existing read snapshots, the consistency of secondary indexes, Key Tags postings, and the numeric Key Tags index. It also strengthens explicit-transaction coverage for `keyTagPrune()` commit and abort.

No production implementation changes, benchmark work, or performance optimization is in scope.

## New tests

- `dblm#275`: Combine `jsonFormat:1`, `keyTagMode:1`, and `numericKeyIndex:1`. Exercise `delWhere` and `delPrefixKeys`; verify primary records, a secondary status index, Key Tags orphan-posting statistics, numeric-index READY state, and a numeric query after deletion.
- `dblm#276`: Create committed Key Tags dictionary entries without postings, run `keyTagPrune()` inside an explicit write transaction, commit, and verify pruning persisted and is idempotent.
- `dblm#277`: Create committed orphan dictionary entries, prune inside an explicit write transaction, abort, and verify the original dictionary state is restored. Then prune through autocommit and verify cleanup.
- `dblm#278`: Keep read snapshots open while `delWhere()` and `delPrefixKeys()` commit. Verify old snapshots retain the deleted records and old index results, while new reads see the deletions and consistent indexes.
- `dblm#279`: Keep a read snapshot open while `clear()` commits. Verify the snapshot retains its records, the current database is empty, READY secondary-index definitions remain valid and empty, and subsequent writes repopulate the preserved index.

## Existing coverage considered

Stage1060 cases #270–274 already cover direct and bulk deletion, clear/reset, index drop/recreate, Key Tags deletion/prune, and direct delete in an explicit write transaction. Earlier case #173 covers explicit `keyTagPrune()` abort for dictionary entries created within the same transaction; #195 covers numeric-index clear/reset; #206 covers low-level DBI retirement with active snapshots/cursors; #268 covers document/index read snapshots across a write commit.

This stage adds cross-feature and committed-orphan coverage rather than duplicating those cases.

## Validation

Compile each new FlatL program with `bin/flc`. Runtime validation requires `bin/flvm` and should be run on the user's Termux environment:

```sh
bin/run_tests 'dblm[275-279]' -v -o
bin/run_tests dblm -v -o
```

## Constraints

- Preserve existing public API semantics and DBLM/LMDB implementation.
- Do not change transaction ownership or deletion API behavior in this test-only stage.
- Do not introduce nested transactions for `delWhere`, `delPrefixKeys`, or `clear`; these APIs currently own their write transaction.
- No benchmarks or performance changes.
- Build from the complete Stage1060 archive and deliver a complete Stage1061 archive plus incremental patch.
