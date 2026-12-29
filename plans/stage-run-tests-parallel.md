# Stage — `run_tests` paralel pe suite (`-p`)

## Status

**Implementat (2026-12-29).** `src/run_tests/parallel.c`, `shared.c`, lock în `case.c`, docs în `TOOLCHAIN.md`. Deciziile de mai jos sunt normative pentru implementare și pentru `doc_src/TOOLCHAIN.md`.

## Goal

Accelera rularea suitei de teste prin **mai mulți procese copil**, fiecare rulând **o suită la un moment dat** (cazuri serial în suită), cu **coadă comună de suite** și coordonare pentru cache-ul harness C (`bin/test-obj/`). Fără schimbare de comportament când **nu** se folosește `-p`.

## Motivation

- ~2000+ cazuri; multe suite sunt `pipeline` (`flc`/`flvm` în `{tmp}`), pot rula în paralel cu suite harness-heavy.
- Suitea `flvm` (și `mq`, `sync`, …) domină timpul; cu coadă de suite, workerii liberi preiau alte suite în loc să aștepte un val fix.
- Paralel pe **cazuri** în același proces ar crește contention pe `make` + `test-obj`; modelul ales limitează la **W** procese și **un lock** pe cache.

## Arhitectură

### Procese

| Rol | Responsabilitate |
|-----|------------------|
| **Părinte** | Parse argv, discover + filtre, construiește **coada de suite** distincte cu ≥1 caz selectat, spawn **W** copii, **dispecer** (următoarea suită liberă), **singurul writer** pe stdout utilizator, agregare Passed/Failed/exit code, footer `Total tests time`. |
| **Copil (worker)** | Loop: primește nume suită → rulează cazurile acelei suite **serial** (ordine discover: suite + id) → trimite evenimente părintelui → cere următoarea suită până la epuizare. **Nu** moștenește `-p`. În mod worker: **fără** scriere user-facing directă pe stdout (tot prin protocol). |

### Coadă și workeri

- La start, părintele atribuie primele suite din coadă (până la **W** copii).
- Când un copil **termină o suită întreagă**, revendică **următoarea suită neluată** din coadă (dispecer în părinte, nu lock file pe listă).
- **O singură suită activă per copil** în orice moment; același proces poate rula mai multe suite succesiv în sesiune.

### Număr workeri **W**

```
W = min(N, număr_suite_selectate)
```

unde **N** vine din `-pN`.

## Flag `-p`

| Regulă | Comportament |
|--------|----------------|
| Fără `-p` | Comportament actual (un proces, serial). |
| `-p1` | **Eroare** — mesaj: paralel minim `-p2`; pentru serial nu folosi `-p`. |
| `-p2` … `-p16` | Valid. |
| `-p17` sau mai mult | **Eroare** — maxim `-p16`. |
| O singură suită în selecție + `-p` | **Eroare** (ex. `run_tests json -p4`). |
| `număr_suite ≥ 2` și `-pN > număr_suite` | Se pornesc **`număr_suite`** copii, nu N (ex. 2 suite + `-p16` → 2 copii). |
| `-p` + `--list*` | Fără run (ca acum pentru list). |
| `-p` + `-o` / `--outlive` | **Incompatibil** — eroare sau refuz explicit. |

Header la start (exemplu): `[W/W children]` — reflectă **workeri efectivi**, nu neapărat valoarea din `-p`.

### Număr suite în selecție

- După aceleași filtre ca la run normal: `categ`, filtre `suite` / `suite[id]`.
- Se numără **suite distincte** cu cel puțin un caz selectat (nu numărul total de cazuri).

## Cache harness (`bin/test-obj/`, `make` în `cmd`)

### Problemă

Mai mulți copii pot rula `make test-*` simultan și scrie aceleași obiecte în `bin/test-obj/<config-key>/` (vezi `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`).

### Decizie

- **Lock exclusiv per cheie de cache** (director `test-obj/<key>` sau fișier `.lock` în el), de tip **`flock`** pe fd (eliberare la moartea procesului).
- Lock la invocări care ating compilarea în cache comun (practic în jurul `make` din `case.toml` `exec` / `command`), **nu** la `pipeline` `flc -o {tmp}/…`.
- Procesul care deține lock-ul compilează; ceilalți **așteaptă**, apoi refolosesc obiectele (link rapid în `{tmp}`).

### Platformă

- POSIX: `flock` în `flat_port` sau wrapper în `run_tests` / `case.c`.
- Windows: echivalent (`LockFileEx`) sau documentare limitare `-p` POSIX/WSL pentru prima iterație.

