# Stage1060 – DBLM Delete & Index Lifecycle

## Scope

Add focused DBLM tests for primary-record deletion and secondary-index lifecycle when records use `jsonFormat:1`. Cover direct deletion, query deletion, prefix deletion, clear/reset behavior, dropping and recreating an index, Key Tags posting maintenance, and a direct delete inside an explicit write transaction. No production implementation changes, benchmark work, or performance optimization is in scope.

## New tests

- `dblm#270`: Exercise direct `del`, `delWhere`, and `delPrefixKeys` against FLJ1-backed records with scalar and multi-value indexes. Verify that postings shared by other primary records remain, removed values disappear, and `indexCheck` remains valid after each operation.
- `dblm#271`: Verify `clear` removes all FLJ1 records but preserves READY secondary-index definitions and allows subsequent writes to repopulate them. Verify `reset` removes index definitions.
- `dblm#272`: Drop a materialized FLJ1 index, recreate a definition with the same name, rebuild it from current primary records, and verify lookups and subsequent `setPathVal` index maintenance.
- `dblm#273`: Combine `jsonFormat:1` with `keyTagMode:1`. Exercise Key Tags posting maintenance across `delWhere`, `delPrefixKeys`, and `clear`, and prune dictionary entries left without postings. Verify no orphan postings remain.
- `dblm#274`: Delete an FLJ1-backed record inside an explicit write transaction, verify transaction-local document and index state, commit, and verify the committed primary and secondary-index state.

## Existing coverage considered

Earlier tests already cover bulk deletion and streaming fallback (`#86`, `#91`–`#93`), basic `clear`/`reset` (`#87`–`#90`), Key Tags clear/reset (`#149`), dictionary pruning (`#173`), FLJ1 secondary-index maintenance (`#224`), and low-level index-drop DBI retirement (`#206`). This stage adds focused cross-feature coverage rather than duplicating those tests.

## Validation

Compile each new FlatL program with `bin/flc`. Runtime validation requires `bin/flvm` and should be run on the user's Termux environment:

```sh
bin/run_tests 'dblm[270-274]' -v -o
bin/run_tests dblm -v -o
```

## Constraints

- Preserve existing public API semantics and DBLM/LMDB implementation.
- Do not change index, Key Tags, deletion, or transaction behavior unless a test demonstrates a defect.
- No benchmarks or performance changes.
- Build from the complete Stage1059 archive and deliver a complete Stage1060 archive plus incremental patch.
