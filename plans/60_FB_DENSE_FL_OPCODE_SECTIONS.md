---
name: Dense .fb payloads + secțiuni opcode în .fl
overview: "v1: sintaxă & + @fb:*, pod expand→text→FGIR, .fb T0. v1b (următor): dense→FgirInstr direct, fără re-parse text la compile. v2: T1 payloads and VM support; direct FGIR parsing is the default dense path, not a public option."
todos:
  - id: FB0-plan-doc
    content: "FB0: Plan (acest fișier); normativ doc_src la implementare v1/v2 (English)"
    status: completed
  - id: V1-syntax-sketch
    content: "V1: Gramatică & + op2 segmente (virgulă); @fb:slots/pool; na -> opțional; echivalență var=native() = na … -> var (un FGIR)"
    status: completed
  - id: V1-parse-dense
    content: "V1: Parser — & linie → split , → expand segmente la text; op2 necunoscut (ex. fb) sau & gol → eroare"
    status: completed
  - id: V1-equiv-tests
    content: "V1: test/cases — text vs linii & echivalente → același .fb T0 și run"
    status: in_progress
  - id: V1-fmod-mix
    content: "V1: .fmod — text OK; linii & opționale"
    status: pending
  - id: V1b-dense-fgir-direct
    content: "V1b: & + cataloage → FgirInstr direct (kind, bind, native/pool/slot index); fără expand obligatoriu la text"
    status: in_progress
  - id: V1b-compile-dense-path
    content: "V1b: compile.c — fast path din instrucțiune densă marcată; nu flat_native_split_call / assign re-parse pe text"
    status: pending
  - id: V1b-expand-optional
    content: "V1b: expand text păstrat doar regresie/debug (dump IR / test echivalență); nu pipeline default"
    status: in_progress
  - id: V2-spec-payload-t1
    content: "V2: Spec payload T1 — SLOT, POOL, OP_NATIVE_D / OP_ASSIGN_D; .fb v10 sau DENSE bit"
    status: pending
  - id: V2-vm-t1
    content: "V2: flvm dual-path T1; fbdump mnemonice ≤3 litere"
    status: pending
  - id: V2-guard-loop
    content: "V2: guard/loop dens în .fb; renunțare graduală la stringuri în payload"
    status: pending
isProject: true
---

**Copie publicată în `plans/`** — aceeași intenție ca [.cursor/plans/fb-dense-bytecode-fl-opcode-sections.plan.md](../.cursor/plans/fb-dense-bytecode-fl-opcode-sections.plan.md). La actualizări majore, păstrează cele două fișiere aliniate.

# FGIR / dense în `.fl` — fazare graduală

Plan de design. **Docs normative** în **English** la implementare. Acest fișier poate fi în română.

## Legături

- **Native / manifest:** [native-modules.plan.md](../.cursor/plans/native-modules.plan.md)
- **Block `@` attrs:** `doc_src/BLOCK_ATTRS.md` — `@call:pre` deasupra `#block`
- **Memorie:** [mem-pool-ref.plan.md](../.cursor/plans/mem-pool-ref.plan.md)
- Cod: `parse.c`, `compile.c`, `vm.c`, `fgir.h`, `flat_fb_dense.c`, `flat.h`
- **Apeluri / VM lower:** [62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md](62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md)
- **Audit fallback:** [63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md](63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md)

---

## Principiu (decizie produs)

| Etapă | Sursă umană | Ce adăugăm | `.fb` emis | VM |
|--------|-------------|------------|------------|-----|
| **Azi** | doar `.fl` text | — | T0 (stringuri) | interpretor actual |
| **v1** | **`.fl` text rămâne default** | `&` + `@fb:*`; **pod** expand→text→FGIR | **T0** | neschimbat |
| **v1b** | la fel | **dense → `FgirInstr` direct**; `flc` nu serializează la text ca pas obligatoriu | **încă T0** (emit poate încă stringuri) | neschimbat |
| **v2** | text + `&` | payload binar T1, fără stringuri pe hot path | **T0+T1** | dual-path |

**Nu sărim pași:** mai întâi **cum punem FGIR în `.fl`** și echivalență cu textul; **apoi** optimizări (stringuri, slot, viteză). Renunțarea la sursa umană / la stringuri în imagine = **optimizare v2**, nu condiție pentru v1.

---

## Obiectiv v1 (prioritar)

1. Autorii continuă **`binds_list.fl`**-style fără linii `&`.
2. **Gradual:** linii care încep cu **`&`** (pachet FGIR), **același indent** ca textul, **amestecate** în bloc.
3. Expand → **aceeași FGIR** ca textul echivalent → **`.fb` T0**.
4. **Nu** descompunem `var = native(...)` în `as` + `na`; legarea rămâne **`->`** pe segmentul `na` (ca `io.outln(p) -> v`).

