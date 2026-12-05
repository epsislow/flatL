# Native Documentation Semantic Audit — Batch 5

## Scope

Continue the source-grounded audit for `sockets`, `http`, and `dom`. Compare the
native handlers, runtime transport/DOM ownership code, registry signatures,
existing tests, and current documentation. Do not change runtime behavior in
this documentation pass.

## Findings and changes

### `sockets`

- Corrected the `tcpConnect` native registry signature to
  `sockets.tcpConnect(host, port, timeoutMs?)`, matching the handler and the
  documented hostname/numeric-address support, 10-second default, and
  1–300,000 ms range.
- Re-emphasized that the returned socket ID is allocated before connection
  completion; clients must subscribe to `open`/`error` or inspect peer state.
- Added explicit UDP lifecycle notes for bind/source/bound-port/state/close,
  including that closing a socket does not retract datagrams already accepted
  by the OS.

### `http`

- Clarified `addFilePart` file-handle semantics: the complete file is copied
  from offset zero at call time, and the original file position is restored;
  the handle remains open.
- Clarified repeat-send behavior: each `send` performs a new synchronous
  request and replaces the previous response snapshot.
- Documented the exact meaning of `requestInfo.sent`: body changes reset it,
  while header and limit changes do not; it is not a freshness indicator for
  every request option.

### `dom`

- Documented the distinction between `disabled(control)` and `formFields()`
  for disabled fieldsets: `disabled()` observes the first-legend exception,
  while `formFields()` currently skips the disabled fieldset subtree in full.
- Clarified that explicitly selected disabled options remain present in
  `selectedOptions()`, while the implicit single-select fallback chooses the
  first enabled option; `options()` includes disabled options.
- Confirmed detached nodes retain document-owned handles until document close;
  existing mutation sections already describe reparenting, fragment transfer,
  and `setHtml` replacement.

## Validation

- Run focused HTTP and DOM suites through `bin/run_tests`.
- Run focused native socket/runtime regression ranges through `bin/run_tests`.
- Run `make -j2` and `make docs`.
- No runtime implementation or public native API behavior is changed. The
  `META_SIG` TCP connect declaration is corrected to match the existing native
  handler signature; this is metadata/documentation consistency only.

Validation completed:

- `bin/run_tests http dom -v -e`: 55/55 PASS.
- Socket/runtime regression coverage, run in bounded focused ranges:
  - `flvm[071-083]`: 13/13 PASS.
  - `flvm[084]`: 1/1 PASS after restoring the executable bit on its directly
    invoked `check_wasm_gate.sh` test helper (the archive had stored it as
    non-executable even though `case.toml` executes it directly).
  - `flvm[085-106]`: 21/21 PASS.
  - `flvm[107-113]`: 7/7 PASS.
  - `flvm[114-121]`: 8/8 PASS.
- Total socket/runtime range coverage: 50/50 PASS.
- `make -j2`: PASS.
- `make docs`: PASS, 85 generated sections.
