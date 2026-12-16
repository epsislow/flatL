# Stage1025 — DBLM Secondary Indexes over FLJ1

## Goal

Connect DBLM's JSON secondary-index extraction to the validated, zero-copy
`flat_json_binary` accessor API for environments opened with `jsonFormat: 1`.
Preserve the secondary-index catalog and posting representation, live write and
delete semantics, online rebuild journal behavior, transaction atomicity, and
`jsonFormat: 0` compatibility.

## Implementation

- Add a direct FLJ1 scalar encoder for STRING, NUMBER, and BOOL values. It
  preserves the existing typed posting key bytes, numeric conversion, NaN
  exclusion, negative-zero normalization, and LMDB maximum key-size checks.
- Add a zero-copy document extractor that follows the existing dotted object
  path using `FlatJsonBinaryValue` views. Scalar properties produce one
  posting; array properties produce postings for each supported scalar, with
  the existing hash-based duplicate suppression. Root path `$` continues to
  index scalar roots only and does not expand root arrays.
- Change format-1 `dblm.set()` index maintenance to open the existing FLJ1
  primary value and newly encoded FLJ1 value once per write, then reuse those
  validated views across READY indexes. Old/new postings are diffed and
  applied through the existing atomic update path. The original JSON input is
  still used for rebuild-journal records, preserving journal replay encoding
  and byte accounting.
- Route format-1 stored-record extraction in initial `indexBuild()`, online
  rebuild source scans, and `indexCheck()` through the zero-copy extractor.
  The existing `del()`, `delWhere()`, and streaming scan-delete paths inherit
  direct extraction through the shared old-value index-maintenance path.
- Keep format-0 extraction and all persisted index metadata/posting formats
  unchanged.

## Tests

- Add DBLM case #224 for nested unique and non-unique indexes, typed STRING,
  NUMBER and BOOL postings, multi-value deduplication, scalar-root indexing,
  root-array non-expansion, live updates, write-transaction visibility and
  abort, JSON_QUERY deletion, direct and prefix deletion, rebuild, and
  `indexCheck()`.
- Existing format-0 index cases remain unchanged.

## Validation performed

- GCC `-Wall -Wextra -Werror -fsyntax-only` passed for
  `src/lib/flat_dblm_runtime.c`.
- Native `flvm` and the list native plugin were built with `CC=clang` and
  `jwt=0`; `flc` was built with GCC. The local `jwt=0` setting avoids the
  unrelated optional TF-PSA-Crypto build dependency and does not change source
  defaults.
- DBLM cases #220–224 passed, 5/5.
- DBLM selection #176–186, #203–204, #216–217, and #220–224 passed, 20/20.
- JSON suite passed, 52/52.
- The single-command full DBLM run reached the execution time limit after
  122 selected cases, with no failures reported before timeout. The remaining
  selected cases were then run in independent ranges. Together, the segmented
  runs covered the complete default DBLM selection: 215/215 passed.
