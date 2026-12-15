# fleditor — browser playground (WASM)

**fleditor** lives under **`docs/fleditor_site/`** (same tree as [GitHub Pages](../docs/index.html)): edit `.fl` in the browser, compile and run via **flc + flvm** in WebAssembly. Node is only an optional static server.

## Quick start

1. Build WASM (Linux/WSL/macOS with [Emscripten](https://emscripten.org/) on `PATH`):

   One-time Emscripten (recommended: **system path**, not `$HOME`):

   ```bash
   sudo apt install -y git python3 cmake   # if cmake/git missing
   sudo mkdir -p /opt
   sudo git clone https://github.com/emscripten-core/emsdk.git /opt/emsdk
   cd /opt/emsdk && sudo ./emsdk install latest && sudo ./emsdk activate latest
   # optional: sudo chown -R "$(whoami)" /opt/emsdk   # so later installs need no sudo
   ```

   Add to `~/.bashrc` (no startup spam — `EMSDK_QUIET=1` is supported by emsdk):

   ```bash
   if [ -f /opt/emsdk/emsdk_env.sh ]; then
     EMSDK_QUIET=1 . /opt/emsdk/emsdk_env.sh
     # WSL1: bundled node may not run — point emcc at apt node
     [ -x /usr/bin/node ] && export EMSDK_NODE=/usr/bin/node
   fi
   ```

   If `emcc` still errors on `Exec format error` for `/opt/emsdk/node/...`, set **`/opt/emsdk/.emscripten`**:

   ```text
   NODE_JS = '/usr/bin/node'
   ```

   (Keep `LLVM_ROOT`, `EMSCRIPTEN_ROOT`, etc. unchanged.)

   Or only for one shell: `EMSDK_QUIET=1 source /opt/emsdk/emsdk_env.sh`

   Then from the repo:

   ```bash
   make rebuild                  # clean + bin/* + fleditor WASM (recommended after compiler changes)
   # or: make fleditor-rebuild (same as rebuild) / make fleditor-wasm (WASM only)
   # without emcc: make rebuild-native, then make fleditor-wasm when emsdk is available
   ```

2. Build offline docs (required for the **Docs** toolbar link — TOC from `doc_src/index.json`, including **Modules (.fmod)** and **User functions**):

   ```bash
   make docs
   ```

   Without `make docs`, `docs/doc_site/js/doc-data.js` is stale and new sections will not appear in the sidebar.

3. Serve the **Pages layout** (`docs/` root):

   ```bash
   make fleditor-serve-forced
   make fleditor-stop    # free port 8765
   make fleditor-node-check   # WSL1: apt node may fail; launcher uses Windows node.exe
   ```

   See [docs/fleditor_site/node/README.md](../docs/fleditor_site/node/README.md) for WSL1 / Node details.

4. Open `http://127.0.0.1:8765/` (redirects to **fleditor**) or `http://127.0.0.1:8765/fleditor_site/` and click **Run**.

**Two-file example:** create `lib/greet.fl` with a block (no `#main` in imports), then in `main.fl`:

```text
use "lib/greet.fl" as #Greet_

#main
  call #Greet_hello
  OK
```

Paths in `use "…"` must match the project tree. After compiler/link changes: `make rebuild` (native + WASM), then hard-refresh the browser.

Windows without Emscripten: use prebuilt `docs/fleditor_site/wasm/flatl.js` + `flatl.wasm` from the repo, then `make fleditor-serve`.

## GitHub Pages

Publish from branch **`main`**, folder **`/docs`** (Settings → Pages → **Deploy from a branch** → `/docs`).

When `/docs` is active, the **site root** is the contents of `docs/` — URLs do **not** include `/docs/` in the path:

| Path on site | Example (project `flatL`) |
|--------------|---------------------------|
| Editor | `https://<user>.github.io/flatL/fleditor_site/` |
| Docs viewer | `https://<user>.github.io/flatL/doc_site/` |
| Landing | `https://<user>.github.io/flatL/` → redirect to editor |

If you still see the **README (Jekyll)** at `/flatL/` or need `/flatL/docs/fleditor_site/` to open the editor, Pages is publishing the **repo root** instead of `/docs`. Fix the folder to **`/docs`**, wait a few minutes, or use repo-root **`index.html`** + **`.nojekyll`** (redirect to `docs/fleditor_site/`) until the setting applies.

Run **`make docs`** before push so `docs/doc_site/` is up to date. **`docs/.nojekyll`** disables Jekyll inside the published folder.

## Layout (under `docs/fleditor_site/`)

| Path | Role |
|------|------|
| `index.html` | Shell UI |
| `css/` | Theme |
| `js/fleditor.js` | Run/Save, project UI, WASM glue, Xterm I/O |
| `js/fleditor-project.js` | Virtual project, localStorage, MEMFS sync |
| `js/fleditor-block-analyzer.js` | Static index of blocks and block-transfer edges for Code Map |
| `js/fleditor-code-map.js` | SVG Code Map renderer and click navigation callbacks |
| `ext/` | Vendored CodeMirror 5 + xterm.js (see `ext/VENDOR.md`) |

**FlatL syntax:** line modifiers **`?`** (silent native fail) and **`~`** (route to **`#or`**) at the start of an instruction line are highlighted as **`fl-modifier`**. See [SPECIFICATION.md](./SPECIFICATION.md) §1.2.2.
| `wasm/` | `flatl.js` + `flatl.wasm` (Emscripten → `Makefile.wasm`) |
| `node/serve.js` | Serves **`docs/`** (editor + doc_site), port **8765**, **127.0.0.1** |
| `examples/` | Curated `.fl` + `manifest.json` |

Refresh vendored UI: `./scripts/vendor-fleditor-ext.sh`


## Code Map

The **Code Map** button on the `.fl` editor action bar switches from source editing to an interactive block-transfer graph. The graph starts from the currently open `.fl` file and includes only that file plus its transitive `use` dependencies. Unrelated project files are excluded; every reachable file is included once, and isolated blocks inside those files remain visible.

The graph has two layout modes, selectable from its toolbar:

- **Connected** (default): blocks are arranged by transfer distance from blocks in the entry file. Nodes from different files can be interleaved; each node shows its source file and line. Disconnected blocks remain visible after the connected portion.
- **By file**: the same nodes and edges are grouped into columns by source file. Cross-file transfers remain visible.

Both modes use the same graph and transfer model. The analyzer draws `jump`, `call`, `#or` guard/`~` handler, `for`, `foreach`, `while`, `dowhile`, `loop`, explicit `PANIC` indexed/line-labelled handlers, and automatic runtime panic routes to `#panic.any` where statically identifiable. Edge clicks navigate to the source instruction; node clicks open the source file and move the cursor to the block declaration.

- The selected node follows the cursor in the source editor: a cursor inside a block selects that block; a cursor outside all blocks clears the selection. Moving focus away from the editor preserves the last cursor position and therefore the last selection.
- The selected block and its direct neighbours/transfers are highlighted, while the rest of the graph stays visible at reduced emphasis. Every node remains draggable regardless of selection.
- `next`, `return`, and user-defined function call graphs are intentionally not represented.
- `for` / `foreach` targets are resolved from literal block labels or a simple string-label assignment earlier in the same block. For dynamic expressions, a preceding special comment can declare possible destinations: `-- @map target=#round,#retry` or a block comment containing `@map target=#round,#retry`. The hint applies to the next instruction. Hint-derived edges use a dashed line.
- A dynamic `for` / `foreach` target without a hint is shown as a `Dynamic target` node connected to the loop's source block; the expression and source line are retained. This is informational, not a compiler diagnostic.

The analyzer is a browser-side static index, not a compiler diagnostic. Hints are editor-only comments and do not change compiler or VM behavior. An isolated block is not considered an error. Run `make fleditor-block-map-smoke` for the analyzer smoke test.

## I/O model

- **Stdout** (`io.out*`) → xterm.js terminal.
- **Stdin** (`io.in*`) → **Settings → Terminal → Program input**: **inline in terminal** (default; prompt on stdout, type in xterm, Enter submits, **Escape** cancels) or **dialog modal** (legacy `<dialog>`). WASM uses Asyncify + `emscripten_sleep` while waiting.
- Project actions use **`<dialog>`** — no native `prompt` / `confirm` / `alert`.
- Empty line on `io.inln` / `io.in_num` / `io.in_bool` → cancel (`#panic.any`), same as desktop [IO.md](IO.md).

## Multi-file project

- **Project panel**; **Run** / **Save** / Undo/Redo on the **editor action bar** (under the file path). Run uses the open file; Run implicitly saves before compile.
- **MEMFS** under `/fleditor/…` on Run.
- Before VM execution, the runtime **`chdir`s to `/fleditor`**, so `file.readCtx('data.txt')` in source matches project file **`data.txt`** (no `/fleditor/` prefix required in `.fl`). After **Run**, MEMFS sync adds files by **relative path** (e.g. `aa.txt` at project root, not under `examples/` unless you created `examples/aa.txt`).
- After **Run**, any file under `/fleditor/` that is **new** or **changed** (byte content vs snapshot right before execution) is **synced into the Project panel** and `localStorage`. Text is stored as UTF-8 strings; other bytes use an internal base64 wrapper (binary-safe round-trip via MEMFS). The wrapper is never shown in the UI.
- **`+file`** opens a dialog: enter the **path with extension**, check **Binary (Hex editor)** for a binary file (empty, wrapper storage), or leave unchecked for **text**. New `.fl` files get a minimal `#main` … `OK` template; other text paths start empty. Binary entries in the tree use an **orange** label (wrapper storage, not extension alone).
- **Run** compiles a **`.fl` entry** (`main.fl` if present, else the first `.fl` in the project), even when a **text** or **hex** file is open in the editor.

## Text editor (non-binary, not `.fl`)

UTF-8 project files such as **`data.txt`**, **`config.json`**, or **`notes.md`** open in **Text editor** (plain CodeMirror, no FlatL highlighting). Click the file row in the Project tree to open it; switching files **auto-saves** the previous file into the project (no discard dialog). **Save** writes `localStorage`. After **Run**, the open file reloads if MEMFS changed it.

**Format…** (editor toolbar, not on `.fl` or CSV) — **line endings** (Unix LF, Windows CRLF, Mac CR) and **encoding** (UTF-8, UTF-8 with BOM, UTF-16 LE/BE). The editor shows normalized LF internally; save writes the chosen line ending. Non–UTF-8 text uses the same project wrapper pattern as CSV (`FLEDITOR::TEXT::<encoding>::\n` + body).

## CSV / TSV table editor (`.csv`, `.tsv`)

Project files named **`*.csv`** or **`*.tsv`** open in the **CSV editor (grid)** when the table is at most **2000 rows** and **100 columns** (always grid on reopen, not text). Larger files open in the **text editor** with a banner: **`Too large (X rows, Y columns). Open as text.`** Use **Open as table** on the banner (or **▦** in the editor toolbar) to force the grid anyway.

### View layout

- Scrollable **table grid** with one input per cell (CodeMirror hidden in table mode).
- Row/column labels; **`+`** cells on the right and bottom append a column or row (same idea as hex **append**).
- Toolbar row: **dimensions** (`R × C`), **Header** toggle (yellowish highlight on row 1, display only), **Size…** (modal with **Rows** and **Cols**; shrink asks for `yes` if data would be removed), **Format…** (separator, quote, encoding).
- **Text** / **▦** in the editor action bar toggles **table ↔ text** for the same file.

### Parsing and saving

- **Auto-detect** `,`, `;`, or tab on the first lines; **`.tsv`** prefers tab.
- **RFC-style** quoted fields (`"a,b"`, `""` escape).
- **Line endings** detected on load (`\n` or `\r\n`) and preserved on **Save**.
- **Empty file** (0 bytes): grid starts **1×1**; saving an unchanged empty grid writes **0 bytes**.
- **MEMFS / Run:** bytes imported from the filesystem are decoded as **UTF-8**, **UTF-8 with BOM**, or **UTF-16 LE/BE** (BOM required). On **Save** to the project, **UTF-8** is stored as a plain string; other encodings use a project prefix `FLEDITOR::CSV::<encoding>::\n` before the logical table text. MEMFS sync writes the matching bytes (including BOM where applicable).
- **Format…** — **separator** (`,`, `;`, tab) with **Auto** toggle (detect from content, same style as **Header**), **quote** (`"` or `'`) with **Always** (quote every field on save), **line endings** (Unix LF, Windows CRLF, Mac CR), and **encoding** from a fixed list (**UTF-8**, **UTF-8 with BOM**, **UTF-16 LE**, **UTF-16 BE**).
- All UI strings are **English**.

### Editing

- **Pos** + **Go** — jump to cell **`row,column`** (1-based, e.g. `2,3`). **Search** — literal text in cells; **Prev** / **Next** with **`n / total`** counter (like the hex editor).
- **Arrow keys**, **Tab** / **Shift+Tab**, **Enter** (cell below; adds a row at the bottom edge).
- **Delete** clears the cell; **Backspace** on an empty cell moves left.
- **Selection** — click a cell, then **Shift+click** another cell or **Shift+arrow** to select a rectangle (green tint). On **touch**, use the **Select** toggle in the CSV bar (stays on like **Shift**): tap the anchor cell, turn **Select** on, tap another cell or row/column header to extend. Click a **row number** or **column number** to select that entire row or column; **Shift+click** or **Select** on another header extends the range (headers highlight when the selection spans the full width or height). The bar shows **`N(c) S(sum)`** for the current block: **`N`** = selected cells (cap **`MAX(c)`** above 9999); **`S`** = sum of numeric cell values only (integers or up to 2 decimals, cap **`MAX(sum)`** / **`-MAX(sum)`** outside ±9999). **Copy** / **Paste** in the CSV bar (works on mobile when the async clipboard API is blocked). **Ctrl/Cmd+C** / **Ctrl/Cmd+V** on desktop; paste in a cell also expands a TSV/CSV block from the system clipboard. Copy uses the file **separator**, **line endings**, and **quote** rules (same as save).
- Modified cells are **highlighted** until **Save**; **Undo / Redo** are disabled in table mode (same as hex).

### Unsaved changes

- Switching **table ↔ text** or another project file uses the same **Unsaved changes** dialog as **`.fl`** files (Continue / Cancel). **Continue** discards edits since the last **Save** (reverts to the last saved in-editor snapshot) and then performs the action. Nothing is written to disk until **Save**.

### FlatL programs and CSV on MEMFS

After **Run**, the runtime **`chdir`s to `/fleditor`**, so paths match the **project tree** (e.g. **`file.readCtx('examples/csv_reader/stock.csv')`**, not bare `stock.csv` when the file lives under `examples/csv_reader/`).

| Topic | Guidance |
|-------|----------|
| **Reading** | `file.read` returns the file body as a FlatL string (UTF-8 bytes in MEMFS). For tables, declare **`use native csv`**, then **`csv.reader(fp)`** / **`csv.next`** (see [natives/csv.md](./natives/csv.md)). Example project: **`file.readCtx('examples/csv_reader/stock.csv')`** (cwd `/fleditor`, path = tree rel. to project root). |
| **Writing** | `file.write` should emit the **same bytes** the editor would: same **separator**, **line endings**, and **encoding** (use **Format…** in the editor as the reference). |
| **Encoding** | UTF-8 plain in project → UTF-8 bytes on MEMFS. UTF-8 BOM / UTF-16 → editor stores a wrapper; sync writes BOM bytes. |
| **Round-trip** | Edit in grid → **Save** → **Run** → program reads `/fleditor/your.csv`. If the program writes a new file, sync pulls it back with `bytesToProjectValue` (opens in CSV grid when decodable). |
| **Excel samples** | `docs/fleditor_site/examples/test1_csv_*.csv` — same 8×2 table: **LF**, **CRLF (MS-DOS)**, **CR (Mac)**, **UTF-8 BOM + LF**, **UTF-16 LE/BE**. Listed in `examples/manifest.json`; used in `make fleditor-csv-smoke`. **`.gitattributes`** marks them `-text` so Git keeps bytes. |

The editor does not run FlatL **`file.*`** for you; it keeps project/MEMFS bytes aligned so programs and Excel see a consistent file.

### Tests (Node)

```bash
make fleditor-csv-smoke
make fleditor-wasm-csv-smoke   # needs make fleditor-wasm
```

`fleditor-csv-smoke` runs parse, text format, round-trip (Excel exports under `examples/`), and **`csv_vm_parity`** (FlatL `csv.*` vs JS on `test1_csv_*` UTF-8 fixtures). `fleditor-wasm-csv-smoke` reads CSV via WASM `file.read` and runs **`examples/csv_reader/csv_reader.fl`** with **`use native csv`** on MEMFS.

## JSONL records editor (`.jsonl`, `.ndjson`, `.json`, `.jsl`)

Project files with these extensions open in the **Jsonl editor** (Records view) when the file has at most **100000** lines. Larger files open as **text** with a banner and **Open as records**.

### View layout

- **Records:** left list of lines (paginated, **40** lines/page) with **`+`** (add empty line), **`×2`** (duplicate the selected line), **`↑` / `↓`** (move the selected line), and **`×`** (delete a line). Duplicate preserves the exact stored source line and selects the copy. Move swaps the selected line with its adjacent line; boundary buttons are disabled. If the selected Free line has unapplied edits, Duplicate/Move first asks whether to Apply, Revert, or Cancel. Right panel shows the **selected line only**. The action row (`+`, `×2`, `↑`, `↓`) stays fixed while the line list scrolls independently, so actions remain accessible even at the bottom of a long page.
- **Free | Lock** toggle on the right:
  - **Lock** — pretty view of a parsed JSON value (object, array, or scalar). Nested objects/arrays start collapsed as `{…}` / `[…]` with **`[+]`**; click to expand **`[-]`**. Lock is **read-only** (no inline edit).
  - **Free** — text editor for that one line. Empty/whitespace shows **`no json detected`**. Invalid JSON shows an error (and a caret highlight when the engine reports a position).
- **Free → Lock** runs `JSON.parse` on the Free text; on error you **stay in Free**; on success you enter Lock (line stored compact via `JSON.stringify`).
- **Lock → Free** always allowed (pretty text as a starting point for edits).
- Toolbar **Text** / **Records** toggles the whole-file CodeMirror view vs Records (same pattern as CSV **Text** / **▦**).
- On disk, each record stays **one compact line**; pretty formatting is only in the Lock/Free panels.

### Select / Filter / Adv.Filter

The bar button cycles **Select → Filter → Adv.Filter → Select**. Empty Filter / Adv.Filter input shows **all** lines (`Lines …`). With a non-empty query, Filter / Adv.Filter narrow the list and the page label becomes **`Found a–b of N`**. Line numbers in the list stay **1-based file indices**.

| Mode | Input | List | Prev / Next |
|------|-------|------|-------------|
| **Select** | substring | all lines | jump between matches (Lock expands/highlights matches) |
| **Filter** | substring | matching lines only | within Found |
| **Adv.Filter** | path query on `$` | lines where the expression is true on parsed JSON | within Found |

Invalid Adv.Filter syntax → Found empty + short error next to the input (until the query parses). Empty / invalid JSON lines never match Adv.Filter (they are skipped, not a query error). Comparisons are **case-sensitive**. List indexes in paths are **0-based** (`[0]` = first).

#### Adv.Filter syntax (MVP)

- **Path:** `$`, `$.key`, `$."weird key"`, `$[2]`, `$[*]`, chains such as `$.items[2].location`
- **Existence:** bare path → true if navigable (`$.items`, `$.items[*].location`)
- **Compare:** `=`, `!=`, `<`, `>`, `<=`, `>=` (numbers / `len`); `is true` / `is false` / `is null` / `is not null`  
  (missing path → false for both `is null` and `is not null`; only JSON `null` makes `is null` true)
- **`len`:** `PATH len OP N` = **string** length; `PATH[] len OP N` / `$[] len OP N` = **list** length
- **Lists:** `$[*] = "A2"` ≡ `$.locations has "A2"`; also `not has`, `has […]` (OR), `has all […]`, `IN […]` / `not IN […]`
- **Strings:** `contains` / `starts with` / `ends with` (+ `not …`)
- **Type:** `PATH type object|number|bool|list|array|string|null` (`array` ≡ `list`); `not type` / `not ( … )`
- **Logic:** `and` / `or` / `not` / `( … )` — precedence `not` > `and` > `or`

Examples:

```text
$.name = "Bob" and $.admin is true
$.id > 4
$ is true
$[] len = 3
$.items[] len > 0
$.locations has "A2"
$.mesaj contains "test"
$.val type list
```

### Tests (Node)

```bash
make fleditor-jsonl-smoke
make fleditor-jsonl-adv-filter-smoke
```

## Hex editor (binary files)

When a binary file is open, the panel title shows **Hex editor** and the path. **`.fl`** sources use **Fl editor**.

### View layout

- **16 bytes per line**, **40 lines per page** → **640 bytes per page** in a **hex grid** (one input cell per byte). CodeMirror is hidden; **Fl editor** still uses CodeMirror for text.
- Each row: fixed **offset**, **16 hex cells** (00–ff), read-only **ASCII**.
- **Paginate always:** `|<` `<` `>` `>|`, page indicator, byte range for the current page.
- Status shows **Grid** or **Modified** (no parse step — invalid input reverts on blur).

### Editing

- Click a cell, type hex in **overwrite** mode (two digits then auto-advance to the next cell). Clearing a cell and leaving it → **00**. Invalid hex reverts on blur.
- On the **last page**, the **`+`** cell after the final byte **appends** a byte when you enter hex (same typing rules; focus clears the `+`). It uses the same cell size as other bytes (dashed border when idle).
- **Delete** removes the byte at the focused offset and shifts the rest; focus stays on that offset (or on **`+`** if you deleted the last byte). **Backspace** removes the previous byte and moves focus one cell left (**Backspace** on **`+`** deletes the last byte).
- **Arrow keys** move between cells (**Left** / **Right** follow byte order across row breaks; **Up** / **Down** stay in the same column). **Right** from the last byte focuses **`+`**.
- Cells that differ from the last **saved** snapshot are **highlighted** until Save.
- Edits apply immediately to the in-memory buffer; **Save** writes the full buffer to the project (base64 wrapper) and `localStorage`.
- **Run** saves first. After Run, if the open file was synced from MEMFS and you have no unsaved edits, the editor reloads from the project.
- **Undo / Redo** are disabled in hex mode (byte edits are not in CodeMirror history).

### Go to byte

- **Pos** accepts decimal or `0x` hex (byte index **0 … N−1**). **Go** opens the right page.

### Search

- **Search** accepts **hex** (`48 65`), **base64**, or **literal text** (UTF-8 bytes).
- **Prev** / **Next** cycle through matches in the **whole file** (wrap at ends). Counter **`n / total`** between the buttons shows **`0`** when there are no matches.
- Focusing a grid cell updates **Pos** to that byte index.

### Size and payload tools

| Control | Action |
|---------|--------|
| **Insert…** | Offset + hex or base64 payload inserted into the file |
| **Delete…** | Offset + byte count removed |
| **Size…** | New file length (pad with `0x00` or truncate) |
| **Revert** | Restore last saved bytes |
| **Import…** | Replace entire file from disk |
| **Download** | Save raw bytes locally |

New binary files from **+file** start at **0 bytes**; the grid shows only the **`+`** append cell until you add data. After Run/sync, an empty file behaves the same way.

### FlatL programs

Use [`file.read`](./natives/file.md), [`file.writeBytes`](./natives/file.md), etc. in `.fl` to read/write the same project files. The hex editor is for inspection and manual tweaks; MEMFS sync after Run matches program output.

### Tests (Node)

```bash
make fleditor-hex-smoke
```

Runs `test/fleditor/hex_roundtrip.mjs`, `hex_project_smoke.mjs`, and `hex_grid.mjs` (dump helpers, project wrapper, grid cell parsing).
- **`io.out*`** → terminal (normal). **`io.err*`** on default **`terr`** → same terminal, **gray** text (`flatWasmOnStderr`). Unhandled **PANIC** lines also go to stderr (gray in terminal), with **`[panic]`** / **`-- finished: panic — …`** summarizing the reason when WASM is rebuilt.
- **`localStorage`** key `flatl-fleditor-project`.

### Delete and reset

- **`+file`** / **`+dir`**, **`×`** delete.
- **Reset project** (**⟲** on the Project panel header) loads `main.fl` + `examples/` from disk manifest.
- Toolbar **Docs** → relative **`../doc_site/index.html`**. In docs, **Open fleditor** → **`../fleditor_site/index.html`**.

## Panels and layout

- **Project** (left) and **Terminal (I/O)** (below editor) use **`[−]`** on the panel header to **minimize** (not destroy state).
- Minimized panels appear on the **bottom dock** as **`[+]` Project** / **`[+]` Terminal** — click to restore.
- **↺** on the bottom dock (after the restore buttons) **Reset layout** — default: Project open, terminal minimized; does not change your `.fl` files.
- **Resize panels** (saved in layout prefs): wide screen — drag the **right edge** of Project; drag the **Terminal** title bar up/down. Narrow / stacked screen — drag the **editor** title bar (Project vs editor) and the **Terminal** title bar (editor vs terminal).
- **Run** still opens the terminal if it was minimized.
- **Undo** / **Redo** / **Save** / **Run** on the editor action bar; top toolbar is title, **Docs**, and status only.
- **Clear** on the terminal panel tool row (below the Terminal title).
- Run footer: `-- finished: OK` / `complete` / `FAIL` / `panic` / `error`; compile errors: `-- compile failed`.

Layout prefs: `localStorage` key `flatl-fleditor-layout`.

### Settings

- Toolbar **⚙ Settings** (right of **Docs**) opens a modal: **Display**, **Editor**, **Terminal**, **HTTP**, **Monitoring**, **Env**, **Path**, **About** (nav left, content right).
- **Display:** theme preset (**Dark**, **Light**, **Carbon**, **Turquoise Gray**, **Custom**, plus **My themes** you save). Colors apply live to chrome, **Project panel** (sidebar only), **Fl editor** + **FlatL syntax**, **Text editor**, **Hex editor**, and **Terminal**. Project panel background does not paint the editor area. Any manual color edit switches to **Custom**. **Save as new theme…** / **Delete theme** (user themes only) / **Reset to Dark**.
- **Editor:** font size, line numbers, tab size, word wrap (`flatl-fleditor-editor-prefs`).
- **Terminal:** font size, **Clear on Run**, **Program input** (`io.in*` — terminal inline vs dialog modal), **Max jumps** / **Max VM steps** / **No jump limit** (WASM run uses same limits as `flvm --max-jumps` / `--max-steps`; stored in `flatl-fleditor-terminal-prefs`).
- **Monitoring:** **Enable Monitoring** controls telemetry collection; **Open Monitoring automatically on Run** is OFF by default and only controls panel visibility. Monitoring can always be opened manually from the panel dock. Prefs: `flatl-fleditor-monitoring-prefs`.
- **HTTP:** if the WASM build has no `http` module (`http=0`), shows **No HTTP module in FlatL WASM build** (+ rebuild hint). When HTTP is present: **Cross-origin requests** ON/OFF (default ON). OFF refuses cross-origin URLs before `fetch` — it never bypasses browser CORS. Prefs: `flatl-fleditor-http-prefs`.
- **Env:** global prefs for native [`env`](./natives/env.md) (`use native env`). Key / value list with **Add / Update** / **Remove**; optional **Sensitive** hides the value in the list (shows a mask) — **Copy** still copies the stored value; **Edit** on a sensitive row leaves the value field empty so you do not re-display the secret. **Program args** (space-separated, quotes allowed) feed `env.args` / `env.argc`. Prefs: `flatl-fleditor-env-prefs` (not per-project). Injected into WASM at each **Run** (no browser/OS process env — `use_process=0` even if inject is skipped). Cleared by **Reset all settings**. Contract + smoke: [`env.md`](./natives/env.md) § Contract, `make fleditor-wasm-env-smoke`.
- **Path:** separator for core [`file.sep`](./natives/file.md) and optional [`path`](./natives/path.md): **Auto** (WASM default `/`), **`/`**, or **`\`**. Prefs: `flatl-fleditor-path-prefs`. Injected at **Run**; same override intended for future **`fs`**. Cleared by **Reset all settings**.
- Theme state: `localStorage` key **`flatl-fleditor-theme`**. Does not change project files or panel layout reset (↺).
- **About:** fleditor UI version, **flatL WASM** toolchain version, HTTP module / built mods (after `make fleditor-wasm`). **Reset all settings** — theme + editor + terminal + HTTP + Env + Path prefs only (not project or dock layout ↺).

## Limits

- Optional natives static-linked in WASM when declared with `use native`.
- **`def`**, **`func:executor`**, and linked **`blocks/executor.fl`** require a current **`flatl.wasm`** (includes `flat_func.c` in `Makefile.wasm`). If Run reports `expected use directive or block` on a `func:` line, rebuild WASM below and hard-refresh the browser.
- No Git/cloud sync in v1.

## Spck Editor (phone)

Copy **`docs/fleditor_site/`** into a Spck project; keep relative `wasm/`, `ext/`, etc.

## Rebuild WASM

```bash
make -f Makefile.wasm fleditor-wasm-clean
make fleditor-wasm
# or: make rebuild  (when emcc is on PATH)
```

Smoke after rebuild: `make fleditor-wasm-order-flow-smoke`.

Output: **`docs/fleditor_site/wasm/`**. See `Makefile.wasm` (`-DFLAT_WASM_BUILD`, `-s ASYNCIFY=1`).


### Code Map layouts (v1.3)

The Code Map provides three interchangeable layouts: **Vertical** (execution layers from top to bottom), **Horizontal** (execution layers from left to right), and **By file** (blocks grouped by source file). All layouts use the same analyzed nodes and transfers; layout changes never filter transfer edges. Edge colors continue to identify transfer types. Selecting a block highlights its incoming and outgoing transfers, and nodes can be repositioned by dragging. Zoom controls are available in the map toolbar.


## Monitoring panel and FB Dump

FLEditor uses one resizable **Monitoring** panel for runtime observability instead of creating a separate panel for each subsystem. The panel remains the same while a program is running or stopped: its header shows **Connected** or **Disconnected**, and the section selector for **MQ**, **Network**, **Runtime**, **Tasks**, and **Memory** remains available. The selected section is displayed below the selector. When stopped, live values are marked unavailable or retained as the last available snapshot; Network Monitoring includes virtual TCP/UDP counters plus HTTP transport counters (request totals, transport success/failure, response status classes, body byte totals and last result) and browser WebSocket client counters (connection lifecycle, messages and payload bytes). HTTP 4xx/5xx are completed HTTP responses, not transport failures. WebSocket counters in the WASM editor cover the browser client adapter; native server-side WebSocket counters are not included. HTTP/WebSocket counters are cumulative for the lifetime of the loaded WASM module.

Monitoring never switches to fbDump. Terminal, Monitoring and fbDump are three independent resizable panels; each has its own visibility, resize handle and persisted size, and each can be restored separately from the panel dock. On mobile, each panel keeps an independent pixel height so resizing one does not resize the others. Run opens Terminal as needed, but Monitoring remains closed unless Settings → Monitoring → Open Monitoring automatically on Run is enabled (default OFF). Program I/O opens Terminal only.

The **Network** section reads the existing WASM virtual-network snapshot and displays available TCP and UDP listener, peer/endpoint, pending-accept, queue-byte, datagram, and backpressure counters. HTTP and WebSocket are listed as protocol areas, but aggregate counters for those protocols are not currently exported to the editor. The **MQ** section reads live runtime-wide queue snapshots from `flat_wasm_mq_stats_json()` while a program runs. Each queue shows capacity, READY / IN_FLIGHT / DELAYED / NO_REPLY occupancy, total and available capacity, aggregate consumer delivery and settlement counters, retry counters, and DLQ counters where applicable. Queue IDs are runtime-local and are displayed as `Queue #N`; the editor does not require application code to print or query statistics. The snapshot is polled while MQ is selected and the program is running, and the last snapshot remains visible after disconnection. The current bridge exposes up to 64 queues per snapshot. The **Runtime** section reads `flat_wasm_runtime_stats_json()` and reports task-state totals, active scheduler/run counters, runtime lifecycle, Channel count, MQ queue count and event-subscription count. The **Tasks** section displays bounded per-task snapshots with task ID, lifecycle state, wait target, timer-wait, MQ-delivery, event-handler and cancellation-request indicators. Event-handler tasks include their `source subscription ID`, allowing a blocked handler to be traced to the event subscription that created it. The same view lists each subscription with source kind/ID, event name, cancellation/source-closed state, active handler count and pending event count (plus configured concurrency and queue capacity). Subscription snapshots are bounded to 64 records and explicitly mark truncation. Application topics (`task.topic`) are listed separately: registered topic IDs with open/closed state and per-topic event-name registry (up to 64 topics and 128 event rows per snapshot, with truncation flags). These registry rows describe declared topic/event names, not MQ or subscription delivery queues; task snapshots are bounded to 128 records and explicitly mark truncation. These snapshots are runtime-local and are polled while Runtime or Tasks is selected; the last snapshot remains visible after disconnection. Task records are destroyed during runtime cleanup, so the editor preserves the last sampled snapshot rather than querying a stopped runtime. Memory has a WASM telemetry API for tracked FlatL value storage. String Pool accounting includes dynamically grown slot/free-list metadata and STRING REF payloads; Collection Pool accounting includes dynamically grown slot/free-list/shape metadata, LIST/OBJECT bodies and their backing arrays. Pool metadata is allocated on demand and retained for reuse until the pool is destroyed. Its counters include current/peak bytes, cumulative byte growth/releases, active/peak allocations and allocation failures. The Monitoring Memory dashboard reads `flat_wasm_memory_stats_json()` while a program runs and presents an overview, String Pool / Collection Pool breakdown, allocation counters and a rolling 60-sample timeline plotting both sampled current bytes and the allocator high-water mark. Memory is sampled every 200 ms while its section is selected, and a final snapshot is captured before disconnect so short-lived allocation peaks remain visible even after current bytes return to zero. After a run stops, the last collected values remain visible and are explicitly marked as the last snapshot. This is not total WASM heap usage; VM scratch arrays, native-module buffers, network buffers and other libc allocations are outside the current measurement. The dashboard does not mix estimates with measured values.

When the user presses **Stop**, the graceful-shutdown modal remains open while the runtime drains. It reports elapsed shutdown time and the counts of active, waiting, running and ready tasks, then lists a bounded set of active task blockers with their wait reason (timer, MQ delivery, dependency task, event handler or other), cancellation-request state and originating subscription ID. A separate bounded list shows subscriptions that still have active handlers or queued events, including source kind/ID, event name and pending-work counts. **Force Stop** remains available in the same modal throughout graceful shutdown; it explicitly escalates to runtime cancellation and warns that active work can be interrupted. When the run call has returned, the modal becomes a **Shutdown report**: it summarizes completed, failed and cancelled tasks, lists each recorded terminal task with duration and source subscription when available, and replaces Force Stop with **Close Window**. The modal is intentionally not dismissed automatically, so the user can inspect the report before closing it. The bounded task terminal-history ring is enabled for the shutdown interval even when the optional Monitoring dashboard is OFF; this minimal report collection does not turn on the other Monitoring telemetry. Closing the report restores task-history collection to the Monitoring preference.

The **fbDump** editor action is independent from Monitoring and opens the dedicated fbDump panel. The panel can be minimized and restored from the panel dock, and its size and visibility are persisted independently. For an open `.fl` source file, it compiles the project entry point and displays the resulting bytecode disassembly. It uses the same disassembler as the `fbdump` command-line tool and does not execute the program. The bytecode view indicates whether the project source files used by the last successful compilation still match the current project. Its separate source-match indicator enables source navigation for mapped instructions; editing reachable `.fl` source disables that navigation until the next successful FbDump.

The fbDump panel header identifies the bytecode dump; the viewer content includes the compiled entry-point filename. Its metadata sections are independent collapsible panels, initially closed; **Code** is expanded by default. The block directory is shown as a table (label, ID, instruction pointer, and native-unit index), and unlabeled blocks are displayed as `(anonymous)`. FNAT lists global optional native declarations. FNUN groups native declarations by native unit and shows the blocks assigned to each unit. A native unit is a declaration set associated with blocks, not a module or a code block.

FFUN displays each user function separately, including its parameter and return counts, available type metadata, return names, implementation/executor blocks, and tag metadata when present. The binary FFUN table does not retain parameter names, so parameters are identified by index. The VCX seed is an initial capacity hint for a unique executor, not a hard capacity limit; zero represents the default seed for a unique executor or no child VCX for a global executor. The **Code** section groups instructions into per-block tables. Clicking a mapped instruction still opens the corresponding source file and line while the viewer is Connected.


## Project management: import and export

The Project panel keeps its file-tree controls compact. Use the **⋮** action in the Project heading to open **Project settings**.

- **Export project** creates a ZIP archive. Select individual files or use a folder checkbox to select/deselect all files below that folder. Select all / Clear controls are also available. Binary project files are written as their original bytes; text files are encoded using their project text encoding.
- **Import ZIP** accepts standard ZIP archives using STORE or DEFLATE compression. **Replace project** is the default and replaces the current project after confirmation. **Merge into project** adds archive files and overwrites same-path files after confirmation.
- **Import files** adds selected files to the current project. **Import folder** adds a directory tree, preserving relative paths when the browser provides them. Existing paths are overwritten only after confirmation.
- **Empty project** removes project contents and creates a blank `main.fl`. **Restore starter project** restores the default `main.fl` and bundled examples.

ZIP import rejects unsafe paths, encrypted archives, ZIP64 archives, unsupported compression methods, corrupt CRC values, and oversized archives. Current limits are 10,000 entries, 50 MiB per file, and 100 MiB total uncompressed data. ZIP export writes uncompressed entries for broad compatibility; imported ZIPs may use STORE or DEFLATE.

Project import/export works with the existing Project model in `localStorage`; it does not introduce a second project storage format.

## Networking and optional remote tunnel

FLEditor Settings → Networking configures the browser-local virtual TCP/UDP simulator and shows its live resource statistics. The simulator is offline and does not expose sockets to other tabs or devices. The optional Remote Tunnel has a separate endpoint profile and persistent FLT1 WebSocket client with Connect/Disconnect and HELLO/AUTH status. TCP and UDP routing policies are configured independently: each protocol can have exact host/IP and port-range rules selecting Local Simulator or Remote Tunnel, plus a default transport and a connection-establishment fallback policy. These routing preferences are persisted and validated; actual forwarding of program TCP/UDP sockets through FLT1 is still a subsequent integration step. The runtime TCP adapter now exposes an asynchronous external-peer contract with receive-event backpressure; the browser FLT1 channel mapping and runtime policy application are the next step. Disconnecting Remote Tunnel never disables the local simulator. See [FLEditor Remote Tunnel TCP runtime routing](REMOTE_TUNNEL_FLEDITOR_TCP_ROUTING.md) and [Remote Tunnel Operations](REMOTE_TUNNEL_OPERATIONS.md) for the runtime contract and deployment details.


### Channels monitoring

The Monitoring panel includes a Channels view with runtime-wide snapshots for each active shared Channel: its ID, stored variable count, registered participant count, tasks waiting on the Channel, and transaction lock state/owner. Channels are shared key/value stores and are not message queues; message delivery and queue occupancy belong in the MQ view. The WASM snapshot is bounded to 64 Channels and marks truncation when more exist. The view retains and labels its last snapshot after the program stops.


## Monitoring Settings

FLEditor provides a persistent Settings → Monitoring → Enable Monitoring preference.
When disabled, the editor stops periodic dashboard polling and does not request
new MQ, channel, runtime/task, network or memory snapshots. The Monitoring panel
remains present and indicates that collection is paused. Previously displayed
values are not refreshed while monitoring is disabled.

This is an editor-side collection/display switch. It does not alter FlatL program
semantics, transport behavior, or counters required by runtime features. Native
runtime telemetry instrumentation and its configuration are separate concerns;
this setting does not claim to disable native runtime counters.


## Task Inspector and bounded history

The Tasks section separates live tasks (Created/Runnable/Running/Waiting) from
completed and terminated tasks. When FLEditor Monitoring is enabled, terminal
tasks are recorded in a fixed 500-entry ring buffer. The oldest records are
evicted first and an eviction counter is exposed to the UI. History records
contain task ID, terminal state, elapsed runtime duration, source subscription
ID when available, dependency task ID, and a compact wait-reason code. The
history buffer uses fixed storage and does not allocate per transition.
Monitoring OFF prevents dashboard history collection during normal execution; an explicit graceful Stop temporarily enables the same bounded terminal ring for its shutdown report.


## Task lifecycle diagnostics

During graceful shutdown, the Stop modal compares the bounded task-history snapshot
with the history present when shutdown began. It reports tasks that reached a terminal
state during the shutdown window, including their final state, duration and source
subscription when available. The runtime's terminal task history is temporarily enabled
for this bounded report even if the Monitoring dashboard is disabled; other Monitoring
telemetry remains off. The modal stays open after the runtime stops and presents the
final report until the user selects **Close Window**.

Task Inspector entries can be opened from the shutdown report when Monitoring is
enabled. The inspector shows state, duration, source subscription, dependency and wait
reason from the retained history record. For tasks with retained transition events, it
also shows a lifecycle timeline and estimates total waiting time by summing
WAITING-to-next-transition intervals. Each task retains at most 16 events; if older
events were evicted, the UI shows the omitted count and the waiting-time total may be
incomplete. Timeline times are monotonic offsets from task creation, not wall-clock
timestamps.


## Monitoring performance and stress validation

Monitoring OFF stops the editor's periodic Monitoring timers entirely; it does
not leave 1-second or 200-ms no-op intervals running. The 1-second telemetry
poller exists only while Monitoring is enabled and a program is running. The
200-ms memory sampler exists only while the Memory section is selected.

Task-history recording is WASM/FLEditor-specific and is gated by the runtime
monitoring switch. With monitoring disabled, terminal task records are not
copied into the bounded history. This does not disable scheduler state required
for program execution. The native runtime build does not compile this
`FLAT_WASM_BUILD` history buffer and has no Native Monitoring UI.

Run `make fleditor-monitoring-performance-smoke` for source-level regression
checks. After building WASM, run `make fleditor-monitoring-perf` for an
informational A/B benchmark (Monitoring OFF vs ON) and a 500-entry ring-buffer
overflow stress check. Timings are reported, not thresholded, because they
depend on browser, WASM engine and host hardware.


### Performance validation status

The native `perf` category measures general FlatL VM/runtime baselines; it is
not a proxy for the FLEditor WASM history recorder. Use
`make fleditor-monitoring-perf` after an Emscripten build to measure actual
WASM task-heavy runs with Monitoring OFF/ON and to stress the 500-entry history.
The benchmark reports medians without fixed thresholds. The native runtime does
not include the WASM-only task-history ring and no native Monitoring UI exists.


## Task Inspector — history navigation

The Tasks section keeps the bounded 500-record terminal task history, while rendering at most 25 history rows per page. Use the Task ID search to narrow by task identifier, the Subscription ID filter to match a source subscription, and the sort selector to order by newest/oldest completion sequence or task duration. The Active, Completed and Terminated categories remain available. Pagination and filters affect the FLEditor view only; they do not change runtime scheduling or the fixed history capacity. Completion ordering follows the runtime history ring insertion order, not wall-clock timestamps.

## Task Inspector — dependency graph

The Tasks section includes a live wait-for graph for the active task snapshot. Each node identifies a live task and its current `waitingOn` target; links to task details reuse the Task Inspector. A directed cycle is classified as `DEADLOCK` only when every member is actively `WAITING`, reports the task/resource-owner dependency wait reason, and points to the next member in that same cycle. Other observed cycles are marked `SUSPECT CYCLE`. Timer waits, MQ delivery waits, event-handler waits and Barrier rendezvous do not expose task-to-task `waitingOn` edges and are not classified as deadlocks by this view. The graph reports only the primary blocker exposed by the current bounded telemetry snapshot; multi-blocker resource waits may require deeper runtime diagnostics. Targets absent from the live snapshot are shown as external to the current view. The graph is rebuilt from the existing bounded runtime task snapshot and does not retain a second history or change scheduling.

## Telemetry audit — native/runtime boundary

The native VM/runtime has no Monitoring UI and does not compile the FLEditor
WASM task-history ring. `FlatVmOptions.memory_stats` is optional allocator
telemetry for tracked string/collection value storage: a NULL pointer means
OFF (the default for callers that zero-initialize options). Callers that want
these counters pass a `FlatMemAllocatorStats` object after
`flat_mem_allocator_stats_reset()`; `flat_mem_allocator_stats_set_enabled()`
can pause/resume collection without detaching the pointer.

The scalar live-value counters exposed by the FlatL `mem.bool_used()`,
`mem.num_used()`, `mem.str_used()` and `mem.null_used()` APIs are different:
they are observable language functionality, not Monitoring diagnostics, so
they remain active regardless of the FLEditor Monitoring setting.

FLEditor WASM shares its Monitoring preference with allocator telemetry. When
Monitoring is OFF, the allocator stats object is disabled and the memory
snapshot reports `enabled:false`; when ON, allocation counters resume. The
WASM task-history ring remains compiled only for `FLAT_WASM_BUILD`.


## UIWeb browser host (implementation checkpoint)

FLEditor now contains the first UIWeb browser-host slice. It is deliberately
host-side only; the FlatL `uiweb` native API and WASM bridge are not yet exposed.

The host creates logical numeric window IDs, gathers pre-start requests into
one initial authorization group, and presents a FLEditor-owned modal listing
the requested popup windows. The **Open all windows** button attempts every
`window.open()` synchronously from its click handler. Popup blockers may still
reject individual windows; blocked requests and popup/channel handshake
failures remain available for retry from a new user gesture. The host never
substitutes internal tabs or iframes.

Every accepted popup gets its own `MessageChannel`. The popup bootstrap
validates its opener and per-window nonce, then clears `window.opener`; the
transferred channel becomes its only supported bridge back to FLEditor. It
supports host-to-page HTML and JavaScript commands plus page-to-host
`flat_emit(name, payload)` messages.
The host validates the popup source and origin before transferring a port.
Window close and runtime stop release their associated popup and channel
resources. Programs that do not request UIWeb do not open windows or display
the authorization dialog.

Run `make fleditor-uiweb-smoke` for the deterministic browser-host protocol
and lifecycle tests. At this checkpoint, `flat_emit()` reaches only the
FLEditor host callback; forwarding events into WASM and `task.spawnFor()` is a
separate upcoming implementation step.
