# FGD31 — FB Dense direct-FGIR fallback audit

## Purpose

Record the boundary between **direct FB Dense parsers** (FGD32 per-segment
dispatch) and **`expand_segment()` / `flat_fb_dense_expand_line()`** used for
regression equivalence and diagnostics. **Faza B (ian 2026):** `parse.c` no
longer lowers expanded text into FGIR (FGD35); unsupported segments error after
direct dispatch fails.

## Dispatch observed in `src/common/parse.c` (FGD32)

For a source line beginning with `&`:

1. Strip EOL `#.alias` with `flat_line_label_strip_eol()`.
2. Split the remainder into comma **segments** with
   `flat_fb_dense_split_packet()` (quoted commas and nesting respected). Each
   stored segment is prefixed with `&` again for per-segment parsers.
3. For **each segment**, try the direct parser chain in order (same ordering as
   before FGD32, but on one segment, not the whole physical line):
   - `flat_fb_dense_parse_func_call_line()` → `FGIR_FUNC_CALL`
   - `flat_fb_dense_parse_terminal_line()` → terminale
   - `flat_fb_dense_parse_assign_line()` → `FGIR_ASSIGN`
   - `flat_fb_dense_parse_guard_line()` → `FGIR_GUARD`
   - `flat_fb_dense_parse_call_block_line()` → `FGIR_CALL_BLOCK`
   - `flat_fb_dense_parse_call_line()` → `FGIR_CALL`
   - `flat_fb_dense_parse_lifecycle_line()` → `FGIR_FREE` / `FGIR_FREEZE`
   - `flat_fb_dense_parse_panic_line()` → panic family
   - `flat_fb_dense_parse_loop_line()` → loop family
   - `flat_fb_dense_parse_jump_line()` → `FGIR_JUMP`
   - `flat_fb_dense_parse_native_line()` → `FGIR_IO` / `FGIR_ASSIGN`
4. If no direct parser accepts the segment, **`flat_fb_dense_expand_line()` is
   consulted only for diagnostics** (FGD35): expansion failure keeps the expand
   error (`unknown dense op2`, etc.); expansion success yields
   `unsupported dense segment (missing direct parser)` — a gap to close in the
   matrix below.

Mixed opcode families on **one physical line** are therefore handled by
per-segment direct dispatch, not by requiring a single parser to own the full
packet. Regression: `flc_fb_dense#25`.

**Suite coverage (ian 2026):** `test/cases/flc_fb_dense/` cases **#1–#40**;
`./bin/run_tests flc_fb_dense -v`. See README in that folder for the #27–#40
topic map.

The EOL alias attaches to the **last instruction** emitted for the packet (final
segment). `FGIR_FUNC_CALL_VM` remains a downstream lowering decision; see
`plans/62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md`.

## What still uses `expand_segment()`

| Location | Role |
|----------|------|
| **`parse.c`** | **Nu** mai append FGIR din expand (FGD35). |
| **Direct parsers** (`as`, `na`, `gu`, `jp`, loops) | Umplu `FgirInstr.text` prin `dense_emit_direct_op2()` (fără `expand_segment`). |
| **`expand_segment()`** | Rămâne doar pentru `flat_fb_dense_expand_line()` (regresie / diagnostic). |
| **`flat_fb_dense_expand_line()`** | Echivalență text / teste / mesaj de eroare când direct returnează 0. |

**Mix pe virgulă:** rezolvat prin FGD32 (fiecare segment trebuie să aibă parser
direct); `flc_fb_dense#25` + liniile `*, ok` din #11, #15–#20 etc.

## Compatibility matrix (Faza B — living document)

Legend:

- **Parse direct:** segment acceptat de lanțul FGD32 fără expand în `parse.c`.
- **Text via expand:** parserul direct apelează `expand_segment()` pentru `ins->text`.
- **Structural IR:** câmpuri `FgirInstr` suficiente pentru compile fără re-parse (țintă v1b).
- **Fallback parse:** eliminat (FGD35).

