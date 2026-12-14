# Stage976 — DBLM Numeric B-tree for Multi-Atom JSON Cursor Intersections

## Goal

Extend Stage975's direct Key Tags/JSON equality-cursor intersection so a positive AND expression containing exactly one signed-int64 range/BETWEEN atom can use the READY numeric Key Tags B-tree as its candidate source, even when additional Key Tags atoms are present.

## Design

- Apply only to the existing direct cross-root plan: a complete positive Key Tags AND tree intersected with READY JSON equality cursors.
- Detect exactly one integer `>`, `>=`, `<`, `<=`, or inclusive `between` atom in the collected AND atoms.
- If the numeric index is READY in the caller's LMDB transaction snapshot, use that atom's ordered numeric B-tree range as the candidate source.
- Sort and deduplicate numeric primary-key postings before JSON cursor probes; numeric DBI ordering is by `(field, value, primary key)`, not primary key alone.
- The direct-path callback re-evaluates the complete Key Tags AST for each candidate. This validates every additional AND atom (including exact integer equality, string equality, Boolean, and existence predicates) without needing to merge value-ordered numeric postings with primary-key-ordered dictionary streams.
- Probe all READY JSON equality cursors and fetch primary values in the same LMDB transaction snapshot.
- Split the caller's candidate and temporary-byte budgets between the numeric posting buffer and the callback's result candidate set.
- If numeric indexing is disabled, absent, BUILDING, or PAUSED, preserve the existing multi-atom dictionary posting-stream executor. If the numeric candidate buffer exceeds its budget, discard that attempt and continue with the same dictionary-stream executor.
- Expressions with multiple numeric range atoms continue through the established multi-atom dictionary-stream path; OR/NOT behavior and parser semantics are unchanged.
- Report numeric index state and `numericIndexUsed` accurately through `explainAnalyze()`.

## Tests

- Update case #198: READY single-range plus one additional Key Tags AND atom uses numeric B-tree; retain single-atom fallback coverage for BUILDING, NOT_FOUND, and DISABLED.
- Add case #200: inclusive BETWEEN and strict `>` combined with an additional integer equality atom and JSON equality cursor; include multi-valued numeric tags to verify deduplication and a BUILDING fallback case.
- Keep case #199 for the Stage975 single-atom numeric/JSON intersection behavior.
- Run targeted DBLM regressions, strict GCC/Clang syntax checks, native build, relevant Node smoke tests, and docs generation. WASM is only claimed when Emscripten is available and the test is run.

## Non-goals

- No persistent DBI, metadata, or query grammar changes.
- No numeric B-tree merge for multiple numeric range atoms, OR unions, or NOT branches.
- No change to numeric index opt-in defaults or JSON secondary-index storage.
