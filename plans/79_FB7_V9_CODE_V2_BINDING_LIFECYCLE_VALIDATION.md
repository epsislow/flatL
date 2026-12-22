# FB7-v9 — CODE v2 Name-Binding Lifecycle Validation

**Base:** complete, user-validated `flatL-FB7-v8.zip`.
**Scope:** strengthen CODE v2 semantic validation for `BIND_NAME` and `UNBIND_NAME`.
**Compatibility:** CODE v1 bytes and APIs remain unchanged. CODE v2 keeps the v8 record layout and opcode values. No compiler lowering or VM dispatch is enabled in this stage.

## 1. Binding lifecycle contract

CODE v2 instructions are currently validated as one linear instruction stream, in serialized instruction order:

- `BIND_NAME(name, value_id)` creates a name binding when the name is not active.
- `BIND_NAME(name, value_id)` for an already-active name replaces that name's mapping. Other names that alias the previous VALUE_ID are unaffected.
- `UNBIND_NAME(name)` is valid only when that name is currently active; it removes only that name mapping.
- A name may be bound again after it has been unbound.
- A binding may remain active at the end of the stream; scope-exit policy is not imposed by the codec.
- VALUE_ID definitions and uses retain the v8 monotonic/defined-before-use rules.

Name identity is the exact UTF-8 byte sequence, not a locale-sensitive or normalized string comparison.

## 2. Validation implementation

The encoder and parser share the same model validation. The v2 lifecycle pass uses a bounded open-addressed name table sized from the validated instruction count. Rebinding updates an existing slot; unbinding marks a tombstone so later binding of the same name is accepted. An unbind of a name with no active binding is rejected.

The validator does not infer control flow from opcode names. CODE v2 currently has no explicit successor/predecessor table or block-termination contract, so branch-sensitive state merges and reachability validation are deferred until the schema represents CFG edges explicitly.

## 3. Tests

`make test-fb7-code-v2` verifies:

- valid bind/unbind lifecycle;
- legal rebinding of an active name;
- legal unbind after rebinding;
- rejection of unbinding a name that was never bound in the current stream;
- prior v8 checks for VALUE_ID monotonicity, forward references, operand shape, and UTF-8 names.

`make test-fb7-container` runs all FB7 writer, loader, CODE v1, value-registry, and CODE v2 tests. Tests assert externally observable format contracts, not private memory layout.

## 4. Explicit non-goals

- No compiler or VM integration.
- No CFG/dataflow validation; the format lacks explicit CFG edge metadata.
- No runtime ownership, reference-counting, COW, allocation, or destruction changes.
- No change to container format 15, legacy FB v14, or CODE v1.
- No changes to existing `flc_fb_dense` tests; that suite does not exercise this standalone CODE v2 codec until compiler integration exists.
