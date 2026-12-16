# Stage1027 — DBLM FLJ1 `get()` JSON-text boundary

## Scope

- Preserve the public `dblm.get(db, key)` contract: STRING containing JSON text, or null for a missing key.
- For `jsonFormat: 1`, validate/decode the stored FLJ1 value and serialize it to compact JSON text before returning.
- Never expose raw FLJ1 storage bytes through the public API.
- Keep `jsonFormat: 0` byte-for-byte unchanged.
- Keep `find()` decoding only rows that survive query evaluation and pagination; count/delete paths do not decode values for public return.

## Implementation

The native `dblm.get` wrapper reads the environment's persisted JSON format. For format 1 it decodes with the existing FLJ1 codec, stringifies the decoded FlatValue, and returns a FlatL STRING. The runtime storage layer remains byte-oriented and continues returning raw stored bytes internally. Missing keys preserve the existing null result.

## Validation

Case #226 covers object, array, and scalar values, missing keys, and format-0 compatibility.

## Boundary

No storage format, LMDB schema, index catalog, Key Tags behavior, or query planner behavior changes in this stage.
