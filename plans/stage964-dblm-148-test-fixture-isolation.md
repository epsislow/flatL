# Stage964 – DBLM #148 Test Fixture Isolation

## Problem

The Stage963 validation report recorded DBLM case #148 as failing because its C verifier observed 22 posting entries instead of the expected 4. Investigation reproduced the failure with `bin/run_tests dblm[148] -v -e`, but the DBLM implementation was not the cause.

The case is `kind = "exec"`. In this runner mode, `{tmp}` expands to the shared temporary parent (for example `/tmp`), not to a newly created per-case directory. The case wrote its database to the generic `{tmp}/store` and did not clear it. That path already contained Key Tags data from other runs/cases, so the verifier counted unrelated postings.

A clean manual run in a fresh directory produced exactly 4 posting entries, 6 dictionary records, and 6 hash entries; the existing C verifier passed without changes.

## Change

- Give case #148 a dedicated working directory: `{tmp}/dblm148_key_tag_posting_atomic`.
- Remove only that case-specific directory before the run, recreate it, and run the FlatL program and C verifier from inside it.
- Keep the database basename `store`, the original expected counts (`4 6 6 1`), the C verifier, and the actual DBLM behavior unchanged.
- Keep compiler output and verifier binary inside the dedicated directory to avoid collisions with other `kind = "exec"` cases.

## Validation

- `bin/run_tests dblm[148] -v -e`: PASS.
- Repeated the same test immediately: PASS again.
- `bin/run_tests 'dblm[145-175]' -v -e`: 31/31 PASS, including #148 and the Stage963 Key Tags planner tests.
- Manual fresh-directory diagnostic: 4 postings, 6 records, 6 hash entries; original verifier PASS.
- Full DBLM suite invocation selected 174 tests but reached #77 before the execution time limit; no full-suite result is claimed.
- No DBLM runtime or persistent schema changes.
