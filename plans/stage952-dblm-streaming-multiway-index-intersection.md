# Stage952 — DBLM Streaming Multi-Way Index Intersection

## Goal

Reduce peak query memory by intersecting READY Key Tags postings directly into
a bounded JSON secondary-index candidate set, without first materializing a
second Key Tags candidate array or allocating a third result set.

## Streaming eligibility

- Supports positive, posting-indexable Key Tags atoms: `field exists`, Boolean
  `field = true`, signed Integer comparisons other than `!=`, inclusive Integer
  `between`, and String exact equality.
- Supports conjunction trees composed exclusively of those atoms. Each atom is
  applied sequentially, compacting the same JSON candidate array in place.
- OR, NOT, Boolean false, `!=`, and other unsupported shapes retain the
  Stage950/951 bounded materialized candidate planning and safe fallback.

## Execution

- Materialize the JSON secondary-index candidate program under the configured
  candidate and byte limits and within the same LMDB snapshot used for Key Tags.
- For each eligible Key Tags atom, stream matching DUPSORT posting keys from
  LMDB. Each posting key is binary-probed against the sorted JSON candidate
  array and marks a survivor in a temporary bitmap.
- Compact the JSON candidate descriptors in place after each atom. The packed
  key arena is retained; no Key Tags candidate array or third intersection
  result is allocated.
- Stop scanning a posting list early when every current JSON candidate has
  already been marked. Multiple AND atoms continue against the reduced set.
- The complete Key Tags expression, JSON_QUERY and selector are still checked
  against primary records. Find pagination and `delWhere` collection semantics
  remain unchanged.
- If the JSON candidate plan is unavailable, Key Tags are not READY, or the
  temporary bitmap would exceed `queryMaxBytes`, the helper declines before
  mutating the candidate set and the previous safe planner/fallback is used.

## Explain

- Streaming plans report `mixed_index_streaming_intersection` and reason
  `streaming_key_tag_posting_intersection`.
- The cross-index operation reports strategy `streaming_posting_probe`,
  `postingKeysRead`, `candidatesBefore`, `candidatesAfter`, and `temporaryBytes`.
- The Key Tags source has `estimateKnown = false`: streaming deliberately avoids
  enumerating its full cardinality. The JSON source candidate count is exact.
- Existing `sorted_merge` and `sparse_binary_probe` strategies remain visible
  for non-streamable Key Tags expressions.

## Tests

- Cases #157–159 updated for streaming plans and tight candidate budgets.
- Case #161 verifies a two-atom Key Tags AND intersected with JSON candidates
  across find/count/explainAnalyze/delWhere.
- Case #162 verifies balanced non-streamable OR retains sorted-merge fallback.
- Case #160 continues to verify sparse binary probing for highly skewed
  non-streamable candidate sets.
