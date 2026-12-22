# FGD37 — decizia arhitecturală pentru FGIR și FB vNext

**Status:** decizie arhitecturală aprobată; documentație/plan, fără modificări executabile.  
**Bază:** arhiva FlatL furnizată la 2026-12-22.  
**Scop:** închiderea fork-ului A/B pentru reprezentarea FGIR și stabilirea limitelor dintre compilator, formatul `.fb` și runtime-ul `flvm`.

## Decizia principală

Se alege **direcția B: FGIR cu cataloage și operanzi structurați**, nu câmpuri dedicate per opcode.

Principiul de separare este:

- **Parser/FGIR:** păstrează structura instrucțiunilor și referințele compacte la operanzi.
- **`.fb` vNext:** codifică programul, constantele, referințele și definițiile statice necesare execuției.
- **`flvm`:** rămâne autoritatea pentru semantica valorilor și toate operațiile dinamice: construire, validare, ownership, COW, reference counting și shape metadata.

FB trebuie să ajute runtime-ul, nu să reproducă în formatul binar subsisteme de semantică deja implementate în FlatL.

## 1. FGIR: cataloage și operanzi structurați

FGIR va avea o reprezentare compactă comună, cu:

- `op2` / familia instrucțiunii;
- operanzi tipizați generic (`SLOT`, `POOL`, `NATIVE`, `DEF`, `LABEL` și alte categorii necesare);
- indici stabili în cataloagele unității sursă;
- metadata semantică existentă pentru linking și lowering, acolo unde este necesară.

Nu adăugăm câmpuri `char[]` separate pentru fiecare opcode. Nu folosim `FgirInstr.text` ca intrare obligatorie în compile pentru instrucțiunile dense. Textul poate rămâne temporar pentru diagnostic/dump, dar nu este sursa de adevăr a compile path-ului structural.

Cataloagele trebuie să aibă scope explicit per unitate de compilare (`.fl` / `.fmod`). Linkerul nu trebuie să presupună că indexul `s0`, `p0` sau `d0` din două unități înseamnă aceeași entitate. Rezolvarea și relocarea referințelor între unități se fac prin mecanisme explicite.

## 2. Modelul valorilor: ID-uri imuabile și legături de nume

Modelul de bytecode urmărit este bazat pe valori identificate prin ID-uri, nu pe sloturi care suprascriu valoarea anterioară.

- O instrucțiune care produce o valoare nouă alocă un `VALUE_ID`.
- Numele FlatL (`i`, `a`, `result` etc.) are o legătură curentă către un `VALUE_ID`.
- Reasignarea mută legătura numelui la noua valoare; nu modifică valoarea veche în loc.
- O valoare veche poate fi eliberată când nu mai există referințe către ea, conform regulilor runtime.
- Aliasurile și referințele partajate trebuie să păstreze semantica actuală de ownership/reference counting/COW.

Exemplu conceptual:

```text
i = 0
math.calc('i+1') -> i
math.calc('i+1') -> i

VALUE_CONST       v0, k0
BIND_NAME         name_i, v0
CALL_NATIVE       v1, math.calc, expr(i)
BIND_NAME         name_i, v1
CALL_NATIVE       v2, math.calc, expr(i)
BIND_NAME         name_i, v2
```

`v0`, `v1` și `v2` sunt identități distincte. `BIND_NAME` actualizează legătura curentă; nu suprascrie valoarea identificată de slotul vechi.

Acesta este modelul țintă pentru FB vNext. Nu se afirmă că FB v6 sau structurile sale actuale de variabile funcționează deja astfel.

## 3. Constant pool: tipuri numerice exacte, nu semantică numerică duplicată

KPOOL va păstra reprezentarea exactă a constantelor, inclusiv subtipul numeric FlatL:

- `sX` — integer semnat;
- `uX` — integer unsigned;
- `f32`;
- `f64`;
- celelalte categorii de constante FlatL necesare, inclusiv text și valorile speciale `o`, `b`, `l`, conform inventarului real al limbajului.

Nu convertim toate numerele la `double`. Codificarea trebuie să păstreze biții/valoarea și tipul sursă astfel încât `sX` și `uX` să nu fie confundate.

Regulile de conversie și comparație rămân în implementarea numerică centrală folosită de `flvm`:

