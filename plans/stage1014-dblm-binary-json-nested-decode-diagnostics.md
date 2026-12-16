# Stage1014 — DBLM Binary JSON Nested Decode Diagnostics

## Purpose

Stage1013's array reconstruction fix resolves the earlier mixed-primitive-array failure, but DBLM codec case 218 still fails on a deeply nested object/array document. The available test output does not show whether parsing, encoding, decoding, stringification, or corruption validation fails.

## Changes

- Keep the existing codec implementation unchanged.
- Instrument test case 218 with a named phase marker.
- On failure, print the failing phase, input JSON, and encoded byte length. Round-trip mismatches continue to print both JSON strings.
- This is diagnostic-only; it does not change FLJ1 bytes or runtime semantics.

## Validation

Run `bin/run_tests 'dblm[218]' -v -e -o` and use the `codec diagnostic: stage=...` line to identify the failing phase before implementing a decoder fix.