| op2 / temă | Exemplu | Parse direct | `ins->text` azi | Structural IR (v1b) | Test `flc_fb_dense` |
|------------|---------|--------------|-----------------|---------------------|---------------------|
| `ok` `fl` `nx` `rt` | `&ok` | da | text fix / gol | parțial (`kind` only) | #4 compile; **#31–#33** runtime `rt`/`nx`/`fl` |
| `as` | `&as s0 p0`, `&as s1 s0` | da | `dense_emit_direct_op2` | nu | #5, #25, **#38** slot→slot |
| `na` | `&na n0 p0`, `-> sN`, 2+ args | da | `dense_emit_direct_op2` | nu | #1, #6, #7, #25, **#34** (`math.mod`) |
| `gu` | `==`, `!=`, `<`, fail | da | `dense_emit_direct_op2` | nu | #8, #25, **#28** `!=`, **#29** `<`, **#30** FAIL |
| `jp` | `&jp #blk` | da | `dense_emit_direct_op2` | nu (jump extras) | #9 |
| `ca` | `&ca #blk` | da | inline `call #…` | nu | #10, **#31–#33** |
| `cb` | `&cb s0 -> s1`, fără `->` | da | inline `call block …` | nu | #14, **#39** fără bind |
| `fr` `fz` | `&fr s0` | da | inline free/freeze | nu | #11 |
| `pn` `px` `pr` `pl` | `&pr s0, pl s1, px` | da | inline panic text | nu | #12, #13 |
| `lp` `wh` `dw` `fe` `fo` | `&fe p0 s1 #b` | da | `dense_emit_direct_op2` + extras | parțial (loop fields + text) | #15–#17 |
| `fc` | `&fc d0 …`, tag lipsă | da | segment dens + `func_*` | parțial | #18–#20, **#40** `type.tag.not_accepted` |
| mix virgulă | `as,gu,na,ok` | da (per segment) | n/a | — | #25, #26 |
| catalog `pN`/`sN` | `p99`, `s99` | eroare parse | — | — | **#35**, **#36** |
| necunoscut op2 | `&fb` | eroare | `expand_line` msg | — | #3 |
| EOL `#.alias` | pe pachet | da | — | — | #21–#24 |
| **sparse ↔ dense** | `program.fl` + `program_dense.fl` | da | text clasic vs `&` | — (T0 echivalent) | **#27** (`cmp -s` + run) |
| **`.fmod` + dense** | `@fb:*` în modul, `&` în `def` | da | ca `.fl` | — | **#37** (+ entry `executor.fl`) |

### V1 — echivalență text ↔ dense (închis pentru milestone)

| Livrabil | Stare | Dovadă |
|----------|--------|--------|
| Aceeași **`.fb` T0** + run | **anchor** | `flc_fb_dense#27` — `cmp -s sparse.fb dense.fb`, apoi `flvm` |
| `expand_line` vs parse direct (FGIR) | opțional viitor | Nu e încă un test automat în CI; `expand_line` rămâne pentru diagnostic (FGD35). Pachete noi pot copia pattern-ul #27. |
| Erori catalog | da | #35, #36 |