## Stare implementare (ian 2026)

**Pod v1 (expand obligatoriu):** încă prezent ca **fallback per segment** (FGD34) și în unele parsere directe care umplu `FgirInstr.text` prin `expand_segment()`.

**Parse direct (FGD11–FGD34, în curs):** `parse.c` face split pe virgulă (FGD32), apoi per segment setează `kind` (+ metadata) fără `classify()` pe calea directă. Teste `flc_fb_dense#1`–`#40` (inclusiv `#12` panic-state, `#25` pachet mixt, `#27` equiv+cmp, `#31`–`#33` terminale runtime, `#37` `.fmod` dense).

**FGD35:** `parse.c` nu mai face expand → re-parse FGIR; vezi matricea în `plans/63`.

**Încă lipsește pentru v1b închis:**

- parsere directe fără `expand_segment()` intern + IR structural pentru compile;
- IR complet pentru `compile.c` fără re-parse `ins->text` (inclusiv apeluri / VM lower);
- `V1-equiv-tests`, `V1-fmod-mix`.

**Compile:** `flat_compile_fgir` consumă în continuare în principal **`ins->text`** (T0 neschimbat).

```text
&na n1 p0 -> s1  →  (direct) kind + text canonic  →  compile încă split pe text
```

---

## Obiectiv v1b (următoarea fază — **parse parțial; compile fast path rămâne**)

1. La parse, liniile `&` construiesc **`FgirInstr` populat structural** din `op2`, `pN`/`nN`/`sN` și cataloage (`@fb:pool`, `@fb:natives`, `@fb:slots`).
2. **`kind`** setat direct (`FGIR_OK`, `FGIR_IO`, `FGIR_ASSIGN`, …); **`call_out`** / bind din `-> sN`; native și argv rezolvate din indexi (nu din șir `mod.func(...)` re-scris).
3. **`compile.c`**: ramură **dense/fast path** — emit din câmpuri + indexi, **fără** `flat_native_split_call_prog(ins->text, …)` / `flat_assign_split_line` pe linii care provin din `&`.
4. **`ins->text`**: opțional — doar pentru mesaje de eroare, `--dump-ir`, sau mod debug; **nu** pas obligatoriu între dense și bytecode.
5. **Încă `.fb` T0** este acceptabil la v1b: „direct” = **IR intern**, nu neapărat opcodes T1 în imagine. Stringurile în payload pot rămâne până la **v2** dacă emit-ul T0 le cere.
6. **Expand la text** rămâne util ca **test de regresie** (dense vs text expandat → același run), nu ca calea default a parserului.

### Mapare conceptuală (v1b)

| Segment dense | `FgirInstr` direct |
|---------------|-------------------|
| `&ok` / `&fl` / `&nx` / `&rt` | doar `kind` terminal |
| `&na n1 p0 -> s1` | `FGIR_IO` sau model `->` = `FGIR_ASSIGN` (ca la text); `call_out` = `slots[1]`; native din `natives[1]`; argv din `pool[0]` |
| `&as s0 p0` | `FGIR_ASSIGN`; LHS slot, RHS literal pool |
| virgulă pe aceeași linie | N instrucțiuni, fiecare construită direct |

### Două niveluri de „direct” (decizie)

| Nivel | Ce eliminăm | `.fb` |
|--------|-------------|--------|
| **v1b — IR direct** | parse dublu dense→text→compile | poate rămâne **T0** |
| **v2 — imagine directă** | stringuri în payload pe hot path | **T1** + VM dual-path |

v1b **nu înlocuiește** v2; îl pregătește (aceiași indexi pool/slot/native în IR).

### Pipeline țintă v1b

```text
.fl (& + @fb:* + text amestecat)
  → parse: & → FgirInstr direct (+ text normal neschimbat)
  → flat_compile_fgir (dense fast path + cale text pentru rest)
  → out.fb T0
```

### Non-obiective v1b

- Schimbare obligatorie format **T1** sau **VM** (rămân v2).
- Înlocuirea completă a liniilor text (`guard`, `for`, `@` attrs) — rămân pe calea text până au `op2` sau lowering separat.

---

## Obiectiv v2 (după v1b stabil)

1. Payload **T1** în `.fb` (slot, argv tipizat, pool literal).
2. `flvm` fast path pentru T1; emit T1 din FGIR acolo unde formatul o cere (fără flag compiler dedicat).
3. `fbdump` dens; guard/loop fără linii `for(...)` în payload.