- conversiile numerice sunt acceptate numai când valoarea este păstrată exact;
- conversiile care pierd precizie sau domeniul produc eroarea FlatL corespunzătoare;
- comparațiile între signed/unsigned și floating-point nu trebuie să treacă printr-un `double` intermediar dacă acesta pierde exactitatea.

KPOOL codifică datele; nu implementează regulile de conversie.

## 4. Scheme: catalog complet de contracte recursive în FB

Definițiile `<schema>` trebuie să existe în imaginea `.fb` atunci când programul le folosește. Runtime-ul trebuie să le poată rezolva după nume sau printr-un ID intern, inclusiv când un contract este referit din altă schemă.

Secțiunea conceptuală `SCHEMAS` păstrează **definițiile complete**, nu doar numele schemelor sau un hash. Ea trebuie să poată reprezenta recursiv toate formele acceptate de FlatL, inclusiv:

- câmpuri scalare cu tipurile exacte FlatL;
- câmpuri de tip obiect care referă altă schemă;
- liste de scalari;
- liste de obiecte;
- liste imbricate și combinații ale acestora;
- matrici/vectori atunci când sunt exprimați prin contractele de tip FlatL;
- constrângerile și opțiunile suplimentare ale gramaticii reale `<schema>`.

Exemplu schematic, ilustrativ:

```text
SCHEMAS
  schema_0:
    name = "product"
    fields:
      id      : U64
      name    : T64
      price   : F64
      stock   : OBJECT(schema_1)

  schema_1:
    name = "stock"
    fields:
      location : T32
      quantity : U16
      history  : LIST(F64)

  schema_2:
    name = "warehouse"
    fields:
      products  : LIST(OBJECT(schema_0))
      matrix    : LIST(LIST(F64))
      locations : LIST(OBJECT(schema_3))

  schema_3:
    name = "location"
    fields:
      code        : T16
      coordinates : LIST(F64)
```

Acest exemplu nu fixează încă sintaxa binară sau toate tipurile descriptorilor. Inventarul final trebuie derivat din parserul `<schema>`, implementarea validatorului și testele `test/cases/types/`.

### Separarea contractului de valoarea efectivă

- Definiția schemei și descriptorii săi sunt **statici** și se păstrează în `.fb`.
- Obiectele și listele construite conform schemei sunt **valori dinamice** create de `flvm`.
- Referințele între scheme sunt metadata de contract, nu copii ale obiectelor.
- Modificările ulterioare ale obiectelor/listelor sunt validate de runtime conform contractului.
- Nu serializăm în schemă dimensiunile efective ale unei liste sau matrici, decât dacă limbajul declară explicit o astfel de constrângere.

## 5. Liste, vectori și matrici: responsabilitatea runtime-ului

FB nu va introduce tipuri runtime paralele precum `VECTOR`, `MATRIX` sau `RECT_MATRIX` doar pentru a reproduce shape metadata existentă.

FB codifică instrucțiunile, constantele și contractele necesare. `flvm`:

- construiește listele și listele imbricate;
- validează elementele și contractele;
- determină/actualizează rectangularitatea, rangul și dimensiunile efective;
- gestionează metadata shape atașată valorilor listă;
- păstrează comportamentul la operațiile de listă și la copy-on-write.

`LIST(LIST(F64))` descrie structura contractului, dar nu implică automat că fiecare valoare este rectangulară. Shape-ul efectiv este stabilit de runtime, conform semanticii FlatL existente.

## 6. Obiective de format FB vNext

Secțiunile de mai jos sunt nume conceptuale; layout-ul binar, tag-urile și ordinea exactă se stabilesc în etapa de specificație:

```text
HEADER
SECTION_DIRECTORY

KPOOL       # constante tipizate, inclusiv numerice exacte
SCHEMAS     # definiții complete și referințe recursive
NATV        # identificatori/referințe native
FUNC        # metadata funcții necesară rezolvării
BLKS        # blocuri și limite
CODE        # instrucțiuni cu VALUE_ID / operand IDs
DBUG        # opțional: nume sursă, nume sloturi și informații de debug
```

Niciun nume de secțiune sau opcode din această schiță nu este încă un contract binar final.

## 7. Non-obiective și limite explicite

