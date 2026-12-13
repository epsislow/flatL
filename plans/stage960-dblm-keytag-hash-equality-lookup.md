# Stage960 – DBLM Key Tags Direct Hash Equality Lookup

## Goal

Avoid scanning the complete Key Tags canonical dictionary when a positive equality atom identifies exactly one canonical tag. Reuse the existing collision-checked hash dictionary and open the matching posting cursor directly.

## Implementation

- Add a typed equality resolver for Boolean true, Integer equality, and String equality.
- Build the same canonical bytes used by Key Tags writes, calculate the existing 128-bit hash, and call `dblm_keytag_find_id()` so hash collisions are verified against the complete canonical record.
- When the canonical tag is absent, treat the atom's candidate set as empty without scanning `keytag_records`.
- When present, open one `keytag_postings` cursor directly for its ID.
- Apply this path to both the single-atom Key Tags + JSON cursor executor and every eligible atom group in the true N-way AND executor.
- Keep dictionary enumeration for `field exists`, Integer comparisons/ranges, and other predicates that can match multiple canonical tag values.
- Preserve the existing 256-stream cap, full Key Tags AST callback verification, JSON index membership checks, primary-key order, and safe planner fallbacks.
- No persistent DBI, canonical encoding, hash algorithm, or schema changes.

## Tests

- Add DBLM case #171 for String equality, Integer equality, Boolean true, multi-atom equality intersection, mixed equality/range intersection, absent canonical tags, and OR branch union ordering/deduplication.

## Validation

- Run the full DBLM test suite through `bin/run_tests`.
- Build native `flvm` and run strict compiler checks.
- Run documentation generation.
- The project owner confirms the project WASM/Emscripten workflow is functional. This environment has no `emcc`, so the Stage960 WASM rebuild was not independently executed; because the change is in shared runtime code, the updated archive should be included in the next project-side WASM run.
- In this uploaded archive snapshot, DBLM cases #1–#5 and #7–#171 are present; #6 is absent. The project owner confirms `dblm#6` passes in their local suite.

## Validation results

- Native Clang build: PASS (`make flvm CC=clang -j2`).
- Strict GCC syntax check of `src/lib/flat_dblm_runtime.c`: PASS (`-Wall -Wextra -Werror`, with only the existing unused-parameter warning exempted).
- DBLM suite in the uploaded archive: PASS 170/170 available cases, run in bounded ranges (#1–77: 76/76; #78–150: 73/73; #151–171: 21/21). Case #6 is absent from this archive snapshot; the project owner confirms it passes in their local suite.
- Documentation generation: PASS, 89 sections.
- WASM/Emscripten: not independently rebuilt in this environment because `emcc` is unavailable. The project owner confirms the project's WASM/Emscripten workflow works; this stage changes shared runtime code and should be included in the next project-side WASM run.
