# Stage953 — DBLM Cursor-to-Cursor Streaming Intersection

## Goal

Avoid materializing candidate arrays for the common two-predicate JSON equality AND query. Both READY secondary indexes store duplicate primary keys in bytewise order, so the two posting streams can be intersected directly with LMDB cursors.

## Runtime design

- Add `FlatDblmIndexScan` as a read-only description of one equality posting scan: index name, expected JSON path, and encoded index key.
- Add `flat_dblm_index_intersect2()`. It resolves one caller transaction/snapshot, validates both catalog entries and paths, opens both DBIs/cursors, seeks each cursor to its encoded equality key, and merge-walks the two duplicate-value streams.
- Compare primary keys bytewise, advancing only the lower stream. On equality, fetch the primary value and invoke the existing query callback. Stop immediately when the callback requests it.
- The planner selects this path only for a two-leaf AND plan with exactly two READY equality-index scans. It leaves larger trees, OR plans, unavailable indexes, and other query shapes on the existing bounded materialization/fallback path.
- Full JSON query evaluation, selector filtering, pagination and result construction remain in `dblm_query_scan_item()`. No query result is inferred solely from index membership.

## Explain behavior

`dblm.explainAnalyze()` reports plan `cursor_streaming_intersection`, reason `two_sorted_index_cursors_merged`, and a root `cursor_intersection` operation with strategy `cursor_merge`. Its actual count and execution counters come from the same execution callback used by `find()` and filtered `count()`.

## Memory and ordering

The new execution path keeps two LMDB cursors and one primary-value lookup live. It allocates no candidate descriptor array, packed key arena, bitmap, or third result set. Since both posting streams are sorted by primary key, output remains in primary-key order and existing offset/limit behavior remains stable. The path is not a general multi-way merge: trees with more than two equality leaves continue using the Stage952-era bounded planner.

## Tests

Case #163 uses two equality indexes with a deliberately tiny `queryMaxCandidates: 1`, verifies complete ordered results, `find()` pagination, filtered `count()`, and `explainAnalyze()` plan/strategy/counters. Cases #27 and #64 remain regressions for selector escaping and the previous sorted-posting merge path.