## Output (mod `-p`)

### Principii

1. **Un singur `===`** după blocul inițial de start; **nu** se repetă la schimb de suită sau la erori (evită zgomot cu multe `-v`).
2. **Fără** header worker „mereu vizibil” (fără TUI, fără redraw, fără cursor fix) — liniile worker sunt **log liniar**, finish-first.
3. **Părintele** este singurul care scrie pe stdout utilizator; flush per caz = bloc trimis copil → părinte → **un `write` atomic** (sau mutex doar în părinte dacă mai multe thread-uri de citire pipe).
4. Contor global **`(k/total)`** = cazuri selectate în întreaga sesiune (pass + fail + skip), același spirit ca `(run/total)` în mod compact serial.

### Start sesiune (fără `-e`)

```text
run_tests json io date types -p4
[4/4 children]
-1/4: json (start)
-2/4: io (start)
-3/4: date (start)
-4/4: types (start)
===
;...;...... (40/253)
```

- **`-i/W`** = slot worker (1…W), nu index suită în listă.
- Sub `===`: bandă globală de progress — `.` / `F` / `s` / `;` (primul succes per suită, ca acum), wrap la **`-w`** cu `(k/total)`.

### Schimb suită (fără `===` suplimentar) — CR output 2026-12-29 (implementat)

**Nu** amesteca liniile worker cu banda de puncte pe **aceeași linie** ca punctele.

#### Cu `-s` / `--suites`

La `suite_done` (handoff sau `(end/left)`):

1. Închide banda de progress (`par_progress_finish_line` — puncte + `(k/total)` dacă linia e deschisă).
2. Linie dedicată worker, **fără** `(k/total)` pe ea.

```text
....................... (1640/253)
..... (1645/253)
-2/4: uibash (end/left 2)
............ (1657/253)
-1/4: json (done) => values (start)
....F.... (120/253)
```

#### Fără `-s` (mod compact paralel)

- **Handoff** (workerul primește următoarea suită): **nu** se închide banda de progress; dispecerizare silențioasă — punctele continuă (inclusiv `;` la primul succes pe suită nouă).
- **`(end/left N)`**: mesajul se **amână** într-o coadă; se tipărește **după** următorul wrap natural `(k/total)` al benzii, sau înainte de `Passed:` dacă run-ul se termină cu linie deschisă.

```text
=== 
;........................................ (800/2134)
-2/10: uibash (end/left 9)
;........................................ (840/2134)
```

- **`(end/left N)`** — workerul nu mai primește suite; **`N`** = workeri **încă activi după** ce acest slot iese (`active_workers - 1` în părinte; ultimul → `left 0`).

- Liniile **`-%d/W: … (start)`** de la începutul sesiunii rămân neschimbate.

### Mod `-e`

La **începutul fiecărui caz** pe slot, actualizare linie worker (ca în serial):

```text
-1/4: json #3 (2/57) parse list simple numbers
```

(`k/N` = poziție în **suita curentă** a workerului; globalul rămâne pe banda de progress.)

### Mod `-v`

La **fail**: după `F` pe banda de progress, bloc detaliu imediat dedesubt (finish-first), fără `===`:

```text
F
  io #5 expect exit 0 got 1
  …tail capturat…
```

### `-s` / `--suites` cu `-p` (CR 2026-12-29, implementat)

| Situație | Fără `-s` | Cu `-s` |
|----------|-----------|---------|
| Start inițial `-i/W: suite (start)` | **Da** (înainte de `===`) | **Da** |
| Handoff `(done) => next (start)` | **Nu** (bandă continuă) | **Da** (finish bandă, apoi linie) |
| Worker gata `(end/left N)` | **Da**, amânat până la wrap / final | **Da** imediat după finish bandă |
| Închidere bandă la `suite_done` | **Nu** la handoff | **Da** la handoff și la `(end/left)` |

În mod compact (`-p` fără `-s`) rămâne în principal banda de progress; `(end/left)` apare la granițele `(k/total)`, nu la fiecare terminare de suită pe slot. `-s` adaugă vizibilitate la handoff și rupe banda înainte de liniile de slot.

### Alte flaguri cu `-p`

| Flag | Cu `-p` |
|------|---------|
| `-s` / `--suites` | Vezi tabelul de mai sus (handoff între suite). |
| `-w` | Wrap pe banda globală. |
| `-t` / `--time` | De specificat la implementare (per caz în protocol sau doar footer). |
| `-yN` / `--pstyleN` | Stil de afișare paralel (vezi secțiunea următoare); independent de `-s`. |
| culori | Părintele aplică aceleași reguli TTY / `NO_COLOR`. |

