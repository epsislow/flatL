# Native documentation semantic audit

## Goal

Verify that native-module documentation describes actual runtime behavior,
not just the registered names and signatures. For each function, compare its
argument parsing, accepted value types, return value, state/lifecycle effects,
limits, error details, and host availability with the implementation and
focused regression tests. Keep the public registry as the API inventory source;
use native handlers, shared helpers, runtime code, tests, and runnable examples
as behavioral evidence.

## Archive 651 — semantic audit batch 1

### `re`

- Cross-checked `mod_re.c` and the focused `re` regression cases.
- Clarified that patterns, subjects and replacements are byte-oriented STRING
  inputs and that PCRE2 is compiled without UTF/UCP options.
- Documented the exact `re.match` selection rule: PCRE2 searches normally,
  then the native accepts the first match only when its start offset is zero;
  use `re.find` for a match later in the subject.
- Clarified positional capture-list behavior, empty strings for unmatched
  optional captures, global replacement, PCRE2 replacement tokens, and
  replacement/no-match behavior.
- Added `re.split` edge cases: preserved leading/adjacent/trailing empty
  fields, empty subject, zero-width delimiter advancement by one byte, and
  the 1024-part bound.

### `channel`

- Cross-checked `mod_channel.c`, `flat_channel.c`, runtime channel scheduling
  and lifecycle paths, and focused channel tests `flvm#027`–`#029`.
- Tightened the argument contract: Channel IDs are positive exactly
  representable integer NUMBER handles; keys are non-empty bounded strings.
- Added a per-function failure table distinguishing malformed arguments,
  missing keys/handles, transaction misuse, allocation failures and the
  scheduler wait/retry path.
- Added a runnable transaction example demonstrating `revert` restoring the
  original snapshot while retaining ownership, followed by a later commit.
- Clarified that Channel IDs are runtime-local handles, not globally unique
  persistent identifiers.

### `executor`

- Cross-checked `mod_executor.c`, `flat_executor.c`, and executor-context
  regression coverage.
- Documented no-argument/context requirements, unique versus global scope
  intent, numeric body-block return, LIFO pairing, the 32-frame bound and
  panic-unwind cleanup behavior.

### `enc` and `hash`

- Cross-checked `mod_enc.c`, `flat_enc.c`, `mod_hash.c`, and focused tests.
- Documented case-sensitive exact scheme/algorithm names, byte-level data
  handling, exact URL form/component safe-byte sets and plus handling.
- Clarified that `hash.randomBytes` advances the VM-shared seeded RNG state
  and is not a cryptographically secure source.

## Validation

- `bin/run_tests re -v -e`: PASS (8/8).
- `bin/run_tests hash -v -e`: PASS (4/4).
- `bin/run_tests enc -v -e`: PASS (7/7).
- `bin/run_tests flvm[027-029] -v -e`: PASS (3/3).
- `bin/run_tests flvm[007] -v -e`: PASS (1/1).
- `make docs`: PASS (85 sections).
- No native implementation or public API was changed.

## Remaining work

Continue the semantic audit in focused batches. Priority candidates are
`file`, `fs`, `path`, `env`, `bytes`, `date`, `clock`, `str`, `list`, `obj`,
`math` families, `csv`, `dom`, `sockets`, `http`, `task`, `sync`, `mq`, `vcx`
and `json`. For each batch, distinguish facts verified in source/tests from
host-dependent behavior and document gaps rather than inferring them.