FB vNext **nu**:

- implementează validarea schemelor;
- construiește obiecte/liste la încărcarea imaginii doar pentru că schema există;
- calculează sau stochează shape metadata pentru valorile dinamice;
- introduce un sistem nou de conversii/comparații numerice;
- mută COW, reference counting sau garbage collection în compilator;
- presupune că orice expresie dinamică poate fi evaluată la compile time.

`flvm` rămâne runtime-ul care construiește valorile și aplică semantica limbajului.

## 8. Pipeline și compatibilitate

Tranziția este graduală:

```text
FlatL source
  -> parser / FGIR structural cu cataloage
  -> emitter FB vNext
  -> loader FB vNext
  -> flvm: construirea valorilor și semantica runtime
```

- FB v6/T0 rămâne funcțional în timpul dezvoltării.
- FB vNext se introduce în paralel; nu se înlocuiește loaderul v6 înainte ca testele de echivalență să fie verzi.
- Programele compilate în v6 și vNext trebuie să păstreze aceeași semantică observabilă.
- Nu se schimbă `noSync`, durability LMDB sau comportamentul `dblm.set()` ca efect colateral al acestui proiect.

## 9. Etape propuse după FGD37

| Etapă | Obiectiv |
|---|---|
| **FGD38** | Model FGIR structural B: catalog per unitate, operand generic, scope și ownership clar |
| **FGD39** | Migrări incrementale pentru `as`, `na`, `gu`; T0 identic și regresii dense |
| **FGD40** | Funcții, overload/tag resolution, native IDs și relocări între unități |
| **FGD41** | Inventar complet `<schema>` și specificația descriptorilor recursivi pe baza codului/testelor |
| **FGD42** | Specificația binară FB vNext: KPOOL, SCHEMAS, CODE, secțiuni și versiune |
| **FGD43** | Emitter și loader vNext în paralel cu v6 |
| **FGD44** | VALUE_ID, name bindings și lifetime în `flvm` |
| **FGD45** | Lowering/execuție expresii și instrucțiuni fără re-parse de string pe hot path |
| **FGD46** | Teste de echivalență v6/vNext, round-trip, erori și portabilitate |
| **FGD47** | Benchmark-uri (3 runde măsurate) și optimizări doar după corectitudine |

Ordinea poate fi ajustată după auditul codului, dar schema completă trebuie inventariată înainte de a fixa descriptorii binari.

## Decizii închise

- [x] Direcția **B**: cataloage + operanzi generici, nu câmpuri per opcode.
- [x] Valorile din bytecode au identități imuabile (`VALUE_ID`); numele au legături curente actualizabile.
- [x] KPOOL păstrează subtipurile numerice exacte; nu convertește totul la `double`.
- [x] Regulile de conversie și comparație rămân centralizate în runtime.
- [x] Definițiile `<schema>` sunt păstrate complet în FB vNext și pot referi recursiv alte scheme.
- [x] Schemele descriu contracte statice; valorile obiect/listă și shape-ul lor efectiv sunt dinamice în `flvm`.
- [x] FB nu dublează validarea schemelor, COW, reference counting, garbage collection sau shape metadata.
- [x] FB v6 rămâne suportat în paralel până la validarea vNext.


## FGD38 — Structural FGIR Model B scaffold

FGD38 introduces the in-memory types for Model B without migrating any dense
parser or changing the FB v6 emitter:

- `FgirDenseUnit` owns one source-unit catalog (`pool`, `slots`, `natives`,
  `defs`); catalog tables own their strings and grow dynamically.
- `FgirInstr` has a generic `dense_op` plus a bounded array of tagged
  `{kind,index}` operands. The tags identify the catalog table; the index is
  interpreted only in the owning block's `dense_unit_index` scope.
- `FgirProgram` owns the dense-unit array; `flat_fgir_free()` releases nested
  tables, and block cloning preserves the unit index.
- The main source unit uses dense-unit index 0. Module-unit mapping and copying
  catalog entries from the parser's temporary `FlatFbDenseCatalog` are deferred
  to FGD39/FGD40; no parser currently emits these operands.

This is a data-model scaffold only. Existing `text` parsing/compilation, T0
output, FB v6, runtime value construction, schema validation, and VM semantics
remain unchanged.
