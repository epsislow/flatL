# Stage1011 — DBLM Binary JSON Format Specification

## Goal

Define the persistent contract for `jsonFormat` before implementing an encoder or changing DBLM value storage. This stage is specification-only: it does not change runtime behavior, LMDB records, `dblm.open()`, or public APIs.

## `jsonFormat` contract

`dblm.open(path, { jsonFormat: N })` selects one persistent value format for the entire DBLM environment:

- `0`: existing JSON text representation (default when omitted).
- `1`: DBLM Binary JSON (this specification; implementation follows in later stages).
- `2`: reserved for a distinct schema-driven object/table format. It is not an alias or version of format 1.

The selected format is an environment property, not a per-record or per-handle preference. It must be persisted in DBLM metadata. Every handle opened on the same environment, including handles from other processes, must use the same value. A mismatch must fail open without modifying the environment. There is no implicit conversion, migration, or backward-compatibility conversion between formats. Existing environments without the format metadata are format 0.

Only values owned by DBLM's primary key/value store are governed by this setting. DBLM's index catalogs, Key Tags structures, rebuild journals, and other internal LMDB databases retain their own existing encodings.

## Format 1 design

Format 1 stores a complete JSON value as a self-contained, recursively encoded binary tree. It supports every JSON root kind: object, array, string, number, boolean, and null. Nested objects and arrays remain nested; the format must not flatten them into key/value rows.

### Record envelope

The initial envelope is a fixed 32-byte header containing:

| Field | Width | Meaning |
|---|---:|---|
| magic | 4 bytes | Format signature `FLJ1` |
| version | u16 | Binary record version, initially `1` |
| flags | u16 | Must be zero in version 1 |
| total_size | u64 | Exact record byte length |
| root_offset | u64 | Offset from record start to root node |
| reserved | u64 | Must be zero in version 1 |

All multi-byte integers are little-endian. Offsets are unsigned and relative to the beginning of the record, never process pointers. Readers validate the header, bounds, node lengths, and reserved fields before following offsets. Unknown versions, unknown mandatory flags, overflow, and out-of-range references are rejected as corrupt data.

### Node model

Each node begins with a 12-byte header: `type` (u8), `flags` (u8), `reserved` (u16), and `payload_length` (u64). The payload immediately follows. The payload is type-specific. Fields are serialized individually; the on-disk contract must not depend on compiler struct packing or host alignment. Version 1 requires zero flags and zero reserved bits unless a later format version explicitly assigns them.

Node types:

- `NULL`
- `BOOL`
- `NUMBER`
- `STRING`
- `OBJECT`
- `ARRAY`

Strings are UTF-8 byte sequences with explicit lengths; embedded NUL bytes are not terminators. Boolean values have canonical false/true encodings. Null has an empty payload. Object and array nodes contain directories followed by or referencing their child nodes. All child references are record-relative offsets plus explicit lengths, allowing validation without pointer assumptions.

### Object directories

An object payload begins with a u64 property count followed by fixed 32-byte directory entries. Each entry contains a record-relative key offset (u64), key length (u32), zero reserved field (u32), child-node offset (u64), and child-node length (u64). Key bytes and child nodes are stored elsewhere in the record and may be reached without decoding unrelated values. The directory is designed to support direct property lookup. The encoder specification must settle a deterministic key ordering and duplicate-key policy after confirming the existing JSON parser's semantics. The representation must preserve arbitrary nested values and must not impose a flat-object restriction.

### Array directories

An array payload begins with a u64 element count followed by one 16-byte directory entry per element: record-relative child-node offset (u64) and child-node length (u64). Element order is preserved. Empty arrays are represented explicitly. Nested arrays and arrays of objects are first-class values.

### Numbers and fidelity

JSON number handling must not silently lose information compared with the current parser and public API. The encoder implementation must first audit the current parser's number representation and define canonical encodings for signed integers, finite floating-point values, and any numeric lexemes that cannot be represented exactly by those types. Non-finite values are not valid JSON numbers. Round-trip tests must define the exact expected behavior for large integers, exponent notation, negative zero, and decimal precision before the format is frozen.

## Access model

The binary tree is intended to support path traversal without decoding the entire document:

- `address.city`: find `address` in the root object directory, then `city` in the nested directory.
- `orders[0].items[1].product`: follow object directories and array element directories along the path.
- `orders[].items[].product`: iterate only the arrays encountered while seeking the named child field in each object; do not decode unrelated object properties.

A later stage may compile repeated paths into reusable path descriptors. This stage does not define or expose a public path API.

## Runtime integration contract

When format 1 is integrated:

1. `dblm.set()` continues accepting the existing JSON input API. The input is parsed once, then encoded as format 1.
2. Secondary-index extraction reuses the already-parsed document; binary storage must not cause an additional JSON parse per index.
3. `dblm.get()` continues returning JSON text, preserving the public API. It decodes the stored binary tree to JSON text.
4. Index maintenance, Key Tags, transaction behavior, LMDB durability, and individual autocommit semantics remain unchanged unless a separately approved stage explicitly changes them.
5. Format 0 remains byte-for-byte behaviorally unchanged.

## Explicit non-goals

- No migration or conversion tool between formats.
- No compatibility layer that allows mixed formats in one environment.
- No schema/ObjDef system in format 1.
- No relational/table semantics in format 1; those belong to the separate reserved format 2.
- No public direct-field API in this specification stage.
- No changes to index catalog, Key Tags, or rebuild-journal persistence formats.

## Stage sequence

- Stage1011: this specification and architecture decisions.
- Stage1012: binary encoder/decoder and standalone round-trip/corruption tests.
- Stage1019: `jsonFormat` open option and persistent environment-format metadata.
- A subsequent stage integrates format-1 `dblm.set()`/`dblm.get()` storage while preserving index extraction from the parsed JSON tree.
- Later stages add direct nested-field/path access, secondary-index integration, and text-vs-binary benchmarks.

## Validation

This stage changes documentation only. No runtime tests are applicable. The next implementation stage must include round-trip tests for all JSON root types, deeply nested objects/arrays, UTF-8 and escaped strings, numeric edge cases, empty containers, and malformed/corrupt binary records. Native and WASM validation are required before format 1 is considered usable.
