# Native documentation API coverage audit

## Goal

Bring native module documentation to a consistent reference standard modeled
on `doc_src/natives/http.md`: a complete function summary table near the top,
followed by individual behavior explanations, argument/return contracts,
important lifecycle and failure semantics, and practical FlatL examples.

The native registry in `src/lib/native_registry.c` is the authoritative list of
public native names and signatures. Implementation files, headers, existing
regression tests and runnable examples are the sources for behavioral details.
Documentation must not infer unsupported behavior from a function name.

## Archive 649 — first documentation correction pass

- Rewrote `doc_src/natives/task.md` as a full API reference. It now lists all
  twelve registered task natives: `spawn`, `wait`, `sleep`, `state`, `result`,
  `spawnFor`, `spawnForMode`, `spawnForLimit`, `stopFor`, `cancelFor`, `cancel`
  and `shutdown`.
- Added numeric task-state and termination tables; documented task and
  subscription handle distinction; deep-copy and parameter-count rules;
  scheduler-safe-point cancellation; scheduler-managed sleep; result object
  fields; event source kinds; event subscription options and overflow policies;
  graceful stop/cancel/shutdown differences; and common diagnostics.
- Added `examples/task_lifecycle/observe_result.fl` and mirrored it into the
  FLEditor example tree.
- Completed the `mq` function table with `mq.sendLock` and `mq.sendUnlock`, and
  added a dedicated explanation/example for the queue-wide producer gate,
  ownership and explicit unlock requirement.
- Added a complete family-level API index to `doc_src/natives/sync.md`, listing
  every registered Mutex, Named Lock, Resource Lock, RWLock, WaitGroup, Once,
  Atomic and Barrier function before the detailed family sections.
- Added the two executor-facing VCX natives `vcx.bindCallParams()` and
  `vcx.copyCallReturn()` to the function table and documented their bytecode
  metadata requirements and intended advanced-executor use.
- Added all four CSV format setters (`setSeparator`, `setLineEndings`,
  `setEncoding`, `setQuote`) to a dedicated API table and documented accepted
  values, automatic-detection reset and reader/writer applicability.
- Added individual function explanations for `hash.digest`,
  `hash.randomBytes`, `enc.encode`, `enc.decode`, and each JSON parser/query/
  serializer function.

## Validation and audit policy

- Build generated documentation with `make docs` and inspect generated native
  sections.
- Compile the new task result example with `bin/flc`. Task natives require a
  runtime-owned scheduler; running the bytecode through the direct one-shot
  `bin/flvm` path is not a valid execution test for this example.
- Run the focused `task`, `mq`, `csv`, `vcx`, `json`, `hash` and `enc` suites
  through `bin/run_tests`.
- Cross-check all 479 `META_SIG` native registry entries against their native
  module documentation; this pass found no registered function name without a
  corresponding documentation mention.
- Keep API tables synchronized with `src/lib/native_registry.c`; where a
  module's API is grouped into several primitive families, provide one complete
  index table plus detailed family sections.

This is the first correction pass, not a claim that every paragraph in every
native module has been independently re-audited. The remaining native pages
should be checked against the registry and implementation in subsequent
focused documentation passes.


## Archive 650 — remaining native module inventory pass

- Re-audited all native module pages against `src/lib/native_registry.c`.
  The registry currently contains 479 `META_SIG` entries across 30 modules.
- Completed the `dom.md` API overview: it now lists all 46 registered DOM
  functions, including node metadata aliases, serialization/property access,
  node creation, tree mutation, attribute/data/property mutation, fragments
  and cloning. The following reference sections already explain these
  operations in detail and include practical FlatL snippets.
- Added the missing `mq` entry to the native module catalog in
  `doc_src/natives/README.md`, so the catalog now links the MQ reference along
  with task, channel and synchronization runtime modules.
- Checked every registered function against a function row in its module's
  API table. Result: 479/479 entries represented; no missing table rows.
- Checked all 30 registered module IDs resolve to a corresponding native
  documentation page (`math.trig` → `math.trig.md`,
  `math.stats` → `math.stats.md`, `math.mdim` → `math_mdim.md`).
- This pass is documentation-only; no native implementation, public API,
  runtime behavior, or test category changed.


## Semantic audit continuation

The behavioral audit is tracked separately in [Plan 156](156_NATIVE_DOCUMENTATION_SEMANTIC_AUDIT.md). Archive 651 completes its first focused batch (`re`, `channel`, `executor`, `enc`, `hash`); registry coverage alone is not treated as proof that behavior has been audited.