## Non-obiective

- flatL-complete; asm `MACH_*` în `.fb`; fmod doar-binary fără sursă (v2+).
- **v1:** schimbare format `.fb` sau VM pentru viteză.

---

## Problema (motivația v2, nu blocant pentru v1)

Azi T0 re-parsează stringuri la `OP_ASSIGN` / `OP_NATIVE` / `OP_GUARD`. v1 **nu** rezolvă asta în `.fb`; v1 rezolvă **modelul de sursă** (FGIR vizibil în `.fl`). v2 atacă imaginea bytecode.

---

## Sintaxă sursă (direcție preferată — v1)

**Fără `{}`.** Indent ca flatL normal.

### Cataloage header (opțional) — **ordine = index**, fără `p0`/`n0` în definiție

Sub fiecare `@fb:…`, linii **indentate** până la dedent (următorul `@`, `#`, sau coloana 0). Pe fiecare linie: **tokeni separați prin spații**; **oricate** tokeni pe linie; poți continua pe linii noi — indexul crește **în ordinea citirii** (stânga→dreapta, apoi linia următoare).

#### `@fb:pool` → referințe **`p0`**, `p1`, … doar în liniile `&`

Definiție: **doar valori** (literal flatL: `'…'`, `"…"`, număr). **Fără** prefix `p0` în catalog.

```flat
@fb:pool
  'mariadb://…'
  'SELECT …'  7  'fleditor-dbmar-binds-ok'
```

- `'mariadb://…'` → **p0**; `'SELECT …'` → **p1**; `7` → **p2**; `'fleditor…'` → **p3**.

#### `@fb:natives` → referințe **`n0`**, `n1`, … doar în segmente `na`

Definiție: **doar nume calificate** native (`io.outln`, `dbmar.open`, …). **Fără** `n0` în catalog.

```flat
@fb:natives
  io.outln dbmar.open dbmar.prepare
  dbmar.close
```

- `io.outln` → **n0**; `dbmar.open` → **n1**; … (ordinea concatenată pe toate liniile).

Expand: `&na n1 p0 -> s1` → `dbmar.open(<p0>) -> db` (text echivalent).

#### `@fb:slots` → referințe **`s0`**, `s1`, … în `&as` / `->` / args

Definiție: **nume variabilă** (simbol flatL), index implicit:

```flat
@fb:slots
  code db stmt row title
```

- `code` → **s0**, `db` → **s1**, … (în `&`: `s0`, `s1`; expand la numele din catalog).

```flat
use native dbmar

@fb:slots
  code db stmt
@fb:pool
  'mariadb://…'  'SELECT …'  7  'ok-tag'
@fb:natives
  io.outln dbmar.open dbmar.prepare dbmar.close

#worker
  &na n1 p0 -> s1
  &na n2 s1 p1 -> s2
  &ok
```

**Notă:** în **definiții** nu apar `p0`/`n0`; în **operanzi `&`** da (`p0`, `n1`, `s0`).

### Linia `&` = pachet FGIR (în bloc — amestec cu text)

**Fără `@fb:stream`.** **Fără indent extra.** **Fără `{}`.** **Fără repeta `&` după virgulă.**

Gramatică:

```text
& <ws>? ( <segment> ( "," <segment> )* )?
<segment> = <op2> <operands>?
<op2>     = exact 2 caractere (tabel normativ: ok, na, as, rt, fl, …)
```

- Spații după `&` **opționale** (`&ok`, `&            ok`).
- **Virgulă** = mai multe instrucțiuni FGIR pe **aceeași linie sursă**: `&as s0 p0,na n0 s0,ok`
- **v1 (pod):** expand → `classify` (fallback per segment, FGD34).
- **v1b (în curs):** segment → `FgirInstr` direct pe majoritatea op2; expand doar unde matricea FGD31 nu e încă închisă (vezi `plans/63_…`).
- Linie **fără `&`** → flatL normal.

**`na` și `->` (ca textul flatL, nemodificat):**

| Dense | Echivalent text | FGIR (un instr) |
|--------|-----------------|-----------------|
| `&na n0 p0` sau `&na io.outln p0` | `io.outln(...)` | `FGIR_IO`, fără bind |
| `&na n0 p0 -> s0` | `io.outln(...) -> s0` | `FGIR_IO` + bind |
| idem | `s0 = io.outln(...)` | același ( **nu** `as`+`na` ) |
| `&as s0 p0` | `s0 = …` (RHS simplu) | `FGIR_ASSIGN` |

**`->` pe segmentul `na`:** opțional; la **sfârșitul segmentului** când există legare.

