# UIB1-v13 — terminal resize and EOF lifecycle events

## Added
- `uibash.on(termId, 'resize', handler, ...)` and `uibash.on(termId, 'eof', handler, ...)` subscriptions.
- Resize event payload is a two-element list `[rows, columns]`.
- Session terminal dimensions are retained and exposed by `uibash.getSize(termId)`, returning `null` until known.
- EOF state is retained and exposed by `uibash.isEof(termId)`.
- EOF notification is emitted once; subsequent polls return the EOF flag without repeated events.
- Resize/EOF subscriptions use a one-entry `DROP_OLDEST` queue so a slow handler receives the newest state snapshot and EOF is not blocked behind a stale resize.
- Terminal size is cached on every successful poll, not only on resize edges; entering a fresh terminal lease resets the prior size/EOF/input decoder epoch.
- Poll publication order sends key readiness before EOF when both are observed in the same poll cycle.
- Added PTY integration test #14 for resize payload and one-shot EOF behavior.

## Existing behavior preserved
- All event subscriptions continue to use Event Broker SERIAL dispatch.
- No new scheduler, dispatcher, thread, or blocking poll was introduced.
- `uibash.pollInput()` remains nonblocking and host-driven.

## Validation
- `make flc -j2 uibash=1`: passed.
- `make flvm -j2 uibash=1` with reduced optional dependencies: passed.
- `bin/run_tests uibash -v -o`: 14/14 passed.
- `make flc` and reduced-dependency `make flvm` with `uibash=0`: passed.
- PTY resize/EOF integration test #14: passed.
- `git diff --check`: passed.
- Patch application against a fresh UIB1-v12 extraction: passed.
- ZIP integrity: passed.