### Parallel output style (`pstyle` / `-y`)

Stil **opțional** de output pentru **orice** **`-pN`** (paralel **suite-only** și **`-pN` + `--pfill`**). **Un singur nivel** per rulare — nu se cumulează stiluri.

#### CLI

| Formă | Nivel | Status | Comportament |
|--------|--------|--------|----------------|
| *(absent)*, **`-y0`**, **`--pstyle0`** | **0** | implementat | Output paralel normal (fără extra-uri pstyle). |
| **`-y1`**, **`--pstyle1`** | **1** | implementat | Cu **`--pfill`**: linie live **`-%d/W: suite #id (steal)`** la fiecare claim furat. **Fără fill**: no-op. **Independent** de **`-s`**. |
| **`-y2`**, **`--pstyle2`** | **2** | implementat | Rezumat per worker **înainte** de **`Passed:`** (vezi **`pstyle2`**). **Fără** steal live. |
| **`-y3`**, **`--pstyle3`** | **3** | implementat | Snapshot la **20 s**, contoare **cumulate** (vezi **`pstyle3`**) + footer ca **`pstyle2`**. **Fără** steal live. |
| **`-y4`**, **`--pstyle4`** | **4** | implementat | Ca **`pstyle3`**, snapshot = **delta** `cases`/`steal` (vezi **`pstyle4`**). Footer **cumulativ**. |
| **`-y5`…`9`**, **`--pstyle5`…`9`** | 5–9 | — | **Eroare** până la documentare + implementare. |
| **`-y`** fără cifră | — | implementat | **Eroare**. |
| **A doua** **`-yN`** sau **`--pstyleM`** în aceeași comandă | — | implementat | **Eroare** (ex. **`-y1 -y2`**, **`-y2 -y3`** interzise; nu „ultimul câștigă”). |

Constantă implementare: **`RUN_TESTS_PARALLEL_PSTYLE_MAX`** în `run_tests_shared.h` (ridicată când apare un nivel nou). Parse în `shared.c`; efect în `parallel.c` (suite + fill).

**`-s`** rămâne doar pentru start / handoff / `(end/left)` în timpul run-ului — **nu** controlează pstyle.

#### `pstyle2` — rezumat per worker (înainte de totaluri)

După închiderea benzii **`(k/total)`** (și după flush eventuale **`Fails list:`** / footer timing — exact ca banda compactă), **înainte** de:

```text
Passed: … Failed: … Total: …
Total tests time: …
```

tipărește **`===`** pe linie proprie, apoi **câte o linie per slot** worker, în ordine **`k = 1 … W`** (footer **`pstyle2`** / **`pstyle3`** / **`pstyle4`**; snapshot **`pstyle3`** cumulativ, **`pstyle4`** delta):

**Fără `--pfill`** (paralel suite-only):

```text
===
-1/3: 5 suites (20 cases)
-2/3: 10 suites (30 cases)
-3/3: 2 suites (40 cases)
Passed: 433 Failed: 0 Total: 433
Total tests time: 1191 ms
```

**Cu `--pfill`**:

```text
===
-1/3: 5 suites (20 cases + 3 steal)
-2/3: 10 suites (30 cases + 10 steal)
-3/3: 2 suites (40 cases + 12 steal)
Passed: 433 Failed: 0 Total: 433
Total tests time: 1191 ms
```

##### Semnificația contoarelor (per worker / slot)

| Câmp | Definiție |
|------|-----------|
| **`suites`** | Număr de **suite distincte** în care workerul a **executat** cel puțin un caz (owned sau furat). Ex.: a terminat owned pe **A** și a furat din **B** → **2 suites**. |
| **`cases`** | Cazuri rulate ca **owned** — claim pe suită deținută de worker (include serial pe suite în mod **`-p`** fără fill; în fill, claim-uri cât workerul e owner pe acea suită). **Nu** include furatul. |
| **`steal`** | Cazuri rulate după **`claim_steal`** / dispatch furat (**doar cu `--pfill`**). Pe linie: **`+ S steal`** (și **`+ 0 steal`** când **`S = 0`**). |

**`S` nu este legat de `M`:** `+ steal` poate fi **mai mare** decât `cases` (sau chiar mult mai mare). Exemplu **`-p2`**, suite **A** = 30 cazuri, **B** = 100:

