# Stage1114 — FlatL exact whole-number JSON and DBMAR bind precision

## Goal

Keep FlatL signed and unsigned whole-number payloads exact through general JSON
parse/stringify, FLJ1 direct JSON rendering, and Native DBMAR parameter binding.

## Implementation

- Parse JSON integer tokens without converting them through `double`.
- Store non-negative integer tokens in the exact U64 representation and negative
  integer tokens in S64. Preserve JSON `-0` as decimal negative zero.
- Reject integer tokens outside the exact S64/U64 domain instead of silently
  rounding them through F64. Decimal and exponent tokens retain F64 semantics.
- Serialize FlatValue numbers through `flat_number_format_decimal_string()` so
  whole-number payloads are emitted exactly; F32/F64 formatting remains shared
  with the existing numeric formatter.
- Use the same exact formatter in the FLJ1 direct JSON serializer.
- Bind unsigned Native DBMAR values with `MYSQL_BIND.is_unsigned` and a U64
  backing buffer instead of reinterpreting them as signed I64.
- Add JSON parse/stringify tests for values above 2^53, S64 boundaries, U64 max,
  overflow rejection, decimal/exponent compatibility, and negative zero.
- Extend the live Bridge regression with `UINT64_MAX` bind/fetch through
  `CAST(? AS UNSIGNED)`.

## Compatibility

- Plain decimal/exponent values continue to use F64.
- Explicit FlatL integer types retain their existing typed payloads.
- JSON integer tokens now preserve exact integer values when they fit S64/U64.
- JSON integer tokens outside that range are rejected rather than approximated.
- No Native DBMAR SQL API or WASM Bridge protocol shape changes.

## Validation

- `make test-dblm-bjson-serializer TEST_BIN=bin/test-bjson-serializer`
- `bin/test-bjson-serializer`
- `make test-dbmar-bridge-transport dbmar=1 dbmar_compile=0`
- `make flvm dbmar=1 dbmar_compile=0`
- Full MJS and live MariaDB Bridge suites in Termux.
