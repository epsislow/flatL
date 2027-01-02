# flatL toolchain — build & CLI

Documentation index: [README.md](./README.md) (English).

Run all commands from the **repository root** (directory containing `Makefile` and `include/flat.h`).

Built programs are written to **`bin/`** (gitignored). Requires **gcc**, **make**, and a POSIX shell (WSL/Linux) for the default **`make test`** workflow — see [Portability](#portability-windows-shell-and-io-tests) below. The native HTTP module (when enabled) additionally requires **libcurl development headers and libraries** (`libcurl` package on Termux); `pkg-config libcurl` is used when available.

## Build

```bash
make help         # list all make targets (recommended first run)
make              # compile only: flc, flvm, mkfb, run_tests + fixtures (no tests run)
make tools        # flc, flvm, mkfb only (+ fbdump when AM-1.0 lands)
make test         # compile, then ./bin/run_tests (flc + flvm)
make test-mjs      # all standalone FLEditor .mjs tests (Node.js + Emscripten/WASM)
# Optional override: make test-mjs FLEDITOR_TEST_NODE=/path/to/node
# (On WSL with EMSDK on PATH, Make defaults to scripts/fleditor_linux_node.sh — bare `node` can hit Permission denied.)
make test-flatl   # same cases via [flatl] in case.toml (see run_tests --flatl)
make clean        # remove bin/ (native objects + test bytecode) and generated min_ok.fb copies
make clean-fb     # remove *.fb files recursively under bin/test-fb/
make rebuild      # clean + all (+ fleditor-wasm if emcc on PATH)
make V=1 rebuild  # same, but print full compiler / tool command lines
```

By default Make is **quiet**: it prints a `recipe:` line and one `OK`/`SKIP` line per step. Pass **`V=1`** for classic verbose command echo.

**Recipe marks** (disabled optional modules are omitted from the list):

| Mark | Meaning | Examples |
|------|---------|----------|
| **`name+`** | Bundled / in-tree sources compiled into the binary | `dom+` (`dom_compile=1`), `re+` (`re_compile=1`), `enc+`, `hash+`, `dbsl+` (`dbsl_compile=1`) |
| **`name*`** | Linked against a **system** library | `dom*` (`dom=1 dom_compile=0`), `re*` (`re=1 re_compile=0`), `http*` (libcurl), `dbsl*` (`dbsl_compile=0`, system SQLite), `math_gpu*` (`math_gpu=1`, Vulkan loader) |
| bare name | Optional module with no third-party link mode | `env`, `path`, `fs` |
| `(none)` | All listed optionals are off | `make rebuild http=0 dom_compile=0 …` |

Default quiet line includes `dbsl+` for the bundled native SQLite dependency.

### Optional modules (`http=0`, `dom_compile=0`)

Some native modules can be left out of the toolchain at build time. Flags are **lowercase** Make variables on the same command line:

```bash
make rebuild http=0          # recommended when toggling (clean + build)
make rebuild-native http=0   # bin/* only, no emcc
make fleditor-wasm http=0    # WASM build without http (Fetch transport omitted)
```

With `http=0`:

- `mod_http` / libcurl (native) or Fetch transport (WASM) are **not** linked
- `use native http` is an unknown module at compile time
- `flc --mods`, `flvm --mods`, `flatl --mods`, and WASM `flat_wasm_mods()` omit `http`

Prefer **`make rebuild http=0`** (or `rebuild-native`) when switching between builds with and without HTTP. There is a single `bin/` tree; Make does not keep separate object caches per feature set.

The native SQLite dependency is enabled by default and bundled from the official
SQLite 3.55.0 amalgamation in `external/sqlite/`:

```bash
make rebuild                         # dbsl=1 dbsl_compile=1 (bundled SQLite)
make rebuild dbsl_compile=0          # system SQLite via pkg-config sqlite3
make rebuild dbsl=0                  # omit SQLite entirely
```

`dbsl_compile=0` requires the system SQLite development package and its
`sqlite3.pc` pkg-config metadata. SQLite is intentionally not part of the
Emscripten/WASM build. This build-integration stage supplies the SQLite
native dependency; the FlatL `dbsl` language API is introduced in a later stage.

The HTML DOM module defaults to the **bundled** Lexbor subset in `external/lexbor/` (`dom_compile=1`):

```bash
make rebuild                   # default: DOM on, bundled Lexbor
make rebuild dom_compile=0     # no DOM
make rebuild dom=0             # no DOM (even if dom_compile stays 1)
make rebuild dom=1 dom_compile=0   # native system Lexbor (pkg-config / -llexbor)
```

`dom_compile=1` defaults `dom` to `1`. Explicit `dom=0` still disables DOM. The bundled build is also the supported way to include DOM in WASM; `dom=1` without `dom_compile=1` expects a native system Lexbor installation (native builds only). When DOM is disabled, `use native dom` is rejected at compile time and the `test/cases/dom/*` cases are skipped through `mods = "dom"`.

Vulkan GPU expressions default **off** (`math_gpu=0`). Enable for native builds only (not Emscripten):

```bash
make rebuild math_gpu=1    # links Vulkan; registers use native math_gpu
make rebuild math_gpu=0    # omit module (default)
```

`math_gpu=1` requires Vulkan development headers (`vulkan/vulkan.h`); the loader is linked with `-lvulkan` unless you override `VULKAN_CFLAGS` / `VULKAN_LIBS`. When disabled, `use native math_gpu` is rejected at compile time. API reference: [natives/math_gpu.md](./natives/math_gpu.md). Regression suite: `make math_gpu=1 flvm flc bin/libflat_math_gpu.so run_tests -j4` then `bin/run_tests -e math_gpu -y4` (cases declare `mods = "math_gpu"` where needed; device capability gates use `gpu:f64`, `gpu:s64`, … from `bin/flvm --gpuflags`).

List modules built into the current binaries:

```bash
bin/flvm --mods
bin/flc --mods
bin/flatl --mods
```

Output is one module id per line (lowercase). For **native vs FlEditor/WASM** (✅ / partial / ❌) see the matrix in [natives/README.md § WASM availability](./natives/README.md#wasm-availability).

### Test skips via `mods=`

In `case.toml`, declare required modules:

```toml
mods = "http"
# or: mods = "http,csv"
# or: mods = "math_gpu"
```

`bin/run_tests` reads `bin/flvm --mods` (fallback `flc` / `flatl`) once per session. Cases whose `mods=` list a module **not** present are **skipped** (counted separately), not failed. All `test/cases/http/*` cases set `mods = "http"`.

| Target | Effect |
|--------|--------|
| `make` / `make all` | Build all `bin/*` + on Unix **`bin/libflat_math*.so`**, **`bin/libflat_list.so`** + regenerate `min_ok.fb` fixtures |
| `make tools` | `flc`, `flvm`, `mkfb` only |
| `make flvm` / `flc` / `mkfb` / `run_tests` | Single binary |
| `make fixtures` | Run `mkfb` for test/example `.fb` |
| `make io_generate_tests` | Build `io_generate_tests` and rewrite `test/cases/io/*` from C catalog |
| `make test` | **Runs** the full suite via **`flc` + `flvm`** (default) |
| `make test-mjs` | Runs all standalone FLEditor `.mjs` tests; includes WASM and WebSocket E2E tests (requires Node.js 22+ and Emscripten). Uses `FLEDITOR_TEST_NODE` (default: `node`), independently of the Linux-only `NODE` selector used by the FLEditor server. |
| `make test-flatl` | Same **101** cases; pipelines use **`[flatl]`** in `case.toml` when set (`crun` or `compile`+`run`), else fallback — `run_tests --flatl` |

| Binary | Role |
|--------|------|
| `bin/flc` | Compiler: `.fl` → FGIR → `.fb` (follows `use` in file headers) |
| `bin/flvm` | Virtual machine: runs `.fb` |
| `bin/flatl` | Driver: `compile`, `run` (`.fb` only), `crun` (`.fl` → compile + run) |
| `bin/run_tests` | Discovers and runs tests under `test/cases/` |
| `bin/mkfb` | Emits minimal `.fb` fixtures (`--min-ok`) |
| `bin/fbdump` | Static disassembler for an existing `.fb` (see [Bytecode inspection](#bytecode-inspection-fbdump--flc---dump-bc)) |
| `bin/io_generate_tests` | Regenerates I/O test stubs under `test/cases/io/` (portable C; no Bash) |

## `use` (multi-file compile)

`flc` and `flatl compile` **link** the entry `.fl` plus any modules referenced by **`use "path" as #Prefix`** in file headers. Paths are resolved **only relative to the file that contains each `use` line** (see [SPECIFICATION.md §1.2](./SPECIFICATION.md#12-source-units-use)).

```bash
flc -o out.fb examples/use_demo/program.fl
flc --check examples/use_demo/program.fl
flc -v -o out.fb examples/use_demo/program.fl          # or --verbose; link errors: extra path on stderr
flatl compile -o out.fb examples/use_demo/program.fl
flatl compile --check examples/use_demo/program.fl
```

Tests: `test/cases/use/` (suite `use`). Normative rules: [SPECIFICATION.md §1.2](./SPECIFICATION.md#12-source-units-use).

## `flatl` driver (optional UX)

`flc` and `flvm` remain the low-level tools. **`flatl`** wraps the same library code in-process (no extra shell for these subcommands).

```bash
flatl compile [-v|--verbose] [--time] [--check] [--each] [-o out.fb] program.fl ...
flatl run [-r|--runtime] [-t|--threads N] [--trace] [--trace-vars] [--time] program.fb
flatl crun [-r|--runtime] [-t|--threads N] [--trace] [--trace-vars] [--time] [-o out.fb] program.fl
```

| Subcommand | Input | Behavior |
|------------|--------|----------|
| **compile** | `.fl` | Same as `flc -o out.fb program.fl`; **`--check`** and **`--each`** behave like **`flc`** (**`--each`** requires **`--check`**; **`-o`** ignored with **`--check`**). |
| **run** | **`.fb` only** | Same as `flvm`. Passing a `.fl` file exits **2** with a hint to use **crun**. |
| **crun** | **`.fl` only** | Compile to `.fb`, then run. The `.fb` file is **kept** after exit (not deleted). |

**Output path for crun**

- With **`-o path.fb`**: write there, then run that file.
- Without **`-o`**: write under the same temp search order as `run_tests` (`TMPDIR`, `TEMP`, `TMP`, …, then `{repo}/.flatl_run_tmp`), filename `flatl_<pid>_<tick>.fb`. After a successful compile, prints `flatl: wrote <path>` on **stderr**.

**Runtime execution flags** (for `run` and `crun`, also available on `flvm`):

- `-r`, `--runtime`: execute through a one-shot FlatRuntime with the cooperative scheduler and Task/Channel bridge.
- `-t N`, `--threads N`: execute through a native FlatRuntime worker pool with N worker threads (1..256); requires `-r`.
- Without these flags, the existing standalone VM execution remains the default. `-t` is not available in WASM builds.

**Trace flags** (for `run` and `crun`): `--trace`, `--trace-vars` — same meaning as `flvm`.

**Tests**

- **`make test`** (**101** cases): pipelines use **`flc`** and **`flvm`** from each `case.toml` (default contract).
- **`make test-flatl`**: for **`kind = pipeline`**, uses optional **`[flatl]`** in each `case.toml` when present; otherwise falls back to auto **`flatl compile`** + **`flvm` → `flatl run`** substitution (see below).
- Six smoke cases under `test/cases/flatl/` target **`flatl`** subcommands directly:

```bash
bin/run_tests flatl -v
make test-flatl
```

## Building on Windows (Command Prompt)

**`make` is not available in plain `cmd.exe`.** Pick one of these:

### Option A — WSL (recommended)

Install [WSL](https://learn.microsoft.com/en-us/windows/wsl/), open **Ubuntu**, clone the repo inside Linux home (e.g. `~/flatL`), then:

```bash
sudo apt update && sudo apt install -y build-essential
cd ~/flatL && make && make test
```

Same workflow as Linux; pipeline tests behave like CI.

### Option B — MSYS2 / MinGW (`make` works in that shell)

1. Install [MSYS2](https://www.msys2.org/).
2. Open **MSYS2 UCRT64** (or MINGW64) and install tools:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc make mingw-w64-ucrt-x86_64-curl unzip
```

(`curl` for default **`http*`**; use **`make rebuild http=0`** without libcurl. **`unzip`** for **`make fetch-uiweb-deps`** when building **`UIWEB=1`**.)

3. From the repo root (path like `/c/Users/you/flatL`):

```bash
make tools
```

Pipeline `run = "VAR=value …"` requires a **POSIX shell**. **`bin/run_tests`** on Windows looks up **`sh.exe`** on `PATH` and runs the full line through **`sh -c '…'`** (`flat_port_win.c`); use **MSYS2 UCRT64** (or put **`msys2/usr/bin`** on `PATH`) so **`make test`** matches Linux/WSL.

### Option C — Native `cmd` + MSVC (`cl`)

1. Open **“x64 Native Tools Command Prompt for VS”** (Visual Studio Build Tools).
2. `cd` to the repo root.
3. Create output folder: `mkdir bin`
4. Build **compiler + VM** (one line each; run from repo root):

```bat
cl /nologo /W3 /std:c11 /Iinclude /Fe:bin\flc.exe src\flc\main.c src\common\parse.c src\common\compile.c src\common\flat_str.c src\lib\native_registry.c src\lib\native_util.c src\common\fb_format.c

cl /nologo /W3 /std:c11 /Iinclude /Fe:bin\flvm.exe src\flvm\main.c src\common\fb_format.c src\common\vm.c src\common\value_pool.c src\common\value_collection.c src\common\value_ops.c src\common\value_parse.c src\common\value_format.c src\common\value_io.c src\common\value_json.c src\common\flat_str.c src\lib\native_registry.c src\lib\native_util.c src\lib\native_dispatch.c src\lib\mod_io.c src\lib\mod_str.c src\lib\mod_json.c
```

Optional **`mkfb`**: `cl ... /Fe:bin\mkfb.exe src\mkfb\main.c src\common\fb_format.c`

**`run_tests`** on native Windows also needs `flat_port_win.c` and the runner sources (see `Makefile` `RUN_TESTS_SRCS`). Full suite still relies on shell pipelines in `case.toml`; WSL is easier for **`make test`**.

Usage:

```bat
bin\flc.exe -o out.fb examples\program.fl
bin\flvm.exe out.fb
```

**Tests fail with `flc` or `flvm` exit `-1073741571`:** Windows **stack overflow** (`0xC00000FD`). Typical causes: old `flc` with **`FgirProgram` on the stack**, or JSON **`parse_simple_list`** token buffer on the stack (~4 MiB). Sync and rebuild `make clean && make all`. Quick check: `bin/flc.exe -o out.fb test/cases/e2e/001_hello_ok/program.fl` → **0**; json cases should no longer crash the VM.

**Exit 127, no version line printed:** (1) Invoke the file you see in `ls`: **`./bin/flc.exe --version`** if only `flc.exe` exists. (2) If still silent/127, the binary may be an **old build** that kept **`FgirProgram` on the stack** (Windows stack overflow before any output). Sync `src/flc/main.c` (heap IR + early `--version`), then `make clean && make flc`. Confirm from cmd: `cmd //c D:\\wamp64\\www\\flatL\\bin\\flc.exe --version`. `ldd bin/flc.exe` should show only system DLLs (no missing `libgcc`).

**Slow `run_tests.exe`:** each case runs **two** shell subprocesses (`flc` then `flvm`); on Windows `cmd /c` is slower than Linux `sh`. Use filters while developing: `bin\run_tests.exe e2e[1] -v`.

**`-v` from MSYS2 UCRT64:** `cd /d/wamp64/www/flatL && ./bin/run_tests.exe -v` (same as from cmd; avoid relying on a non-existent `make tests` target — use **`make test`**).

### Option D — Native `cmd` + GCC (MinGW in `PATH`)

If `gcc` is on `PATH` (e.g. from MinGW, not MSYS shell):

```bat
set OS=Windows_NT
mkdir bin
gcc -Wall -Wextra -std=c11 -Iinclude -o bin/flc.exe src/flc/main.c src/common/parse.c src/common/compile.c src/common/flat_str.c src/lib/native_registry.c src/lib/native_util.c src/common/fb_format.c
```

Use forward slashes or escaped backslashes; link **`src\port\flat_port_win.c`** for tools that need `flat_port` (`run_tests`, generators). For **`flvm`**, use the same source list as in the `Makefile` `VM_SRC` rule (no `flat_port`).

---

## `flvm`

```bash
bin/flvm --version
bin/flvm program.fb
bin/flvm --trace program.fb
bin/flvm --time program.fb
bin/flvm --max-steps 1000000 program.fb          # opcode log → stderr
bin/flvm --trace-vars program.fb     # opcode + variables → stderr
bin/flvm -r program.fb               # cooperative FlatRuntime scheduler
bin/flvm -r -t 4 program.fb          # native worker pool with four threads
```

Program output uses **`io.outln(...)`** and **`io.outvar(name)`** on **stdout** (see [LANGUAGE_TYPES.md §8](./LANGUAGE_TYPES.md#8-io-output--debug)).

| Exit | Meaning |
|------|---------|
| 0 | Success (`OP_OK`) |
| 1 | Load/bytecode error, unknown opcode |
| 2 | Logical failure (`OP_FAIL` or unmapped guard) |

See [SPECIFICATION.md §5](./SPECIFICATION.md#5-virtual-machine-flvm) for opcode behavior.  
Value types (STRING REF, NUMBER, BOOL): [LANGUAGE_TYPES.md](./LANGUAGE_TYPES.md).

## `flc`

```bash
bin/flc --version
bin/flc --dump-ir program.fl      # FGIR after link (includes use modules)
bin/flc --dump-bc program.fl      # compile + disassemble bytecode to stdout
bin/flc -o out.fb program.fl      # compile to bytecode
bin/flc --check program.fl          # validate compile; silent on success (no .fb)
bin/flc --check a.fl b.fl c.fl      # multiple entries (fail-fast); requires --check
bin/flc -o out.fb --dump-bc program.fl   # write .fb and print disassembly
```

Parse/compile errors print to stderr and exit **1**. With **`--check`**, success is silent unless **`--time`** / `FLAT_TIME=1` or **`--verbose`** (then **`flc: check OK`** on stderr). **`-o`** is ignored when **`--check`** is set.

| Flag | Effect |
|------|--------|
| `--check` | Link + bytecode emit (same validation as **`-o`**); discard output. **`-o`** ignored. Multiple **`program.fl`** arguments allowed (fail-fast by default). Extra inputs without **`--check`** → exit **2**. With **`-v`**, prints **`flc: check OK`** (or **`flc: path.fl: check OK`** in a multi-file batch). **`--time`** uses the same entry prefix when checking multiple files. Incompatible with **`--dump-ir`** / **`--dump-bc`**. |
| `--each` | With **`--check`** only: verify **every** listed file; exit **1** if any failed. Without **`--check`** → exit **2**. With **`-v`**, a final **`flc: check failed N of M`** line when **N &gt; 0**. |
| `--dump-ir` | Human-readable FGIR after link; no `.fb` write |
| `--dump-bc` | After successful compile, print `.fb` disassembly to **stdout** (same output as **`fbdump`** on the result). Without **`-o`**, only disassembly is emitted. With **`-o path.fb`**, writes the file **and** prints disassembly. Shares implementation with **`fbdump`** (`flat_disasm`). |
| `--time` | One line on **stderr**: `flc: time_ms link=… compile=… total=… units=N fmod=M` (durations &lt; 60 s as integer ms; ≥ 60 s as `M:SS,mmm`) |
| `FLAT_TIME=1` | Same as `--time` if the flag is omitted |

Paired workflow: **`--dump-ir`** inspects structure before bytecode; **`--dump-bc`** inspects what the VM will run. See [Bytecode inspection](#bytecode-inspection-fbdump--flc---dump-bc).

## Bytecode inspection (`fbdump` / `flc --dump-bc`)

Both commands use one C engine (**`flat_disasm`**) on top of **`flat_fb_load_file`**. They decode the full `.fb` image the way **`flvm`** loads it — not a separate format. Build: **`make fbdump`** (also included in **`make all`**).

| Tool | Input | When to use |
|------|--------|-------------|
| **`bin/fbdump`** | **`.fb` only** | Inspect an artifact on disk: test fixtures, `mkfb` output, compare **`func:callVM 0`** vs **`1`** builds (`a.fb` / `b.fb`) without recompiling |
| **`flc --dump-bc`** | **`.fl`** | Same as compile, but print disassembly to stdout (optionally still **`-o`**). Mirrors **`flc --dump-ir`** for bytecode |

```bash
# From an existing binary
bin/fbdump program.fb
bin/fbdump --summary program.fb
bin/fbdump --block '#main' program.fb

# From source (link + compile, then disasm)
bin/flc --dump-bc examples/order_flow.fl
bin/flc -o /tmp/x.fb --dump-bc examples/order_flow.fl
```

### What gets printed

1. **File header** — `FLAT` magic, format version, `block_count`, `var_slots`, and section offsets. **`flc`** defaults to **FB7** (container format version **15**). Set **`FLAT_FB_VERSION=6`** for legacy emission (**v14** flat header layout). **`flvm`** still loads **v3–v14** and FB7. Historical v14 additions include **BPAR** after **JBMX**; older v3–v13 bytecode remains loadable.  
2. **Block directory** — block id, code offset, resolved **BLBL** name when present (`#main` = id 0).  
3. **Per-block bytecode** — for each instruction: IP, opcode name (`0xNN`), payload size, decoded payload per [SPECIFICATION.md §3](./SPECIFICATION.md#3-fb-binary-layout-v12).  
4. **Optional native manifest** — FNUN units + FNAT (same as `flvm` lazy load metadata).  
5. **FFUN** (v5; **v7** typed) — user `def` table: name, impl/executor block ids, `param_count`, return slot name, `func_vcx_slots`, then per-param and return **type spec** strings (empty = untyped). Consumed at runtime for **`vcx.bindCallParams`** (T6).
6. **SCHM** (v6; **v8** string aux) — schema definitions (`schema_id` order). **v6–v7:** câmp descriptor cu **aux 8-bit** (max **`t127`** în schemă). **v8:** **aux 16-bit** ( **`t8192`** ). Load **v6–v7** cu flvm nou rămâne valid. Validare strictă → **`flvm: invalid SCHM section`**.
7. **JBMX** (v11+) — one `uint32` jump-entry limit per block.
8. **PLIN** (v13+) — panic-site map used by `panicLoc()`.
9. **BPAR** (v14+) — block parameter metadata in block-directory order: `u32` magic `BPAR`, `u16` block count, then each block's `u8` parameter count and `u8`-length-prefixed parameter names. This enables `task.spawn(#block, ...)` to bind evaluated values to named block parameters.

Unknown or future opcodes (e.g. **`OP_CALL_FUNCTION`** in AM-1) print as hex with a clear label.

### `fbdump` flags

These apply to **`fbdump`**; **`flc --dump-bc`** accepts the same flags **after** `--` (forwarded to `flat_disasm`).

| Flag | Effect |
|------|--------|
| *(default)* | Full text: sections + disassembly (all blocks, or `#main` first) |
| **`--summary`** | Code size, instruction count, **opcode histogram** (global; optional per-block) — used for AM-1 “smaller / fewer dispatches” checks |
| **`--block`** *id or `#label`* | Single block only |
| **`--sections-only`** | Header + BLBL / FNUN / FFUN, no instruction decode |
| **`--no-ffun`** / **`--no-natives`** | Skip those sections in the listing |
| **`-h`** | Help |

Exit **0** on success; **1** on invalid or truncated `.fb`.

### Relation to other tools

| Tool | Role |
|------|------|
| **`flc --dump-ir`** | FGIR / linked blocks — **before** bytecode emit |
| **`fbdump` / `flc --dump-bc`** | **Static** bytecode — no execution |
| **`flvm --trace`** | **Runtime** one opcode at a time on stderr |

Normative opcode payloads: [SPECIFICATION.md §3.3](./SPECIFICATION.md#33-opcode-table). Roadmap detail: repository plan **§5.2.2 AM-1.0**.

## Diagnostics: `--time` (toolchain + `run_tests`)

Wall-clock phase timings (not opcode profiling). Shared formatting via `flat_time.c` (§ plan AM-22).

| Binary | Flag | stderr line |
|--------|------|----------------|
| `flc` | `--time` | `flc: time_ms link=… compile=… total=… units=… fmod=…` |
| `flvm` | `--time` | `flvm: time_ms load=… run=… exit=… total=…` |
| `flatl compile` | `--time` | `flatl: time_ms link=… compile=… total=… units=… fmod=…` |
| `flatl run` | `--time` | `flatl: time_ms load=… run=… exit=… total=…` |
| `flatl crun` | `--time` | `flatl: time_ms compile=… run=… total=… units=… fmod=… exit=…` |

`run_tests`:

| Option | Effect |
|--------|--------|
| *(default)* | After `Passed: … Failed: …`, prints **`Total tests time: …`** on **stdout** (always) |
| `-e` + `-t` / `--time` | Per case: suite header, `#id`, `.` or `F`, then ` time_ms prep=…` (keys depend on driver — `flc`/`flvm` vs `flatl` `compile`/`run`) |
| `-t` without `-e` | Footer only (no per-case `time_ms` line) |

`FLAT_TIME=1` applies to `flc`, `flvm`, and `flatl` the same way as `--time`.

## `gen_doc_site` / `make docs`

Builds **`docs/doc_site/`** (GitHub Pages bundle): static HTML + JS viewer over Markdown from **`doc_src/`**. No Node.js — the generator is **`bin/gen_doc_site`** (C).

| Input | Role |
|-------|------|
| `doc_src/index.json` | Table of contents (`id`, `label`, `file` relative to `doc_src/`) — includes **User functions**, **Modules (.fmod)**, **fleditor** |
| `doc_src/**/*.md` | Section bodies |
| `src/gen_doc_site/templates/` | Copied shell (`index.html`, CSS, `doc-viewer.js`) |

Output (regenerated each run; committed for offline/GitHub Pages):

```text
docs/doc_site/index.html
docs/doc_site/css/docs.css
docs/doc_site/js/doc-viewer.js
docs/doc_site/js/doc-data.js    # bundled Markdown (generated)
```

```bash
make docs
# or
bin/gen_doc_site --root .
```

Open via **`make fleditor-serve`** → `http://127.0.0.1:8765/doc_site/` (or `…/fleditor_site/` for the editor). Internal links to other `.md` files in the index navigate between sections.

Tests: **`bin/run_tests docgen -v`**.

## `mkfb`

```bash
bin/mkfb --min-ok -o path/to/out.fb
```

`make` also generates `examples/min_ok.fb` and `test/cases/flvm/001_min_ok/min_ok.fb`.

Compiled bytecode for test programs is cached under `bin/test-fb/`, preserving the
`test/cases/` subdirectory layout. The cache is explicit: Make does not compare the
`flc` timestamp with cached bytecode. Rebuilding `flc` through Make automatically
runs `clean-fb`; if `flc` is rebuilt outside Make, run `make clean-fb` yourself.
`run_tests -b` bypasses the FB cache for the selected tests and recompiles their
bytecode. `make clean-fb` removes all `.fb` files recursively from `bin/test-fb/`
without deleting native test objects or launchers. Native C test objects are cached
under `bin/test-obj/`; compiled test launchers are cached under
`bin/test-cc/<build-config>/`. `make clean` removes both caches along with `bin/`.

## `run_tests`

C runner — no Node.js. Scans `test/cases/<suite>/<id>_*/case.toml`.

```bash
bin/run_tests
bin/run_tests -h
bin/run_tests --list         # suite names + case counts (no run)
bin/run_tests flatl -v
bin/run_tests mq -v -e       # Message Queue regressions
bin/run_tests task -v -e     # task lifecycle/API regressions
bin/run_tests schedule -v -e # scheduler regressions
bin/run_tests sync -v -e     # synchronization primitives
bin/run_tests guard_sugar guard_or mod_guard -v -e  # native-operand guard sugar, #or infra, guard.truly
bin/run_tests e2e[1-7] flc -v -e
bin/run_tests -w 20          # wrap progress dots (default: 40 per line)
bin/run_tests -s             # suite name on its own line at each suite start (compact progress)
bin/run_tests perf[47] -o      # stream child output while the selected case runs
bin/run_tests flvm[229] -b   # force fresh FlatL bytecode for selected tests
bin/run_tests flvm[229] -c   # force fresh native test launcher / C objects
bin/run_tests flvm[229] -b -c # force both FB and native C rebuilds
bin/run_tests json io date -p4   # parallel suite workers (POSIX; see below)
```

### Parallel suites (`-p`)

On POSIX (Linux, WSL, macOS), **`-p2` … `-p16`** (also **`-p N`**, **`--parallel-suites=N`**) runs **multiple worker processes**. Each worker runs **one suite at a time** (cases inside the suite stay serial), then takes the **next unassigned suite** from the selection until the queue is empty.

| Rule | Behaviour |
|------|-----------|
| Omit **`-p`** | Serial run (default). |
| **`-p1`** | Error — use **`-p2`** or higher, or no **`-p`**. |
| **`-p` + one suite** | Error (e.g. `json -p2`). |
| **`-pN` > suite count** | Starts **`min(N, suites)`** workers (e.g. two suites + **`-p16`** → two workers). |
| **`-p` + `-o`** | Error. |
| **`-pN` + `-f` / `--pfill`** | **Parallel fill:** same **`N`** worker processes as **`-pN`**, but after suite-first assignment workers without a suite **steal unstarted cases** from suites still in progress (needs **≥ 2 cases** in the selection, not ≥ 2 suites). Not with **`-e`** or **`-o`**. Header: `Running parallel fill (-pN):`. |
| **`--pfill` without `-p`** | Error. |
| Windows native | **`-p`** not supported (use WSL). |

Harness cases that invoke **`make`** coordinate through an exclusive lock on **`bin/test-obj/.run_tests_make.lock`** so parallel workers do not corrupt the shared object cache.

**Output (parallel):** one **`[W/W children]`** header, one line per worker slot **`-%d/W: suite (start)`** (before **`===`**), then a global progress band (`;` / `.` / `F` / `s` with **`(k/total)`** wraps like **`-w`**). Dots are **not** interrupted on worker suite handoff unless **`-s` / `--suites`** is set (handoff then prints **`-%d/W: old (done) => new (start)`** after closing the current dot line). **`-%d/W: suite (end/left N)`** (`N` = workers still running after this slot exits) is always emitted: **immediately** after a closed dot line with **`-s`**, or **deferred** until the next **`(k/total)`** wrap (or before the summary) in the default **`-p`** run so the progress band stays continuous. With **`--pfill`**, workers shutdown only after **`(total/total)`** (no **`(end/left)`** while cases are still running). Slot status lines are never printed on the same line as dots. With **`-e`**, each case start is logged on the worker line; with **`-v`**, failure details appear after the progress band is closed for that failure. Without **`-e`**, **`Fails list:`** is printed after **Total tests time:** (sorted by suite name then id in `-p`; serial keeps discovery order). With **`-k` / `--show-skips`**, **`Skips list:`** is printed after **`Fails list:`** when any case was skipped (same sort as fails in `-p`; serial after **`Fails list:`** only when **`Fails list:`** is shown, i.e. without **`-e`**).

**Parallel output style (`-yN`, `--pstyleN`, default **0**; only one per command):** optional verbosity for **`-p`** runs.

| Style | Effect |
|-------|--------|
| **0** (omit, **`-y0`**) | Normal parallel output. |
| **1** | With **`--pfill`**: **`-%d/W: suite #id (steal)`** on each stolen case (independent of **`-s`**). Suite-only **`-p`**: no-op. |
| **2** | Before **`Passed:`**, a **`===`** line then one line per worker slot: **`-%d/W: N suites (M cases)`** or with fill **`(M cases + S steal)`** (always **`+ 0 steal`** when **S=0**). |
| **3** | Every **20 s**: **`===`** and per-slot **cumulative** stats (suffix: suite name, **`-steal-`**, **`-end-`**, **`-idle-`**). Run **&lt; 20 s** → no periodic block; final footer cumulative like **2**. |
| **4** | Like **3**, but periodic line uses **(+Δ cases + Δ steal)** ( **`suites`** still cumulative); **(+0 …)** shown when idle in interval; final footer **cumulative** like **2**. |
| **5–9** | Error. **`-y`** without a digit → error. Only one **`-yN`** per command. |

```bash
bin/run_tests json io types math -p4 -v
bin/run_tests -v -p5 -x dbmar_mysql dbmar_mariadb -s --pfill
bin/run_tests -p2 str io json -f -y1    # fill + log stolen cases
bin/run_tests -p2 str io json -f -y2    # fill + per-worker summary before Passed
bin/run_tests -p5 -f -y3              # + cumulative worker stats every 20s
bin/run_tests -p5 -f -y4              # + delta stats per 20s interval
```

`-o` / `--outlive` forwards child stdout/stderr as it arrives for cases that set **`outlive = true`** in `case.toml` (other cases keep buffered capture even when `-o` is passed). On POSIX the runner uses a pseudo-TTY so line-oriented output is not block-buffered on a pipe. Captured output used by assertions is still retained (tail buffer). Without `-o`, `show_output = true` replays captured output after the case as before.

Progress prints `;` for the first successful test in each selected suite, then `.` for subsequent successful tests; `F` marks failures and `s` marks skips. The first-success marker makes suite boundaries visible in compact output. **`-s` / `--suites`** prints the suite name on its own line at the start of the run and before each new suite (finishing the current dot line with **`(run/total)`** first when needed); ignored with **`-e`**. Successful-test markers alternate green/cyan by suite: the first selected suite is green, the next cyan, then green/cyan in turn. With **`-e`**, suite headings use the same yellow line as **`-s`**. ANSI colors are enabled only when stdout is a terminal; they are disabled when `NO_COLOR` is set or `TERM=dumb`. After every **N** progress characters (see **`-w` / `--progress-width`**, default **40**) a line ends with **`(run/total)`**, same idea as `sside`’s `node/run_tests.js`.

### Filters

- `suite` — all cases in suite (e.g. `flatl`, `json`)
- `suite[1]` / `suite[1-3,5]` — by `id` in `case.toml`

Suite filters apply **after** the category filter (see below).

**Include** filters are positional arguments **before** **`-x`** / **`--exclude`**. With no include filters, the run selects every case that passes **`--categ`** (same as today).

**Exclude** (**`-x`**, **`--exclude`**, **`-x=…`**, **`--exclude=…`**):

- After **`-x`** or **`--exclude`**, each following non-option argument is an exclude entry (same `suite` / `suite[id]` syntax) until the next flag (e.g. **`-v`**, **`-p`**).
- **`-x=io dbmar_mysql`** or **`--exclude=types[1-30]`** adds one or more excludes from a single argument (whitespace-separated tokens inside the value).
- A case runs only if it passes **categ**, matches **include** (or include is empty), and does **not** match **exclude**.

```bash
bin/run_tests -x io dbmar_mysql              # default categ, minus those suites
bin/run_tests --categ=all -x io flvm         # all categories except io and flvm
bin/run_tests json types -x types[1-30]      # json + types, minus types #1–30
bin/run_tests -x=io[1-30]                    # default categ minus io cases #1–30
```

**`--list`**, **`--listcat`**, and **`-p`** use the same include/exclude selection as a normal run.

### Category (`categ` in `case.toml`)

Each case may set **`categ = "…"`** (single tag). Omitted → **`default`**.

| `make` target | `run_tests` equivalent |
|---------------|-------------------------|
| **`make test`** | `-v -s --categ=default` (excludes `bench`, `slow`, …) |
| **`make test-all`** | `--categ=all` |
| **`make test-bench`** | `--categ=bench` |
| **`make test-perf`** | `--each --categ=perf` (informational; prints each case output) |
| (no `make`) | **`bin/run_tests`** alone → same as `--categ=default` |

```bash
bin/run_tests --categ=default,slow
bin/run_tests bench --categ=bench   # suite + category
```

**`--list`** uses the same **`--categ`** and suite filters as a normal run. **`--listcat`** always respects **suite** filters; it lists every category present in that selection (alphabetical, columns aligned like **`--list`**). Only when you pass an explicit **`--categ=…`** on the command line does **`--listcat`** narrow the histogram to those tags (same as **`--list`**). The default runner category (**`default`**, used when **`--categ`** is omitted) does not hide **`perf`**, **`bench`**, etc. Footer shows `discovered` total and active **`categ=`** filter for a normal run.

### Options

- **`-b`** — bypass the test bytecode cache for selected cases. Test launchers receive
  `FLAT_RUN_TESTS_NO_FB_CACHE=1` and should compile their `.fl` source directly.
- **`-c`** — bypass native C object/launcher caches for selected cases. Test launchers
  receive `FLAT_RUN_TESTS_NO_CC_CACHE=1` and should force their native build (for
  example, with `make -B`). Both caches are enabled by default.


| Flag | Effect |
|------|--------|
| `--categ=TAG[,TAG…]` | Only cases whose `categ` is listed (`all` = every category) |
| `-v` | Failure messages after each `F` |
| `-e` | Per suite: `#id (k/N) desc` + `.` / `F` (`id` = case id in manifest; `k`/`N` = position among selected in that suite); yellow suite header |
| `-t` / `--time` | With **`-e`**: ` time_ms …`; footer **Total tests time:** always |
| `--list` | List each suite, case count, id range; exit without running |
| `--listcat` | List each category tag and case count; exit without running (suite filters; see Category docs) |
| `--list` + `--listcat` | Same category list, with **`--list`**-style suite lines indented under each category |
| `--listcases` | Under each suite line, list `#id` and `desc` (implies **`--list`** when used alone; composes with **`--listcat`**) |
| `-w N` | Max `.` / `F` characters per line before wrapping (compact mode, no **`-e`**) |
| `-b` | Bypass FB cache for selected tests; rebuild their FlatL bytecode |
| `-c` | Bypass native C object/launcher cache for selected tests |
| `-pN` / `--parallel-suites=N` | Parallel suite workers (**2–16**); POSIX only; not with **`-o`** |
| `-f` / `--pfill` with **`-pN`** | Parallel **fill** (suite-first, then steal unstarted cases); not with **`-e`** or **`-o`** |
| `-yN` / `--pstyleN` with **`-p`** | Parallel output style (**0**–**4**); **3** = cumulative periodic; **4** = delta periodic; footer **2/3/4** cumulative; one per run; **5–9** rejected |
| `-s` with **`-p`** | **`(done) => (start)`** on handoff (closes dot line first); **`(end/left)`** right after closing the dot line. Without **`-s`**, handoff is silent and **`(end/left)`** appears after the next **`(k/total)`** wrap |
| **`-x`** / **`--exclude`** | Omit suites or `suite[id]` from the selection; include filters must appear before **`-x`** |
| `--flatl` | Pipeline driver: **`[flatl]`** section or fallback (see **`make test-flatl`**) |

**`make test` vs `make test-flatl`**

| Target | Pipeline execution |
|--------|-------------------|
| `make test` | Root **`compile`** / **`run`** only (`flc`, `flvm`). **`[flatl]`** is ignored. |
| `make test-flatl` | 1) **`[flatl] crun = "…"`** → one step; 2) else **`[flatl] compile` + `run`**; 3) else fallback (fixed **`flatl compile`** + **`flvm` → `flatl run`** on root **`run`**) |

`exec` and `files` cases are identical in both modes. Banner: `[driver: flatl]` when `--flatl` is set.

**`[flatl]` section** (pipeline cases only; expectations stay at file root):

```toml
[flatl]
crun = "{root}/bin/flatl crun -o {tmp}/out.fb {src}"
```

Or, when the test needs a shell pipe on stdin:

```toml
[flatl]
compile = "{root}/bin/flatl compile -o {tmp}/out.fb {src}"
run = "printf '' | {root}/bin/flatl run {tmp}/out.fb"
```

Use **`crun`** or **`compile`+`run`**, not both. An empty/incomplete **`[flatl]`** section is an error under **`--flatl`**.

### Placeholders

| Token | Expands to |
|-------|------------|
| `{root}` | Repository root |
| `{case}` | Directory containing `case.toml` |
| `{tmp}` | Temp dir (pipeline only) |
| `{src}` | Path to `program.fl` (pipeline) |

Expanded shell commands (including placeholder substitutions) support up to **8191 bytes**.
The runner reports an explicit expansion-limit error rather than executing a truncated command.

### Case kinds

| kind | Fields |
|------|--------|
| `files` | `check = "path"` (repeatable) |
| `exec` | `cmd`, `expect_exit`, optional `stdout_contains`, `stderr_contains`, `show_output` |
| `pipeline` | `source`, `compile`, `run`, `expect_exit`; optional **`[flatl]`** with `crun` or `compile`+`run` |

Example pipeline (`test/cases/e2e/001_hello_ok/case.toml`):

```toml
kind = "pipeline"
source = "program.fl"
compile = "{root}/bin/flc -o {tmp}/out.fb {src}"
run = "{root}/bin/flvm {tmp}/out.fb"
expect_exit = 0

[flatl]
crun = "{root}/bin/flatl crun -o {tmp}/out.fb {src}"
```

I/O-style stdin (`test/cases/io/001_outln_string/case.toml`):

```toml
compile = "{root}/bin/flc -o {tmp}/out.fb {src}"
run = "printf '' | {root}/bin/flvm {tmp}/out.fb"
stdout_contains = "hi"

[flatl]
compile = "{root}/bin/flatl compile -o {tmp}/out.fb {src}"
run = "printf '' | {root}/bin/flatl run {tmp}/out.fb"
```

Pipeline cases may set `stdout_contains` / `stderr_contains`. The runner merges stderr into captured output when executing `run` (`2>&1`), so substring checks usually target the combined stream.

For `kind = "exec"`, `show_output = true` prints the command's captured stdout/stderr after the case result, whether the case passed or failed. The runner still uses the captured output for `stdout_contains` / `stderr_contains` checks. The default is `false` so existing cases remain quiet.

---

## Portability (Windows, shell, and I/O tests)

### What is cross-platform

**`flc`**, **`flvm`**, and **`mkfb`** are **C11** only (no direct OS headers). String splitting uses **`flat_str`**; OS calls go through **`flat_port`** (`src/port/flat_port_posix.c` or `flat_port_win.c` — see [PORTABILITY.md](./PORTABILITY.md)).

| Compiler / OS | `PORT_SRC` (Makefile) |
|---------------|------------------------|
| GCC, Clang (Linux, WSL, Termux) | `flat_port_posix.c` |
| Windows **`OS=Windows_NT`** | `flat_port_win.c` |

On Windows, **`flat_port_shell_capture`** runs pipeline commands with **`sh.exe` from `PATH`** when found (MSYS2 UCRT64 / Git Bash); that matches Linux/WSL for **`VAR=value`**, **`</dev/null`**, and **`printf | flvm`**. If **`sh.exe`** is not on `PATH`, the runner fails (install MSYS2 tools or extend `PATH`).

**`bin/port_check`** — small self-test for `flat_str`; case **`port/001_str_util`**.

### What still assumes a shell today

| Component | Dependency | Why |
|-----------|------------|-----|
| **`bin/run_tests`** | Shell in `run = "…"` | Pipeline cases use `flat_port_shell_capture` (`popen` on Unix/MSYS2; `cmd /c` on native Windows when `MSYSTEM` is unset) |
| **`bin/run_tests`** | Writable temp | `flat_port_make_temp_dir` — **`TMPDIR`**, **`TMP`**, **`TEMP`**, **`$PREFIX/tmp`** (Termux), **`$HOME/tmp`**, `/tmp`, **`{repo}/.flatl_run_tmp`** |
| **`make test`** | **make** + C compiler | Dev loop; use **WSL** or native MSVC build of the same sources |

On **Windows without WSL**, you can still build and use **`flc` / `flvm`** manually; running the **full** checked-in suite via `run_tests` matches the Linux/WSL environment documented above.

**Recommended on Windows:** use **WSL** (or Linux/macOS) for `make test` so pipeline `run` lines behave the same as in CI.

### I/O test fixtures — no Bash required to *use* them

The **`test/cases/io/`** tree (30 pipeline cases) is **committed to git**. Cloning the repo gives you `program.fl` + `case.toml` for each case. You only regenerate when you change the catalog.

| Task | Tool | Bash needed? |
|------|------|----------------|
| Run I/O tests (with rest of suite) | `make test` / `bin/run_tests io` | Yes (via `run=` snippets inside `case.toml`) |
| Regenerate I/O stubs after editing catalog | `make io_generate_tests` | **No** — uses `bin/io_generate_tests` only |
| Optional wrapper | `test/cases/io/gen_cases.sh` | Yes — calls `bin/io_generate_tests` if built |

**Source of truth for I/O case definitions:** `src/io_generate_tests/main.c` (same scenarios as the legacy shell generator). Run **`make io_generate_tests`** (builds and runs the tool) or **`bin/io_generate_tests`** after the binary exists.

**Note:** `io_generate_tests` / `json_generate_tests` rewrite root `compile` / `run` only. They do **not** emit **`[flatl]`** blocks. After regenerating a catalog, restore **`[flatl]`** sections (copy from a sibling case or re-run the repo’s flatl-section sync) before expecting **`make test-flatl`** to match **`make test`**.

### Manual I/O check without the test runner

```bash
bin/flc -o /tmp/out.fb program.fl
printf 'line\n' | bin/flvm /tmp/out.fb    # POSIX example; use your OS redirect on Windows
```

See [IO.md §9](./IO.md#9-tests) for the I/O behavior those cases cover.

### Possible future improvement

Native **`stdin = "…"`** (and direct `flvm` spawn with pipes) in `case.toml` would let **`run_tests`** run I/O cases without shell pipelines on Windows. Not implemented yet; pipeline `run` strings remain the portable *format* across Unix-like CI.

---

## Related docs

- [SPECIFICATION.md](./SPECIFICATION.md) — language, `.fb` layout, VM semantics
- [../test/README.md](../test/README.md) — test layout
- [../README.md](../README.md) — overview
