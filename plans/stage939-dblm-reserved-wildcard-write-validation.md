# Stage939 — DBLM reserved wildcard write validation

## Scope

Implement only the first small slice of the Stage935 Key Tags plan: reject the reserved `*` byte in newly written DBLM primary keys. Do not implement Key Tags parsing, persistent metadata, postings, backfill, query planner integration, or selector dispatch in this stage.

## Semantics

- Any primary key containing byte `0x2A` (`*`) is rejected by `dblm.set()` with `dblm.key.wildcard_reserved`.
- The rule is unconditional and applies when Key Tags are disabled as well as when they are enabled in a future stage.
- Validation is byte-oriented and must detect `*` anywhere in the key, including binary/string data after other bytes.
- The check occurs before opening/using the write transaction, so a rejected key cannot create a primary record or partial index state.
- Keep this check on the write path only in this stage. Legacy records containing `*` must remain readable/deletable for a future migration/recovery path; the later Key Tags/backfill stage must detect them and refuse READY.
- `*` remains valid in query syntax, including no-filter forms `*` and `=*`, and the selector wildcard in `=name/*`.

## Tests

- Add DBLM case 135 using the default (Key Tags-disabled) open mode and a key containing `*` in the middle of a path. Expect `dblm.key.wildcard_reserved`.
- Existing DBLM CRUD, oversized-key, reserved-catalog-key, and selector regressions must remain green.

## Explicitly deferred

- Validation and reporting of legacy stored keys during Key Tags activation/backfill.
- Key Tags grammar/parser and typed segment validation.
- Persistent key-tag DBI, atomic posting maintenance, backfill/resume, planner integration, and performance tests.
- New key-query API and primary-key selector dispatch.

## Validation status

Implementation and focused test are added. `flat_dblm_runtime.c` passed GCC `-fsyntax-only`, and the new FlatL test program compiled with `bin/flc`. Building `bin/flvm` exceeded the available execution window, so the runtime case and regression suite were not executed here. Run `bin/run_tests dblm[135]` plus the selected DBLM regression cases on a build-enabled host before considering Stage939 complete.
