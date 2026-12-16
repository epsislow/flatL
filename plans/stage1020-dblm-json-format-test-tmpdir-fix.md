# Stage1020 — DBLM jsonFormat Test TMPDIR Portability Fix

## Scope

Fix the Stage1019 DBLM case #219 so its temporary LMDB environments are created under the caller-provided `TMPDIR`. This is required on Termux, where `/tmp` may be unavailable or unwritable.

## Changes

- Read `TMPDIR` with `getenv()` and use `/tmp` only when it is unset or empty.
- Build the `mkdtemp()` template from that directory.
- Check `snprintf()` results for truncation for the temporary root and child environment paths.
- Keep the Stage1019 `jsonFormat` assertions and runtime implementation unchanged.

## Validation

The expected user-side validation is `bin/run_tests 'dblm[219]' -v -e -o`, followed by the full DBLM category. This patch is a test portability fix only; it does not change `jsonFormat` behavior.
