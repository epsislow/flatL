# FB7-v7 — Immutable VALUE_ID and Name-Binding Semantics

**Base:** `flatL-FB7-v6.zip` (the complete v6 archive).  
**Target:** establish the first executable, independently testable VALUE_ID/name-binding contract without switching compiler output or integrating FB7 into `flvm`.  
**Compatibility:** the v6 CODE schema, format-15 container, and legacy FB v14 path remain unchanged.

## 1. Semantic contract

- A VALUE_ID is an immutable, program-local identity. The value represented by an issued ID is never overwritten by rebinding a source name.
- VALUE_ID allocation is monotonic. An ID is never recycled within a registry; `UINT32_MAX` is reserved as invalid.
- A source name has at most one current binding in a registry.
- Rebinding a name changes only that name's mapping. It does not change the identity or mapping of any other name.
- Multiple names may alias the same VALUE_ID.
- Unbinding removes only the named mapping. It does not invalidate the VALUE_ID or other aliases.
- Binding to an ID that has not been issued by that registry is rejected.
- Names are copied and owned by the registry; accepted names are non-empty, valid UTF-8 C strings.

Example:

```text
v0 = new_value_id()
bind("i", v0)
bind("alias", v0)
v1 = new_value_id()
bind("i", v1)

lookup("i")      -> v1
lookup("alias")  -> v0
```

## 2. Implementation boundary

`include/fb_v7_values.h` and `src/common/fb_v7_values.c` provide a small registry for allocating identities and maintaining current name bindings. It deliberately does **not** store or copy FlatL runtime values, implement reference counting, or decide when a value can be destroyed. `flvm` remains responsible for value ownership, aliases/reference counts, COW, and destruction. The registry therefore cannot accidentally introduce a second value-management system.

The registry is standalone and is not yet wired into the VM execution loop or compiler lowering. The existing FB7 CODE v1 payload and its `NAME` operand remain unchanged in this stage. Compiler/loader integration and explicit value-definition/use encoding are later work.

## 3. API

- `flat_fb_v7_bindings_init` / `flat_fb_v7_bindings_destroy`
- `flat_fb_v7_value_id_new`
- `flat_fb_v7_value_id_is_valid`
- `flat_fb_v7_bind_name`
- `flat_fb_v7_lookup_name`
- `flat_fb_v7_unbind_name`

The registry owns copied name strings. Callers own the actual values and must keep their runtime objects alive according to the existing `flvm` rules.

## 4. Tests

`make test-fb7-values` checks observable behavior: monotonically allocated IDs, aliases, rebinding, unbinding, invalid IDs/names, UTF-8 names, and preservation of old identities after a name is rebound or removed. It does not assert internal array layout or binary representation.

`make test-fb7-container` runs writer, container loader, CODE codec, and VALUE_ID/name-binding tests, each with its own `OK` marker.

## 5. Build integration

The new source is included in native `FB_SRC` and `Makefile.wasm` `FB_SRC`. No default output format, existing functional test, parser, FGIR lowering, or VM behavior is changed.

## 6. Next

FB7-v8 will define the explicit CODE-level value-definition/use and name-binding operand/instruction contract, with validation for duplicate definitions and invalid references. Compiler/VM activation remains deferred until the cross-section schemas and equivalence strategy are ready.