**Erori:** `&` fără segment; **op2 necunoscut** (ex. `&fb` — `fb` nu e în tabel); virgulă în operand (v1: folosește `p0` din pool).

### Pipeline v1 (implementat — pod text)

```text
.fl (text + linii &… + optional @fb:slots/@fb:pool)
  → parse: & expand → text în FgirInstr
  → classify / extras ca text
  → flat_compile_fgir (re-parse text) → out.fb T0
```

### Pipeline v1b (țintă următoare fază)

```text
  → parse: & → FgirInstr direct
  → flat_compile_fgir (dense path + text path) → out.fb T0
```

### Pipeline v2 (viitor)

```text
  → emit T1 unde e cazul + T0 fallback
```

---

## Model T0 / T1 (doar v2)

| Tier | Conținut |
|------|----------|
| T0 | string payloads (actual) |
| T1 | slot, tags, pool index |

Secțiuni tail `SLOT` / `POOL`, `OP_NATIVE_D`, etc. — documentate la **V2-spec**, nu înainte de parser v1.

Segmente **op2**: v1 → text → T0; **v1b** → `FgirInstr` direct → T0; **v2** → T1 în imagine.

---

## Faze și todos

| Fază | Id-uri | Livrabil |
|------|--------|----------|
| **v1** | V1-syntax … V1-fmod-mix | `&` + cataloage; pod expand→text; teste T0 |
| **v1b** | V1b-dense-fgir-direct … V1b-expand-optional | dense→`FgirInstr`; compile fără re-parse text; expand opțional |
| **v2** | V2-spec … V2-guard-loop | T1, VM, mai puține stringuri în payload |