- **1/2** termină **A** (30 owned), apoi fură masiv din **B** în timp ce **2/2** e încă owner pe **B**:  
  `1/2: 2 suites (30 cases + 60 steal)`
- **2/2** pe **B**, multe id-uri luate de **1/2**:  
  `2/2: 1 suites (40 cases)`  
  (fără `+ steal` dacă nu a furat el)

Verificare: **Σ (cases + steal)** pe toți workerii = **`Total`** din summary (433 = 20+3 + 30+10 + 40+12 în exemplul schematic).

##### Contorizare (implementat pentru `pstyle2`; refolosit la `pstyle3`)

- Părintele incrementează la fiecare **`run suite id`** (fill dispatch) sau la fiecare **`done`** (suite-only): **`cases_owned++`** / **`cases_steal++`**; **`suite` set** per worker.
- **`pstyle1`** și **`pstyle2`** / **`pstyle3`** nu se combină pe aceeași comandă.

#### `pstyle3` — snapshot periodic + footer `pstyle2` (implementat)

**Scop:** aceleași contoare ca **`pstyle2`**, afișate în timpul rulării la interval fix, plus footer static final identic cu **`pstyle2`**.

| Decizie | Regulă |
|---------|--------|
| Interval | **20 s** fix (monotonic în părinte; ex. **`poll`** cu timeout sau timp la fiecare eveniment). |
| Run **< 20 s** | **Fără** linii periodice; **doar** footer **`pstyle2`** înainte de **`Passed:`**. |
| UX bandă | La fiecare snapshot: **`par_progress_finish_line`** (bandă întreruptă), apoi liniile per slot — **independent** de **`-s`**. |
| Ultimul interval vs shutdown | Ultimul tick poate arăta încă **`working`** pe toți; imediat după **`(total/total)`** urmează footer **`pstyle2`** — acceptat. |

**Format snapshot (în timpul rulării)** — după închiderea benzii: **`===`**, apoi linii per slot; contoare = stare curentă (nu finale). Sufix pe fiecare linie (implementat):

| Sufix | Condiție |
|-------|----------|
| nume **suită** (`io`, `str`, …) | slot activ, caz **owned** (`cur_case_steal == 0`), `cur_suite` setat |
| **`-steal-`** | slot activ, caz curent dat prin **furat** (`--pfill` + `cur_case_steal`) |
| **`-end-`** | slot inactiv (`!active`) |
| **`-idle-`** | slot activ dar fără `cur_suite` (rar, între handshake-uri) |

**Cu `--pfill`:**

```text
===
-1/2: 2 suites (20 cases + 0 steal) io
-2/2: 2 suites (37 cases + 2 steal) -steal-
```

**Fără `--pfill`:**

```text
===
-1/2: 2 suites (20 cases) io
-2/2: 2 suites (37 cases) -end-
```
- La **fill**, în practică toți rămân activi până la închiderea globală (protocol **`wait`**). Orice linie **cu fill** (snapshot sau footer **`pstyle2`**) include **mereu** **`+ S steal`**, inclusiv **`+ 0 steal`**.

**La final:** același bloc ca **`pstyle2`** (fără sufix suită), apoi **`Passed:`** / **`Total tests time:`**.

**Nu include:** linii live **`(steal)`** din **`pstyle1`**.

#### `pstyle4` — snapshot periodic **delta** + footer cumulativ (implementat)

La fel ca **`-y3`** pentru timer (**20 s**), **`===`**, întrerupere bandă, sufixe per slot (nume suită / **`-steal-`** / **`-end-`** / **`-idle-`**), run **< 20 s** fără periodic. **Fără** linii live **`(steal)`** (**`pstyle1`**).

| Decizie | Regulă |
|---------|--------|
| **Footer final** | **Mereu cumulativ** — identic cu **`pstyle2`** / final **`pstyle3`** (nu delta). |
| **Snapshot periodic** | **`suites`** = **cumulativ** (ca **`-y3`**). **`cases`** / **`steal`** pe linie = **delta** de la **ultimul** snapshot (sau de la 0 la primul tick). |
| **Delta zero** | **Afișăm** linia: `(+0 cases + 0 steal)` cu fill, `(+0 cases)` fără fill — nu omitem slotul. |
| **Fill + delta** | Formă: `-k/W: N suites (+Δcases + Δsteal) suffix` — **`+ 0 steal`** explicit când Δsteal = 0. |
| **CLI** | **Un singur** **`-yN`**; **nu** combinați **`-y1`…`-y4`**. |

