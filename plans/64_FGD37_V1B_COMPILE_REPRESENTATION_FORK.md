# FGD37 — v1b / „faza 3”: reprezentare FGIR fără `text` la compile

**Status:** decizie deschisă (ian 2026)  
**Context conversație:** după închiderea podului expand→FGIR în `parse.c` (FGD35), dense acceptat merge pe **parsere directe**; `compile.c` încă re-parsează `FgirInstr.text` pentru `ASSIGN` / `IO` / `GUARD` etc.  
**Premisă explicită:** nu există utilizatori fb_dense în producție; **nu** ne angajăm la compatibilitate înapoi pentru reprezentarea FGIR dense.

**Legături:** matrice parse [63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md](63_FGD31_DENSE_DIRECT_FGIR_FALLBACK_AUDIT.md) · apeluri / lower [62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md](62_FGD26_FUNCTION_CALL_DIRECT_FGIR_DESIGN.md) · roadmap [60_FB_DENSE_FL_OPCODE_SECTIONS.md](60_FB_DENSE_FL_OPCODE_SECTIONS.md)

---

## Ce e deja închis (nu redeschidem aici)

| Subiect | Stare |
|---------|--------|
| `expand_line` → `classify` → FGIR în `parse.c` | **Eliminat** (FGD35) |
| Segment `&` fără parser direct | Eroare (eventual mesaj ajutat de `expand_line`, **fără** emit FGIR) |
| `expand_segment` / `dense_emit_direct_op2` pe calea parse | Parsere directe; `dense_emit_direct_op2` produce încă **linie canonică în `text[]`** |
| Teste milestone v1 | `flc_fb_dense` #1–#40; equiv anchor **#27** (`cmp -s` + run); fmod **#37** |

**Invariant de regresie** pentru orice variantă v1b: aceeași emisie **T0** (și run) unde testele cer — în special **#27**.

---

## Problema de rezolvat la faza 3

```text
Azi:  &as s0 p0  →  parser direct  →  FGIR_ASSIGN + text="tag = '…'"
                                    →  compile: flat_assign_split_line(text)  →  .fb T0

Țintă: compile nu mai depinde de text pentru instrucțiuni din dense;
       text (sau echivalent lizibil) rămâne doar pentru --dump-ir / debug.
```

Liniile FlatL **clasice** (fără `&`) pot rămâne pe `text[]` pe termen scurt sau migra ulterior — decizia de mai jos vizează în principal **porțiunea dense**.

**Precedent existent:** bucle (`fe`/`wh`/`fo`), `ca`/`cb` (`call_target`), `fc` (`func_*`) folosesc deja câmpuri structurate la compile; `as`/`na`/`gu` nu.

---

## Două direcții (fork — una va fi aleasă)

### Opțiunea A — câmpuri structurate pe `FgirInstr` (per familie opcode)

**Idee:** extinde `FgirInstr` cu câmpuri dedicate (`assign_lhs`, `assign_rhs`, `guard_op`, `native_argc`, …) + flag (`fgir_operand_structured` sau similar).

| Parsare dense | `text` |
|---------------|--------|
| Umple câmpurile; **`text` gol** | |
| Compile | Ramură per `kind` care citește câmpurile; emit T0 ca azi |
| `--dump-ir` | `flat_fgir_format_line(ins)` sintetizează linie FlatL din câmpuri |

**Pro**

- Incremental: primul PR poate fi doar `&as` (FGIR_ASSIGN).
- Minimă schimbare conceptuală față de `kind` + extras deja folosite la loops/calls.
- Nu obligă imediat un model de „catalog FGIR” la link.

**Contra**

- `FgirInstr` crește pe axe noi la fiecare op2 / extensie gramatică.
- Duplicare conceptuală față de vocabularul `@fb:*` + `pN`/`sN`/`nN` din sursă.
- Calea spre `.fb` cu payload indexat (v2) tot cere un pas de „traducere” din câmpuri disparate.

---

### Opțiunea B — FGIR ca fb_dense: cataloage + op2 + operanzi indexați

**Idee:** la nivel de `FgirProgram` (sau per **unitate** sursă: main, `.fmod`) tabele ca `@fb:pool`, `@fb:slots`, `@fb:natives`, `@fb:defs`; instrucțiunea dense e **op2 + operanzi** (`SLOT 0`, `POOL 1`, …), nu o linie FlatL rescrisă.

Exemplu conceptual:

```text
FgirDenseCatalog (per unitate)
  pool[], slots[], natives[], defs[]

FgirInstr (variantă dense)
  kind = FGIR_DENSE sau flag dense + op2 enum
  op2 = AS | NA | GU | FC | …
  operands[] = { tag, index } × N
  text[] = gol la compile; dump reconstituie „&as s0 p0” sau linie FlatL
```

