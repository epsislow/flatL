# Native module `env`

Read **environment variables** and **program argv**. **Optional** — declare before use:

```text
use native env
```

**Availability:** native ✅ · WASM **partial** (Settings map / Program args only). Matrix: [README.md § WASM](./README.md#wasm-availability).

Values are **STRING** only. There is **no** `env.set` in the language: configure the host (`--env`, process env, `case.toml` `[env]`, or FlEditor **Settings → Env**). The runtime stages a per-VM copy of the override map and program arguments when the VM is created; native process-environment fallback is queried through `getenv` when a key is not present in that map.

| Host | How `env.get` / `env.has` see values |
|------|--------------------------------------|
| `flvm` / `flatl` | Process environment **plus** `--env KEY=VAL` overrides (override wins) |
| Test runner | Same; `[env]` in `case.toml` injects process env for the child |
| FlEditor (WASM) | Settings → Env map only (no OS process env) |

Program args (`env.args` / `env.argc`) come from CLI tokens after `--` (or after the `.fb` / `.fl` path), or from FlEditor **Program args**.

Recoverable failures → **PANIC** with reason **`env.<fn>…`** unless the line has **`?`** / **`~`** ([SPECIFICATION.md](../SPECIFICATION.md) §1.2.2).

## Functions

| Call | Returns | Panic (no modifier) |
|------|---------|---------------------|
| `env.has(name)` | BOOL | **`env.has.args`** — bad type / empty name |
| `env.get(name)` | STRING | **`env.get.missing`** if key absent; **`env.get.args`** on bad name |
| `env.get(name, default)` | STRING | Value or **default** (STRING); **no** panic on missing |
| `env.argc()` | NUMBER | — |
| `env.args()` | LIST of STRING | **`env.args.args`** if call has arguments; **`env.args.memory`** on alloc failure |

### `env.has`

```text
use native env

#main
  io.outln(env.has('PATH'))
  io.outln(env.has('FLAT_ENV_DOES_NOT_EXIST'))
  # Non-STRING arguments panic with env.has.args.
  OK
```

### `env.get`

```text
use native env

#main
  # panic if missing:
  url = env.get('API_URL')
  # or default:
  mode = env.get('MODE', 'dev')
  io.outln(url)
  io.outln(mode)
  OK
```

CLI:

```bash
bin/flvm --env API_URL=https://example.test --env MODE=prod out.fb
bin/flatl crun --env API_URL=https://example.test program.fl
```

### `env.argc` / `env.args`

```text
use native env
use native list

#main
  io.outln(env.argc())
  xs = env.args()
  io.outln(list.get(xs, 0))
  OK
```

```bash
bin/flvm out.fb -- input.txt --flag
bin/flatl crun program.fl -- input.txt --flag
# flvm also accepts bare trailing tokens (no --); flatl requires -- (because of -o etc.)
bin/flvm out.fb input.txt --flag
```

`env.args` is **not** the list of environment variable names — it is the program’s positional argv. Arguments preserve their order and are returned as STRING values. With no arguments, `env.args()` returns an empty LIST and `env.argc()` returns `0`.

### Limits and empty values

- Up to **128** distinct override keys are staged per VM.
- Each staged override key is limited to **256 bytes**, each staged override value to **8192 bytes**, and there can be at most **128** distinct staged overrides. These limits apply to the override map; `env.get` / `env.has` also query the native process environment when enabled.
- Up to **64** program arguments are staged.
- `env.has(name)` is `true` when the key exists even if its value is the empty STRING. Environment names are required to be non-empty STRINGs; the override-key size limit is not a separate read-time validation rule.
- `env.get(name, default)` returns the empty STRING when the key exists with an empty value; the default is used only when the key is absent. The default argument must itself be a STRING.
- Environment names are matched case-sensitively by the runtime's string comparison; the host OS may impose its own environment-name conventions. Process-environment values are copied through an 8192-byte result buffer, so values longer than that are truncated by the current native lookup path.

### Contract (native ↔ FlEditor)

| Rule | Detail |
|------|--------|
| `--env KEY=VAL` | Before the program path; repeatable; **overrides** process env for that key |
| Program args | Prefer **`--` then args** on both `flvm` and `flatl`; `flvm` also accepts bare trailing tokens |
| Native process env | `env.get` may read OS `getenv` when no override |
| **WASM / FlEditor** | **Never** reads OS/process env — only Settings→Env map + Program args injected at Run (`flat_wasm_env_*`) |
| Quoting (FlEditor) | Program args field: space-separated; `"…"` / `'…'` keep spaces (`splitProgramArgs`) |

Smoke: `make fleditor-wasm-env-smoke`. Cases: `test/cases/env/010`–`014`.

## Test runner `[env]`

```toml
[env]
API_URL = "https://example.test"
TOKEN = "secret"
```

The runner exports these into the child process environment so `env.get` sees them (separate from putting `--env` on the `run=` line).

## FlEditor

**Settings → Env** (global `localStorage` key `flatl-fleditor-env-prefs`): key/value list, **sensitive** (hide value + Copy), **Program args**, injected at **Run**. Details: [FLEDITOR.md](../FLEDITOR.md) § Settings.

## Related

- Build toggle: `make … env=0` → `-DFLAT_WITH_ENV=0`
- Implementation: `src/lib/mod_env.c`, `src/common/flat_env.c`