**Exemplu periodic (cu `--pfill`)** — valorile din paranteză sunt doar ultimele 20 s:

```text
===
-1/5: 22 suites (+4 cases + 0 steal) io
-2/5: 12 suites (+31 cases + 2 steal) -steal-
```

**Exemplu footer** — tot cumulativ, ca **`-y2`**:

```text
===
-1/5: 22 suites (366 cases + 0 steal)
```

##### Contorizare (implementare)

- Păstrează **totaluri** per worker (`WorkerSlotStats`).
- Per worker, după fiecare snapshot **`-y4`**: salvează baseline `(cases_owned, cases_steal)`; la următorul tick: `Δ = total − baseline`; după print, baseline := total.
- Print snapshot: flag `delta_mode` vs footer `cumulativ` (același helper ca **`-y3`**, alt format numeric).

#### Relație între niveluri

| Nivel | Timpul rulării | După bandă |
|-------|----------------|------------|
| **0** | bandă (+ `-s` opțional) | — |
| **1** | + linii **`(steal)`** (doar fill) | — |
| **2** | ca **0** (fără steal live) | + rezumat per worker (static, cumulativ) |
| **3** | + snapshot la **20 s** (cumulativ + sufix) | + rezumat cumulativ ca **2** |
| **4** | + snapshot la **20 s** (**delta** cases/steal, **suites** cumulativ + sufix) | + rezumat cumulativ ca **2** |

**`-y1`…`-y4`** — **un singur** nivel per comandă; **eroare** la combinații.

## Protocol copil → părinte (schita)

Evenimente minime:

| Eveniment | Efect părinte |
|-----------|----------------|
| `suite_start(slot, suite)` | Linie `-i/W: suite (start)` |
| `case_start(slot, suite, id, k_in_suite, N_suite, desc)` | Linie worker în mod `-e` |
| `case_done(ok \| fail \| skip, suite, id, …)` | Increment global k; `;`/`.`/`F`/`s`; wrap `(k/total)` |
| `suite_done` | Cu `-s`: finish bandă, apoi `-(end/left N)` sau `-(done) => next (start)`. Fără `-s`: handoff silențios; `(end/left N)` în coadă → după următorul wrap |
| `fail_detail(text)` | Sub progress dacă `-v` |

Format exact (lungime prefixată, JSON, etc.) — la alegere în implementare; copilul nu scrie pe stdout în mod worker.

## Out of scope (acest stage)

- Paralel **pe cazuri** cu pool global plat de la start. Mod **fill** hibrid: **`-pN` + `--pfill`** (sau **`-f`**) — vezi [`stage-run-tests-pfill.md`](./stage-run-tests-pfill.md); **`-P`** rezervat altui feature).
- `-o` în paralel.
- Pre-build obligatoriu `test-cache-warm` în `make test` (opțional manual / CI).
- Reordonare coadă suite după greutate (LPT); coada rămâne ordinea discover (`strcmp` suite) dacă nu se decide altfel la implementare.

## Work packages (implementare)

### WP1 — CLI și dispecer

- Parse `-p2`…`-p16`, validări (o suită, `-p1`, `-p>16`).
- Construiește lista suite distincte; `W = min(N, count)`; spawn + coadă în părinte.

### WP2 — Mod worker copil

- Flag intern (ex. `--worker-fd` / env) fără `-p` recursiv.
- Buclă suită: filtre doar pe suită primită; `flat_case_run_ex` serial.

### WP3 — Lock `test-obj`

- `flock` per cache key în jurul `make` (sau `flat_port_shell_capture` condiționat).

### WP4 — Protocol I/O și output părinte

- Pipe-uri, evenimente, renderer conform secțiunii Output.
- Agregare exit code și footer.

### WP5 — Docs și teste

- `doc_src/TOOLCHAIN.md`, `run_tests -h`.
- Test smoke: 2 suite pipeline mici `-p2`; regresie: fără `-p` identic cu înainte.

## Validare

- `bin/run_tests json io -p2` pe host POSIX; cache cald și rece (lock).
- `make test` echivalent serial fără `-p` — 0 regresii funcționale.
- Erori CLI: o suită, `-p1`, `-p17`, `-p` + `-o`.

## Referințe

- `src/run_tests/main.c`, `case.c`, `discover.c`
- `doc_src/TOOLCHAIN.md` (`run_tests`, cache `test-fb` / `test-obj`)
- `plans/54_NATIVE_TEST_HARNESS_OBJECT_CACHE.md`