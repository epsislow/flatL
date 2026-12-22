# FB7-v8 — CODE v2 Value Definitions, Uses, and Name Bindings

**Base:** `flatL-FB7-v7.zip` (complete validated v7 archive).
**Target:** define an explicit CODE-level contract for immutable VALUE_ID definitions/references and source-name binding operations.
**Compatibility:** CODE v1 remains byte-for-byte unchanged and is handled only by the v1 API. Container format 15 and the legacy FB v14 path remain unchanged.

## 1. CODE v2

CODE v2 reuses the 48-byte payload header and the existing 16-byte block, instruction, operand, and constant records. Its version field is 2. This keeps the section container unchanged while allowing an explicit schema-version dispatch.

New semantic opcodes:

- `VALUE_DEF(VALUE_ID)`: defines the next monotonic ID, beginning at zero.
- `VALUE_USE(VALUE_ID)`: explicit standalone use/reference of an already-defined ID.
- `BIND_NAME(NAME, VALUE_ID)`: binds/rebinds a non-empty UTF-8 name to an existing identity.
- `UNBIND_NAME(NAME)`: removes the named binding.

New operand:

- `VALUE_ID`: unsigned 32-bit identity in the low bits of the 64-bit operand value; `UINT32_MAX` is reserved. The auxiliary field and flags must be zero.

VALUE_ID operands may also appear in ordinary instructions as references, but the ID must have been defined by an earlier `VALUE_DEF`. Definitions must be unique and contiguous/monotonic. Rebinding a name is permitted; it does not mutate an identity. `NAME` operands must reference non-empty UTF-8 constants.

## 2. API and validation

- `flat_fb_v7_encode_code_v2`
- `flat_fb_v7_parse_code_v2`

The existing v1 encode/parse entry points remain strict v1. The v1 parser rejects v2 payloads rather than interpreting new opcodes or operands under the old contract. Both versions use the same view/free API.

Validation rejects duplicate/non-monotonic definitions, invalid or forward references, malformed instruction operand shapes, undefined binding targets, empty names, invalid UTF-8, and v2-only constructs in v1.

## 3. Scope boundary

This stage does not wire CODE v2 into compiler lowering, `flvm`, runtime value allocation, reference counting, COW, or destruction. The registry from v7 remains a standalone semantic helper. No default compiler output or existing functional test is changed.

## 4. Tests

`make test-fb7-code-v2` checks CODE v2 encode/parse, schema dispatch, definitions, uses, binding/unbinding shapes, monotonic IDs, invalid/forward references, and empty names. It asserts observable contract, not internal memory layout. `make test-fb7-container` includes this test and continues to print one `OK` per test.
