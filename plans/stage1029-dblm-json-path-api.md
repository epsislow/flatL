# Stage1029 — DBLM Format-Independent JSON Path API

## Goal

Make `getPath`, `setPath`, and `delPath` independent of the DBLM internal JSON storage format. The same public path syntax and semantics apply to format 0, format 1, and future formats.

## Public path grammar

- `$` selects the complete document.
- `.property` selects an object property.
- `."property name"` selects a quoted object property name.
- `[index]` selects an existing array element using a zero-based index.
- `[<]` and `[>]` are operation-specific array-edge selectors.
- JSON_QUERY predicates and wildcards are not accepted.

## Operations

### getPath

Reads one selected value and returns compact JSON text. Missing records or paths return null. Root selection uses `$`.

### setPath

- `$` replaces the complete document.
- A final object property may be created or replaced.
- Intermediate object properties must exist.
- `[index]` replaces an existing array element.
- `[<]` prepends to an existing array.
- `[>]` appends to an existing array.
- The supplied value must be valid JSON.

### delPath

- Deletes an existing object property or array element.
- `[index]` deletes and compacts the array.
- `[<]` deletes the first element; `[>]` deletes the last.
- Deleting `$` is rejected; use `dblm.del()` for the complete record.

## Implementation

For format 0, parse the stored JSON text into the common Flat JSON value model. For format 1, `getPath` keeps zero-copy FLJ1 traversal and decodes only the selected subtree; `setPath` / `delPath` decode the document into the common value model for structural changes. Apply mutations using copy-on-write collection helpers, stringify the result, and submit it through `flat_dblm_set()`. This keeps format-specific encoding inside DBLM and reuses the established transaction, secondary-index, and unique-constraint write path.

## Tests

Case #228 exercises both format 0 and format 1: object and array paths, root selection/replacement, missing paths, final property creation, indexed replacement, prepend/append, property/index/edge deletion, and format parity.

## Boundaries

- No change to JSON_QUERY grammar (`[*]` and `[] len` remain query-only).
- No separate appendPath or insertPath API.
- No automatic creation of intermediate objects or sparse arrays.
- No durability, autocommit, transaction, LMDB schema, or secondary-index semantic changes.
