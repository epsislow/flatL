# Stage877 — DBLM ordered cursors

## Goal

Add explicit ordered iteration over the default LMDB database while preserving the Stage875 convenience KV API and Stage876 explicit transaction API.

## Public API

- `dblm.cursor(dbOrTransaction) -> cursor`
- `dblm.first(cursor) -> BOOL`
- `dblm.last(cursor) -> BOOL`
- `dblm.next(cursor) -> BOOL`
- `dblm.prev(cursor) -> BOOL`
- `dblm.seek(cursor, key) -> BOOL`: position at the first key greater than or equal to the supplied key (`MDB_SET_RANGE`).
- `dblm.cursorKey(cursor) -> STRING`
- `dblm.cursorValue(cursor) -> STRING`
- `dblm.cursorClose(cursor) -> BOOL`

Movement operations return false when no record exists at the requested position. `cursorKey` and `cursorValue` require a current position. Both copy LMDB bytes into FlatL-owned values.

## Ownership and lifecycle

- A cursor opened from a DB handle owns a read-only LMDB transaction and a reference to the shared environment. This provides a stable read snapshot until cursor close and allows the originating DB handle to close first.
- A cursor opened from an explicit transaction borrows that transaction. The transaction cannot commit or abort while borrowed cursors remain open (`dblm.tx.cursor_open`).
- Cursor handles use a separate numeric range and are bound to the creating FlatL task and OS thread.
- VM teardown closes all cursors before aborting outstanding transactions and releasing DB handles.
- No LMDB-mapped pointer is exposed to FlatL.

## Tests

- `dblm[13]`: ordered first/next/last/prev traversal and cursor close.
- `dblm[14]`: exact and range seek, including no key at or after the target.
- `dblm[15]`: cursor borrows an explicit write transaction and is closed before commit.
- `dblm[16]`: first/last on an empty database return false.
- `dblm[17]`: DB-backed cursor retains its snapshot/environment after the DB handle closes.
- `dblm[18]`: commit is rejected while a transaction-backed cursor remains open.

## Validation

- Native build: `make -j2 flvm flc jwt=0 tls=0`.
- Focused tests: `bin/run_tests 'dblm[1-5,7-18]' -v -e` (17/17 passed).
- Full FlatL suites and actual Emscripten/WASM build are not part of this stage; WASM must be verified by the user's Termux build.

## Not included

Key selectors, JSON_QUERY-based `find`/filtered `count`, multiple named DBIs, write cursors and FLEditor IndexedDB persistence/export.

## Follow-up

Stage878 completed the previously deferred key-selector and JSON_QUERY query layer (`dblm.find` and the filtered `dblm.count` overload). See `stage878-dblm-query-selectors.md`.
