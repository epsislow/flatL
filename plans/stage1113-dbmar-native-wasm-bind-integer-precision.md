# Stage1113 — DBMAR Native/WASM bind integer precision

## Scope

Preserve Native DBMAR whole-number bind semantics across the WASM → JSON →
Bridge → Native DBMAR path. The general JSON parser intentionally converts
JSON numeric literals to f64; this loses integer precision above 2^53.

## Implementation

- Parse integer bind tokens at the Bridge boundary directly into FlatL signed
  or unsigned 64-bit whole-number values.
- Keep decimal and exponent values on the existing JSON parser path.
- Reject integer overflow and malformed integer tokens instead of silently
  rounding them through double.
- Add a live Bridge regression using `9007199254740993`.

## Compatibility

- Native DBMAR bind behavior is unchanged.
- NULL, boolean, string, decimal, and exponent handling continues to use the
  existing FlatL JSON parser and Native DBMAR bind implementation.
- No changes to SQL parameter indexing or transaction behavior.

## Validation

- Bridge transport smoke test.
- Live Bridge regression with a disposable MariaDB/MySQL DSN.
- Full FLEditor MJS suite in the user's Termux environment.
