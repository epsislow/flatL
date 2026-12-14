# Stage972 — DBLM Numeric Range Query Planner Integration

## Goal

Use the persistent ordered numeric Key Tags DBI from Stage970/971 to accelerate signed-int64 range predicates without changing Key Tags or JSON_QUERY semantics.

## Scope

- Use the numeric B-tree for integer `>`, `>=`, `<`, `<=`, and inclusive `between` Key Tags atoms.
- Keep integer equality on the existing collision-checked Key Tags hash lookup.
- Use the active caller transaction's LMDB snapshot to read NIB1 numeric backfill metadata. Only a persisted `READY` index is eligible.
- Fall back to the existing Key Tags dictionary scan when numeric indexing is disabled, absent, BUILDING, or PAUSED.
- Use numeric range candidates in the materialized Key Tags planner and the streaming Key Tags/JSON-index intersection.
- Preserve existing planner safety: AND can use a safe indexed child/superset; OR requires safe plans for both branches; NOT remains residual unless covered by a positive AND sibling.
- Deduplicate primary keys emitted by multiple numeric values for a multi-valued field.
- Re-evaluate the complete Key Tags AST and JSON_QUERY for every candidate.
- Do not change JSON secondary-index DBIs, encoding, maintenance, or planner semantics.

## Numeric cursor behavior

The numeric DBI key is `UTF-8 field + NUL + ordered signed-int64 bytes`; the duplicate value is the primary key. For `>`/`>=`, seek with `MDB_SET_RANGE` at the encoded lower bound; strict `>` skips the complete duplicate set at an exact bound. For `<`/`<=`, seek from the field's encoded `INT64_MIN` and stop at the strict/inclusive upper boundary. For BETWEEN, seek at the encoded lower endpoint and stop after the encoded inclusive upper endpoint. Every visited key must have the exact expected composite length and field prefix so similarly prefixed fields cannot bleed into the scan.

## Tests

- Case #196: signed negative/zero/positive values; strict/inclusive comparisons; inclusive BETWEEN; repeated values on one primary key; field-prefix isolation; OR; AND with residual NOT; mixed JSON-index intersection; explicit write transaction visibility/abort; live set/delete after READY.
- Regression: #156, #167, #194, #195.

## Out of scope

- Numeric indexing of JSON values.
- Changing equality lookup to use the numeric DBI.
- Complement plans for NOT or unsafe partial OR plans.
- Public API or persistent DBI format changes.
- WASM/Emscripten validation where the toolchain is unavailable.