**Backlog opțional (nu blochează v1b):** perechi equiv suplimentare (#41+), test `expand_line` ≡ IR dump pe un corpus mic.

### V1 — `.fmod` + dense (închis pentru milestone)

| Livrabil | Stare | Dovadă |
|----------|--------|--------|
| `@fb:pool` / `@fb:slots` în `.fmod` | da | `037_fb_dense_fmod_catalog` |
| `&` în corp `def` exportat | da | `dense_bump.fmod` → `m.bump()` |
| Entry leagă executor | da | `use …/blocks/executor.fl` în `program.fl` (ca `fmod/001`) |

**Backlog opțional:** `func:callVM 1` + dense în `.fmod` (variantă `fmod/004`).

### Criterii înainte de v1b compile — checklist

1. ~~**Scoate `expand_segment()` din parserele directe (parse path)**~~ — **FGD36**.
2. ~~**FGD35:** fără expand → `classify` în `parse.c`.~~
3. ~~**V1-equiv-tests / V1-fmod-mix** (milestone teste)~~ — #27, #37; matrice #1–#40.
4. **Forme acceptate doar de `expand_line`:** dacă apar în sursă → parser direct nou sau eroare clară; **nu** reintroduce fallback în `parse.c`.
5. **v1b** — vezi secțiunea următoare (implementare).

Comparație la echivalență (regresie): `kind`, `text`, metadata (`call_*`, `func_*`, `line_label`), **T0 byte-identic** unde e cazul, run/exit.

---

## Pregătire v1b — FGD37+ (fără T1 / fără schimbare VM)

**Scop:** `compile.c` și `flat_func_lower_program` consumă câmpuri FGIR (și/sau indici catalog), nu
`flat_assign_split_line` / `flat_native_split_call` pe text generat din dense.

**Stare IR azi** (`include/fgir.h`): `FgirInstr` are `text[]` + câmpuri structurale pentru apeluri,
loop-uri, `fc` (`func_name`, `func_args`, `func_rets[]`, tag). **Lipsesc** indici explíciti
pool/slot/native pentru `as` / `na` / `gu` marcat ca „din dense”.

### Ordine recomandată de implementare

| Pas | Id | Fișiere | Livrabil |
|-----|-----|---------|----------|
| 1 | **FGD37** | `include/fgir.h`, eventual `flat_fb_dense.h` | Extindere `FgirInstr`: flag „dense_origin” + rhs/lhs ca indici catalog **sau** enum operand (pool/slot/literal); păstrează `text` pentru `--dump-ir` / compat. |
| 2 | **FGD38** | `flat_fb_dense.c`, `parse.c` | La emit direct din `&`, umple câmpurile structurale; `dense_emit_direct_op2` devine sursă de adevăr dual (text + indici). |
| 3 | **FGD39** | `compile.c` | Fast path `FGIR_ASSIGN` / `FGIR_IO` / `FGIR_GUARD`: dacă operandii sunt structurați, emit T0 **identic** cu calea text (verificat cu #27 extins sau `cmp` pe `.fb`). |
| 4 | **FGD40** | `flat_func.c` (lower) | `FGIR_FUNC_CALL` / `_VM`: argumente doar din `func_*` + slot map, fără re-parse `ins->text` când `fc` vine din dense (#18–#20). |
| 5 | **FGD41** | teste | Minim: păstrează #27; adaugă 1–2 cazuri „doar structural path” (ex. `--dump-ir` fără `text` populat) **sau** bench intern; nu e obligatoriu T1. |

### Invariante (nu le rupe v1b)

- **T0** rămâne formatul implicit `.fb`; fast path-ul compile trebuie să producă **aceiași octeți** ca azi.
- **VM** neschimbat în v1b.
- **`flat_fb_dense_expand_line`:** rămâne pentru regresie manuală / viitoare suite equiv; nu revine în `parse.c`.

### Primul PR v1b (sugerat)

Începe cu **`FGIR_ASSIGN` din `&as`** (un operand pool + un slot): cel mai mic fast path în
`compile.c`, verificat extinzând #27 sau un nou `041_…` cu aceeași pereche sparse/dense după
eliminarea populării `text` doar pentru acel opcode (feature flag intern sau `text` paralel până la
green tests).

Detalii apeluri: `plans/62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md` (lower VM + `fc` text gap).

**Decizie reprezentare FGIR (A vs B):** încă deschisă — vezi
[64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md](64_FGD37_V1B_COMPILE_REPRESENTATION_FORK.md).

## Explicit non-goals

- Matricea **nu** intră în `compile.c` sau în cod de runtime; rămâne aici.
- FGD35 nu schimbă gramatica sursă, T0, VM sau semantica op2 — doar elimină
  re-parse-ul expand → FGIR din `parse.c`.
