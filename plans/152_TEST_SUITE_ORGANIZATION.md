# 152 — Runtime test suite organization

## Decision

Name a test suite after the subsystem it verifies. Do not add an `flvm_`
prefix merely because the implementation is part of the FlatL VM/runtime.
The suite name and `categ` are separate dimensions.

| Suite | Responsibility |
|---|---|
| `flvm` | General VM/runtime integration and cross-subsystem behavior |
| `task` | Task lifecycle and task-facing APIs |
| `schedule` | Scheduler algorithms and dispatch ownership |
| `sync` | Mutex, Named Lock, Resource Lock, WaitGroup, Once, Atomic, RWLock and Barrier |
| `mq` | Message Queue delivery, settlement, retry, DLQ and queue lifecycle |

A performance test may belong to any subsystem suite and is marked with
`categ = "bench"`. Functional tests keep their normal category (usually
`default`). Never use a suite name to encode test execution category.

## Archive 646 migration

The MQ cases moved to `test/cases/mq/` (40 cases), task cases to
`test/cases/task/` (16), scheduler cases to `test/cases/schedule/` (3), and
three runtime lock integration cases joined the existing `sync` suite. Original
case IDs and `categ` values were preserved. Cross-subsystem and general runtime
tests remain in `test/cases/flvm/`.

The migration changes only test metadata/organization, case paths and
references to those paths in the Makefile/documentation. It does not change
production runtime code or public FlatL APIs.
