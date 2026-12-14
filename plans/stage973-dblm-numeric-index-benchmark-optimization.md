# Stage973 — DBLM Numeric Index Benchmark & Optimization

## Goal

Measure the numeric Key Tags B-tree range planner against the existing Key Tags dictionary scan, then make small, evidence-based improvements without changing query semantics or persistent formats.

## Implementation

- Add `test/bench/dblm_numeric_keytag_range.sh`, which builds identical integer-Key-Tags datasets with `numericKeyIndex` disabled and enabled, rebuilds Key Tags in both, builds the numeric index only in the enabled database, warms each query path, verifies every result count against the known generated cardinality, and reports `explainAnalyze` plan, records fetched/evaluated, and average query latency.
- Share the 255-byte Key Tags field limit through `FLAT_DBLM_KEY_TAG_FIELD_MAX` so key parsing, query parsing, and numeric range seek storage use one contract.
- Replace two heap allocations for the numeric range prefix/seek with one bounded stack seek buffer. A query field longer than the stored Key Tags field limit safely produces no candidates.
- Pre-encode the BETWEEN upper bound once per lookup instead of repeating the 8-byte encoding for every posting. Avoid the unnecessary 8-byte comparison on lower-bound-only scans.
- Add case #197 for exact `INT64_MIN`/`INT64_MAX` range boundaries and signed ordering.

## Benchmark observations

On the development host, 100,000 rows and five measured rounds produced the following average query latencies (microseconds), dictionary scan vs numeric B-tree:

| Selectivity | Dictionary | Numeric | Observation |
|---:|---:|---:|---|
| 1% | 10,628 | 9,214 | numeric ~13% faster |
| 10% | 18,525 | 19,341 | numeric ~4% slower |
| 50% | 56,845 | 62,919 | numeric ~11% slower |
| 90% | 102,352 | 97,842 | numeric ~4% faster |

These are informational single-host measurements, not stable performance guarantees. A 20,000-row run showed a different crossover. The evidence does not justify a fixed selectivity threshold: distribution and cache effects matter, and no trustworthy range-cardinality estimate currently exists. Therefore Stage973 does not add a heuristic that might select a worse plan unpredictably. Numeric indexing remains opt-in.

## Validation

- Case #197 verifies full signed-int64 endpoint ordering.
- Cases #156, #167, #194–197 verify planner, streaming intersection, backfill, lifecycle, multi-value deduplication, and signed boundaries.
- Native GCC/Clang strict syntax checks and Clang build.
- Run the benchmark at small and larger cardinalities; every measured query asserts its expected result count.
- No JSON secondary-index behavior or persistent DBI format changes.
