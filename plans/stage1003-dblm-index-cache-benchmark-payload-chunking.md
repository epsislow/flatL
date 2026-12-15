# Stage1003 — DBLM Index-Cache Benchmark Payload Chunking

## Goal

Allow the Stage1002 catalog-size benchmark to compile at the full supported
index count (up to 32) without exceeding FlatL compiler limits for native
payload size or source-line length.

## Change

- Build the insert and update JSON documents at runtime from short string
  fragments generated one field at a time.
- Keep the base record fields and every fixed additional indexed field
  identical between cache modes.
- Only `state` differs between the insert and update documents; additional
  indexed fields remain unchanged.
- Keep fixture insertion, index definitions/build/checks, update loop,
  individual autocommit behavior, LMDB durability, and measured timer boundaries
  unchanged.

## Validation

- `sh -n test/bench/dblm_index_cache_compare.sh`.
- Generate the 32-index source with a compiler stub and verify the longest
  generated source line remains short; actual FlatL compilation and execution
  must be confirmed by the user's Native PC/WSL run.

## Scope

Benchmark generation and plan documentation only. No DBLM runtime or LMDB
behavior changes.