**Următorul pas de implementare (ian 2026):** milestone teste **V1-equiv** (#27) și **V1-fmod-mix** (#37) închise; matrice #1–#40 în `plans/63`. Urmează **v1b** — FGD37+ (compile fără `text` pentru dense); **fork deschis** între câmpuri per opcode vs cataloage FGIR ca `@fb:*`: [64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md](64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md); pregătire în `plans/63`.

---

## Teste

- **Suites:** `test/cases/flc_fb_dense/` — `suite = "flc_fb_dense"`, cazuri **#1–#40** (`./bin/run_tests flc_fb_dense -v`); `categ=default`, incluse în `make test`.
- **v1:** perechi text / mix `&` — compile + run identic; erori slot/pool, `&fb` singur.
- **v2:** T1 vs T0 același stdout; bench opțional.
- `run_tests` + `case.toml`; fără Python.

---

## Deschis

- Reguli exacte dedent pentru `@fb:pool` multi-linie vs `@` single-line attrs azi.
- Tabel complet **op2** (2 caractere, fără coliziuni).

---

## Decizii închise

- [x] **Sursa umană `.fl` text** rămâne calea principală la început; migrare **graduală**.
- [x] **v1 înainte de v2:** FGIR în sursă înainte de optimizare stringuri în `.fb`.
- [x] **Fără `{}`**; **fără `@fb:stream`**; linia `&` = pachet FGIR, nu secțiune `&fb`.
- [x] **op2** (2 chars) + **virgulă** între segmente; **un singur `&`** per linie; spații după `&` OK.
- [x] **amestec** `&` / text la același indent.
- [x] **`na` + `->` opțional** — ca flatL; **`var = native(...)` ≡ `na … -> var`**, nu `as`+`na`.
- [x] **`@fb:slots` / `@fb:pool` / `@fb:natives`** doar header; index **implicit din ordine** (fără `p0`/`n0` în definiție).
- [x] **Pool/natives:** mai mulți tokeni pe linie, separați prin spații; stringuri între ghilime.
- [x] **Operanzi `&`:** `p0`, `n1`, `s0` — sau formă lungă `dbmar.open` unde e permis.
- [x] **out.fb** portabil; fără asm arch în planul curent.
- [x] **Fără sufix `v1`** pe directivă (`@fb:dense v1` respins); evoluție prin toolchain / v2 `.fb`.
- [x] **Țintă `flc`:** dense nu rămâne definitiv ca expand→text→re-parse; **v1b** = `FgirInstr` direct (IR), **v2** = payload T1 în `.fb`.
- [x] **v1 actual** = pod de echivalență; acceptat temporar, nu arhitectură finală.
- [x] **Fără `-Odense`:** retras din roadmap; dense → FGIR direct este comportamentul normal al `flc`, nu opțiune CLI.
- [ ] Gramatică finală v1 — la V1-syntax-sketch.
- [ ] Detaliu câmpuri / flag „dense” pe `FgirInstr` sau paralel — la design **V1b** (înainte de cod).

---

## Context

- JAR + JVM: același `out.fb` portabil; optimizări VM nu schimbă regula la v1.
- Retras: `@fb:dense { }`, marker `&fb`; rămâne **linia `&` + segmente op2**, virgulă, amestec cu text.

## Decizie FGD10

Inventarul complet al celor 23 de `FgirInstrKind` și contractul de lowering direct sunt documentate în [61_FGIR_23_OPCODE_INVENTORY.md](61_FGIR_23_OPCODE_INVENTORY.md). Parsarea directă în FGIR este calea implicită pentru liniile `&` / cataloage `@fb:*`. **`-Odense` este retras** — nu există și nu va exista flag public pentru dense; v2 înseamnă doar payload T1 + VM, nu o opțiune separată de compilare. T0 și VM rămân neschimbate în tranziția inițială.


## FGD11 — direct terminal opcode group

FGD11 introduces the first direct-FGIR path for operand-free terminal segments: `ok`, `fl`, `nx`, and `rt`. A packet made entirely from these segments is appended directly to the current `FgirBlock`; it does not expand into intermediate FlatL text. Packets containing any other op2 continue through the existing expansion path, so mixed/incomplete groups retain their previous behavior.

The new regression case `flc_fb_dense#4` covers all four terminal kinds and a comma-separated packet. T0 emission and runtime semantics are unchanged.


## FGD12 — direct FGIR assignment packets

FGD12 extends the direct dense-to-FGIR path to assignment packets (`as`).
An `&` packet is handled by the direct path only when every top-level segment
is an `as` segment. Each segment is resolved against `@fb:slots` and
`@fb:pool` using the existing operand rules, then appended as `FGIR_ASSIGN`
directly to the current FGIR block. Mixed packets continue through the existing
expansion path so that unsupported operations retain their established behavior.

The emitted `FgirInstr.text` remains the canonical assignment expression because
the downstream T0 compiler still consumes the expression text; the parser no
longer reclassifies the generated line to discover that it is an assignment.

Validation in FGD12: `make flc` and direct compilation of
`test/cases/flc/039_fb_dense_assign_direct/program.fl` succeeded. Full runtime
validation remains for the user's Termux test run.


## FGD13 — direct FGIR native-call packets

FGD13 introduced direct handling for packets composed entirely of **unbound**
`na` segments. **Result bindings (`na … -> sN`) and the current direct native
path are specified in FGD14** (assignment vs IO kinds). Historically, FGD13
relied on the segment expander for catalog resolution; later stages still use
`expand_segment()` to fill canonical `text` even on the direct path until v1b
IR is complete.

The `flc_fb_dense#6` test exercises multiple native calls in one packet.


## FGD14 — direct native calls with result binding

FGD14 extends the direct native packet path to `na ... -> sN` result bindings.
The expanded native expression is stored as `FGIR_ASSIGN`, while unbound native
calls remain `FGIR_IO`. The existing expansion fallback remains for mixed packets.
The regression case `flc_fb_dense#7` covers result binding followed by native output.

## FGD15 — direct comparison guards

FGD15 adds the `gu` dense segment for comparison guards. Its compact grammar is
`gu <left-operand> <comparison> <right-operand>`, where comparison is one of
`==`, `!=`, `<`, `>`, `<=`, or `>=`. Operands use the existing dense catalog
resolution rules (`sN` and `pN`). A packet containing only `gu` segments is
appended directly as `FGIR_GUARD`; other packets retain the expansion fallback.
The canonical comparison text is preserved for the existing guard compiler and
local-handler processing. Regression case `flc_fb_dense#8` covers a slot/pool equality
guard. T0 and VM behavior are unchanged.


## FGD16 — direct explicit jumps

FGD16 adds the `jp #block` dense segment for explicit, named block jumps.
Packets containing only `jp` segments are emitted directly as `FGIR_JUMP`;
the existing call-extra extraction retains the target metadata used by later
linking and VM stages. Local `#:` targets and call arguments are intentionally
not part of this segment. Regression case `flc_fb_dense#9` verifies that the jump
skips the fall-through instruction and reaches the named target. T0 and VM
behavior are unchanged.


## FGD17 — direct named block calls

FGD17 adds the compact `ca #block` segment for explicit named block calls
without arguments. Packets containing only `ca` segments are appended directly
as `FGIR_CALL`, and `parse_call_extras()` extracts the named target metadata
used by existing linking and VM stages. Calls with parameters, result binding,
and local `#:` targets are intentionally left to the existing fallback and
will be handled in a later stage. Regression case `flc_fb_dense#10` verifies that the
callee runs and returns to the caller. T0 and VM behavior are unchanged.


## FGD19 — direct lifecycle operations

FGD19 adds direct FGIR parsing for `fr sN` and `fz sN` dense segments. The
segments resolve only declared `@fb:slots` references and become `FGIR_FREE`
and `FGIR_FREEZE` with the same canonical `free(name)` / `freeze(name)` text
used by the ordinary parser and compiler. Packets containing only lifecycle
segments are handled directly; mixed packets remain on the existing expansion
fallback. Regression case `flc_fb_dense#11` exercises both operations at runtime. No
bytecode or VM behavior is changed.


## FGD20 — direct panic-state operations

FGD20 adds direct FGIR parsing for panic-state operations using three two-character
segments: `px` resets the panic state, `pr sN` binds `panicReason()` to a declared
slot, and `pl sN` binds `panicLoc()` to a declared slot. The parser resolves the
slot references through `@fb:slots` and constructs `FGIR_PANIC_RESET`,
`FGIR_PANIC_REASON`, and `FGIR_PANIC_LOC` directly with the same canonical text
consumed by the existing compiler. Packets containing only these panic-state
segments are handled directly; packets containing other segment groups retain
the established expansion fallback. No bytecode or VM behavior is changed.
Regression case `flc_fb_dense#12` covers all three forms in one dense packet sequence.


## FGD21 — direct explicit panic raise

FGD21 adds the operand-free `pn` dense segment for an explicit `PANIC`. The
parser emits `FGIR_RAISE_PANIC` directly, retaining the existing compiler's
panic-handler resolution and T0 `OP_PANIC` emission. `pn` rejects operands.
Packets containing only panic operations (`pn`, `px`, `pr sN`, `pl sN`) use the
direct path; mixed packets continue through the established expansion fallback.
Regression case `flc_fb_dense#13` verifies runtime routing to `#panic.#worker.any`.
No VM or bytecode format changes are introduced.


## FGD22 — direct dynamic block calls

FGD22 adds the `cb <block-id-operand> [-> sN]` dense segment for the existing
`call block <expression>` operation. The operand is resolved with the established
`@fb:pool` / `@fb:slots` value rules; an optional result binding resolves through
`@fb:slots` and is retained in `FgirInstr.call_out`. All-`cb` packets are
constructed directly as `FGIR_CALL_BLOCK`. Mixed packets retain the expansion
fallback, which now also understands `cb`. The existing `OP_CALL_BLOCK` payload
and VM behavior are unchanged. Regression case `flc_fb_dense#14` exercises a runtime
dynamic block call and compiles a mixed `cb` packet.


## FGD23 — direct named loop packets

FGD23 adds the `lp #block` dense segment for the existing named-body `loop('#block')`
form. All-`lp` packets are constructed directly as `FGIR_LOOP`; the parser retains
the named body in `foreach_block`, which is the field consumed by the existing
T0 compiler. The expansion fallback also recognizes `lp`, so mixed packets retain
their established behavior. Local `#:` loop bodies and loop forms with other
operands are intentionally not included. Regression case `flc_fb_dense#15` checks the
direct named-loop FGIR representation and a mixed `lp`/terminal packet. No VM or
bytecode behavior is changed.


## FGD24 — direct conditional loop packets

FGD24 adds `wh <condition-operand> #block` and `dw <condition-operand> #block`
for named-body `while` and `dowhile` instructions. The condition operand is
resolved using the existing dense pool/slot value rules, and the explicit body
must be a named `#block` target. All-`wh` / all-`dw` packets are appended
directly as `FGIR_WHILE` / `FGIR_DOWHILE`; `parse_while_extras()` populates the
existing condition and body metadata consumed by the compiler. Mixed packets
retain the expansion fallback. Local `#:` bodies and multi-token condition
expressions are not part of this compact form. Regression case `flc_fb_dense#16`
checks both direct FGIR forms. No VM or bytecode behavior is changed.


## FGD25 — direct for and foreach packets

FGD25 adds `fe <collection-operand> sN #block` and `fo <limit-operand> sN #block`
for named-body `foreach` and `for` instructions. The collection/limit operand is
resolved using the existing dense pool/slot value rules; the iteration variable
must be an explicit `@fb:slots` reference, and the body must be an explicit named
`#block`. All-`fe` / all-`fo` packets are appended directly as `FGIR_FOREACH` /
`FGIR_FOR`, then populated through the existing `parse_foreach_extras()` and
`parse_for_extras()` metadata parsers. Mixed packets retain the expansion fallback.
Local `#:` bodies are intentionally not included. Regression case `flc_fb_dense#17`
checks direct metadata and mixed-packet fallback. No bytecode or VM behavior is
changed.

## FGD26 — function-call pipeline audit

FGD26 audits the remaining `FGIR_FUNC_CALL` / `FGIR_FUNC_CALL_VM` inventory
entries. They are not independent source-level opcodes: ordinary call sites are
first classified after linking by `flat_func_try_classify_call()` and
`flat_func_reclassify_program()`, then resolved for overload/tag metadata by
`flat_func_resolve_call_sites()`. VM dispatch is selected later from function
metadata (`func:callVM`) during lowering. No FB Dense function-call grammar is
specified in this stage because a lossless representation must preserve qualified
names, argument lists, multiple return bindings, optional/dynamic tag sections,
post-link overload resolution, and the dispatch mode. See
[62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md](62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md).
Documentation only; no parser, compiler, bytecode, or VM behavior changes in
that stage.


## FGD27 — direct function-call packets

FGD27 introduces `@fb:defs` as a function-name catalog and `fc dN ... -> sN`
for direct `FGIR_FUNC_CALL` construction. Arguments and result bindings are
resolved from the existing `@fb:slots` catalog. The optional tag section follows
the argument slots after `;` and is retained for the existing post-link
function-tag resolver. Linking continues to perform normal overload/tag
resolution, and lowering continues to choose ordinary or VM dispatch from
function metadata. No FGIR struct, T0, or VM format changes.

## FGD28 — dynamic tag slot references and overload coverage

FGD28 keeps the FGD27 `fc dN` grammar and completes its tag operand handling.
A bare `sN` following `;` is resolved through `@fb:slots` to the corresponding
FlatL variable name before the existing post-link resolver and VM runtime
expression evaluator consume it. Other tag expressions remain unchanged.
Regression coverage exercises repeated function names in `@fb:defs`, distinct
tagged overloads, a dynamic tag selected from a slot, and a literal-tag call.
No new FGIR fields, bytecode format, or VM behavior are introduced.


## FGD29 — preserve EOL line-label aliases on direct FGIR packets

FGD29 preserves the existing `#.ident` EOL alias when an FB Dense packet is
accepted by a direct parser. The dense dispatch path strips the suffix using the
existing `flat_line_label_strip_eol()` routine before opcode parsing, then copies
the alias into the existing `FgirInstr.line_label` field after appending the
instruction(s). For a packet that emits multiple FGIR instructions, the source
line alias is assigned to the final emitted instruction, matching the source
line's completion point. No FGIR fields or panic/`#or` handler resolution rules
are added or changed. The existing compiler and handler resolver continue to
resolve `#panic.#main.<alias>` and `#or.#main.<alias>` through `line_label`.
Regression cases `flc_fb_dense#21` and `flc_fb_dense#22` cover direct native-result panic routing
and direct guard `#or` routing. T0 and VM behavior are unchanged.



## FGD30 — comma-packet line-label regression coverage

FGD30 adds regression coverage for the existing FGD29 EOL alias propagation
when a single dense source line expands to multiple direct FGIR instructions.
The source-line alias must identify the final instruction emitted by that
packet, matching `fgir_block_apply_dense_line_label()` semantics.

- `flc_fb_dense#23`: two native calls in one comma packet;
  `#.badNum` is attached to the final native call and routes to
  `#panic.#main.badNum`.
- `flc_fb_dense#24`: two assignments followed by a guard in one comma packet;
  `#.badCmp` is attached to the final guard and routes to
  `#or.#main.badCmp`.

No FGIR structure, T0, VM, or panic/OR routing changes are made.


## FGD31 — direct-FGIR fallback boundary audit

FGD31 documents the current dispatch order and the exact remaining role of
`flat_fb_dense_expand_line()`. Direct parsers now cover every `FgirInstrKind`
source family, but the fallback still handles mixed opcode-family packets and
any legacy accepted forms not yet recognized by a direct parser. It must not be
removed solely on the basis that each opcode family has a direct parser.

The compatibility matrix and removal criteria are recorded in
`plans/63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md`. This stage is
documentation-only: no grammar, parser, FGIR, T0, or VM changes.

## FGD32 — per-segment direct dispatch for comma packets

FGD32 introduces a top-level comma packet splitter for FB Dense source lines.
The splitter respects quoted strings and parenthesis nesting, and each segment
is passed independently through the existing direct FGIR parsers. Directly
recognized segments are emitted as FGIR instructions in the same block; a
segment not recognized by a direct parser is expanded through the existing
FB Dense expansion path. The source-line alias is applied to the final direct
instruction emitted by the packet.

- `flc_fb_dense#25`: mixed assignment, guard, native call, and terminal operations on
  one physical line; verifies the direct FGIR dump and runtime output.

No FGIR structure, T0 opcode, or VM semantics are changed.


## FGD33 — quoted-comma packet regression coverage

FGD33 adds a regression test for the top-level packet splitter introduced in
FGD32. A comma inside a quoted pool value is operand data, not a packet
separator; the native call must remain one instruction and preserve the full
string.

- `flc_fb_dense#26`: a native call whose pool operand contains a comma, followed by
  `ok` in the same physical line. The test verifies the complete string is
  delivered to the native call and the packet still dispatches the terminal
  segment independently.

No parser grammar, FGIR structure, T0 opcode, or VM semantics are changed.

## FGD34 — immediate fallback lowering (historical)

FGD34 changed the per-segment fallback path so expanded fallback lines were
classified and appended before the next segment. **Superseded by FGD35** for
`parse.c` (fallback removed); retained here as changelog context only.

## FGD35 — remove parse-time expand → FGIR fallback

After FGD32 per-segment direct dispatch, the legacy path that expanded a failed
segment to ordinary FlatL text and re-parsed it into `FgirInstr` in `parse.c` is
removed. Unsupported segments now fail with the expand diagnostic (unknown
`op2`, malformed operand) or an explicit “missing direct parser” error when
expansion succeeds but no direct parser matched — indicating a matrix gap in
`plans/63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md`.

`flat_fb_dense_expand_line()` remains for equivalence tooling; direct parsers may
still call `expand_segment()` to fill canonical `text` until v1b structural IR is
complete. Full `flc` regression including `059`. No T0 or VM change.


## FGD37 — arhitectura FGIR / FB vNext (decizie aprobată)

FGD37 închide fork-ul de reprezentare: se alege **B — cataloage și operanzi
structurați generici**, nu câmpuri dedicate per opcode în `FgirInstr`.

Deciziile arhitecturale sunt documentate integral în
[64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md](64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md).
Punctele normative:

- FGIR folosește `op2` și operanzi generici tipizați, cu cataloage scoped per
  unitate `.fl` / `.fmod`; `text` nu este sursă obligatorie pentru compile.
- FB vNext folosește identități imuabile `VALUE_ID`; reasignarea actualizează
  legătura numelui la o valoare nouă, fără suprascrierea valorii vechi.
- KPOOL păstrează subtipurile numerice exacte (`sX`, `uX`, `f32`, `f64` și
  celelalte constante FlatL). Conversiile și comparațiile rămân implementate
  central în runtime.
- Definițiile `<schema>` sunt păstrate complet în secțiunea conceptuală
  `SCHEMAS`, inclusiv câmpuri, liste, obiecte imbricate, referințe recursive
  și constrângerile gramaticii reale. Inventarul descriptorilor se face din
  parser, validator și suita `types` înainte de fixarea layout-ului binar.
- Schemele sunt contracte statice; obiectele, listele, matricile/vectorii,
  validarea, COW, reference counting și shape metadata rămân responsabilitatea
  `flvm`. FB nu introduce un sistem paralel `VECTOR` / `MATRIX`.
- FB v6 rămâne funcțional în paralel până la validarea completă a vNext.

FGD37 este etapă de arhitectură și planificare; nu modifică parserul, FGIR
executabil, formatul FB v6 sau VM-ul. Implementarea începe cu FGD38.


## FGD38 — Structural FGIR Model B scaffold

Added the generic in-memory representation selected in FGD37: per-source-unit
dense catalogs with owned dynamic tables, tagged index operands, a generic
dense-op discriminator, and dense-unit ownership on blocks/programs. Lifecycle
helpers release catalog strings and preserve unit scope when cloning blocks.
No dense parser migration or T0/FB v6 output change is included; FGD39 begins
the incremental `as` / `na` / `gu` migration.


## FGD39-v1 — FGIR dense catalog ownership and unit scope

The parser now transfers its per-source `@fb:*` catalog into the owning
`FgirProgram` as an `FgirDenseUnit`, including the source path and the pool,
slot, native, and definition tables. Blocks retain the local unit index `0`
while parsing a source unit.

During linking, each imported `.fmod` / module and the entry source contributes
its dense catalog to the final program. Block `dense_unit_index` values are
remapped to the appended catalog range, so identical local indices or names in
different source units cannot alias. The no-import path retains its directly
parsed unit catalog. This is ownership/scope plumbing only: dense instructions
still use their existing compatibility text and no `as` / `na` / `gu` operand
lowering or FB v6 format change is included.