| Compile | Rezolvă indici → nume/literale din catalog → payload T0 (ca azi) sau direct T1 (viitor) |
| `--dump-ir` | Listează cataloage + mnemonic / segment `&…` |

**Pro**

- Un singur vocabular sursă ↔ FGIR ↔ (viitor) bytecode dens.
- Instrucțiune mică; nu explodează `FgirInstr` cu zeci de `char[]` per opcode.
- Apropie **.fb** de fb_dense când emitterul T1 scrie indici în loc de stringuri.

**Contra**

- Model de **scope / link**: cataloage per fișier vs merge la link; `.fmod` + apel `m.bump` trebuie regândite explicit.
- Migrare mai largă: loops/panic/`fc` pot rămâne hibride o perioadă (text + extras vs op2).
- Mai mult design upfront înainte de primul PR.

---

### Opțiunea hibridă (menționată, nealesă)

1. **A** pentru primul livrabilitate (`as` → compile fără text).  
2. **Refactor spre B** când se atacă `na`/`gu`/T1 — risc de muncă dublă dacă B e ținta finală clară.

Utilă doar dacă vrem feedback rapid; **de evitat** dacă echipa e de acord că B e direcția strategică.

---

## `--dump-ir` și debug (ambele opțiuni)

Principiu comun:

- **Compile:** nu citește `text` pentru dense marcat.
- **Dump:** un helper central (`flat_fgir_format_line` sau dump catalog + op2) produce ieșire lizibilă.
- Opțional: păstrare `dense_segment[]` (segmentul sursă `&as s0 p0`) **doar** pentru debug, fără rol în compile.

Fără compat: dump-ul poate afișa preferențial forma dense (`&…` + tabele) în loc de linie FlatL sintetică.

---

## Relația cu `.fb` / v2 (T1)

| Strat | Opțiunea A | Opțiunea B |
|-------|----------|------------|
| T0 imediat | Câmpuri → rezolvare la string în payload (ca azi) | Indici FGIR → rezolvare la string în payload (ca azi) |
| T1 viitor | Trebuie mapat din câmpuri la opcodes indexate | Emitter natural: aceiași operanzi în bytecode |

**Apropiere de fb_dense în fișierul `.fb`** = ales în **v2 emitter**, nu automat din A sau B; **B** minimizează duplicarea pe drum.

---

## Întrebări deschise (pentru decizie)

1. **Ținta strategică:** incremental A sau pivot direct B?  
2. **Catalog FGIR:** un catalog per fișier sursă suficient (main + fiecare `.fmod` separat)?  
3. **Linii text pure:** rămân indefinit pe `text[]` sau tot catalog (ex. pool global program)?  
4. **`fc` / lower VM:** unificăm pe op2 dense sau păstrăm `func_*` + închidem gap-ul `ins->text`?  
5. **Primul PR:** doar `as` + #27, sau scaffold B (catalog + un op2)?  
6. **Teste dump-ir:** stdout exact vs extras structurate — ce preferăm după schimbare?

---

## Criterii de alegere (checklist)

| Criteriu | A | B |
|----------|---|---|
| Timp până la primul green `compile` fără text | Mai scurt | Mai lung |
| Cost total până la T1 / `.fb` dens | Mai mare (refactor) | Mai mic |
| Uniformitate cu `@fb:*` în sursă | Medie | Mare |
| Risc regresie link fmod | Mai mic | De analizat |
| Mărime `FgirInstr` pe termen lung | Crește | Stabilă (operanzi mici) |

---

## Pași implementare (indiferent de fork — de reordonat după decizie)

1. Specificare în `include/fgir.h` (A sau B).  
2. Parsere dense: nu mai popula `text` pentru op2 aleși.  
3. `compile.c` + scan variabile (`varset`) + `native_use` validate: cale dense.  
4. `flat_fgir_dump` / format line.  
5. `flat_func_lower` pentru `fc` fără re-parse text compact.  
6. Teste: #27 obligatoriu; extindere opțională #41+.

---

## Istoric notițe (rezumat discuție)

- **„Am terminat cu expand?”** — La **parse**, da; la **compile**, încă nu (text în FGIR).  
- **Fără backwards compat** — permis `text` gol pentru dense; testele suitei sunt contractul.  
- **Îngrijorare mărime FGIR** — motivul principal pentru care **B** a fost propusă ca alternativă la câmpuri per opcode.  
- **Decizie:** încă **nealternativă** între A și B; acest document o păstrează deschisă.

---

## Următor pas după decizie

- Bifă în acest fișier: `DECIZIE: A | B | hibrid (…)`.  
- Actualizare secțiune „Pregătire v1b” din `plans/63` să pointeze la fork-ul ales (înlocuiește descrierea generică FGD37 cu câmpuri `assign_*` dacă se alege B).  
- Primul PR conform ordinii de mai sus.