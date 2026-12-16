# DBLM secondary indexes over FLJ1

Stage1025 connects the DBLM JSON secondary-index extractor to the generic
`flat_json_binary` accessor API for environments opened with `jsonFormat: 1`.

## Direct extraction

An FLJ1 record is opened and fully validated once for each record being
processed. Secondary-index path traversal then uses non-owning
`FlatJsonBinaryValue` views into the stored bytes. It does not construct a
complete `FlatValue` object/list tree to extract index values.

The extractor preserves the existing secondary-index contract:

- Dotted object paths select one nested property.
- A scalar property yields one posting; an array property yields one posting
  for each supported scalar member.
- Duplicate scalar members are deduplicated before posting updates.
- STRING, NUMBER and BOOL values retain their established type tags and
  encoded posting-key representation.
- NULL, OBJECT and ARRAY members are not scalar postings. A root path (`$`)
  indexes only a scalar root; it does not expand a root array.
- Missing paths and unsupported values produce no posting.
- String values that exceed the environment's LMDB key-size limit continue to
  fail with `dblm.index.value_too_long`.

## Operations covered

The direct extractor is used by:

- Live `set()` maintenance for both the existing stored value and the newly
  encoded FLJ1 value.
- `del()`, `delWhere()`, and streaming scan-delete index removal, through the
  shared index-update path.
- Initial `indexBuild()` scans.
- Online `indexRebuildStart()` / `indexRebuildStep()` source scans and the
  synchronous `indexRebuild()` wrapper.
- Both primary-record and posting-side validation in `indexCheck()`.

For a write touching multiple READY indexes, the existing and new FLJ1
records are each opened once. Each index then extracts its own path from the
shared validated view. Encoded posting keys are still materialized as owned
buffers because LMDB stores them; source strings and nested values remain
zero-copy views until that encoding step.

## Atomicity and compatibility

The persisted index catalog, physical DBI names, posting encoding, uniqueness
checks, and planner behavior are unchanged. Index maintenance remains in the
same caller-owned or autocommit LMDB transaction as the primary-record write
or delete. The online rebuild delta journal continues to store the original
JSON input text so its replay format and journal accounting do not change.

`jsonFormat: 0` continues to use the historical text parser and fallback
semantics. No primary records are rewritten by index build, rebuild, or
integrity checks. The public `dblm.get()` JSON-text contract is unchanged.

## Test coverage

DBLM case #224 verifies nested scalar extraction, multi-value deduplication,
STRING/NUMBER/BOOL postings, unique-index build, scalar-root indexing without
root-array expansion, live updates, write-transaction visibility and abort,
delete, rebuild, and integrity checks against FLJ1 records. Existing format-0
secondary-index cases remain the regression baseline.
