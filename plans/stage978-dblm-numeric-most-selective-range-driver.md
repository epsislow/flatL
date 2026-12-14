# Stage978 — DBLM Numeric B-tree Most-Selective Range Driver

## Goal

When a positive Key Tags AND expression contains multiple signed-int64 range/BETWEEN atoms and is intersected with READY JSON equality cursors, choose the numeric B-tree range that produces the smallest candidate posting set instead of always using the first range in expression order.

## Design

- Keep the numeric index as a candidate-superset source only; the complete Key Tags AST is still re-evaluated for every candidate in the caller's LMDB snapshot.
- For two or more positive numeric range atoms, count each range's postings using the ordered numeric DBI. Stop a count as soon as it exceeds the best count already observed. The initial bound is the candidate limit for the numeric candidate buffer.
- Select the range with the smallest measured posting count. Ties retain the earlier atom for deterministic planning. A single numeric range skips estimation.
- Do not merge value-ordered posting streams and do not allocate one candidate buffer per range.
- Count bounded estimation reads in `explainAnalyze().keyTags.postingsRead`, in addition to the selected range's materialization reads. This makes the planning cost observable.
- Preserve the existing candidate/byte budgets and dictionary-posting fallback when the selected range cannot be materialized within budget or the numeric index is unavailable/not READY.

## Tests

- Case #201 constructs a broad first range and a narrow second range with a small candidate budget. It verifies the numeric B-tree path remains selected and returns the exact two matching records; choosing the first range would exceed the budget and fall back.
- Cases #198–200 remain regression coverage for single ranges, multiple ranges, strict/inclusive endpoints, multi-value deduplication, JSON cursor membership, and unavailable-index/budget fallbacks.

## Validation

- Strict GCC and Clang `-Wall -Wextra -Werror -fsyntax-only` checks for `flat_dblm_runtime.c` and `mod_dblm.c`.
- DBLM cases #198–201 through `bin/run_tests`.
- `make docs`.
- Native build only; no WASM claim unless `emcc` and a browser-capable test environment are available.
