# Stage893 — DBLM Query Planner Explain

## Goal

Provide opt-in diagnostics explaining why DBLM JSON_QUERY planning selected
READY secondary indexes, how multi-index estimates were ordered, which
intersection representation was chosen, and why planning fell back to the
primary scan. This is diagnostic-only: query semantics, public APIs, catalog
format and index contents remain unchanged.

## Enablement

Build the diagnostic instrumentation with `make rebuild dblm_trace=1`, then
set `FLAT_DBLM_EXPLAIN=1` for the process. Explain output is written to stderr.
The existing `FLAT_DBLM_TRACE=1` summary remains independently available.

## Output

`DBLM-EXPLAIN` records report safe equality hints, matching index status,
selected index names and JSON paths, posting cardinality estimates, estimate
ordering, per-pass candidate counts and selected representation (`sparse`,
`inline_bitmap`, or `heap_bitmap`). Primary-scan explanations identify absence
of safe equality hints, absence of a READY matching index, or unavailable
estimates. Empty-result and resource-fallback decisions are also identified.

OR/NOT branches and unsupported predicates remain intentionally opaque to
index narrowing; the full JSON_QUERY evaluator remains authoritative. Explain
records are emitted only in diagnostic builds and only when explicitly enabled.
