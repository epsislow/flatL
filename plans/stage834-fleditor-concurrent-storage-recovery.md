# Stage834 — FLEditor concurrent Storage Recovery mutations

## Scop

Verifică faptul că operațiile Storage Recovery care se suprapun nu pot revendica, restaura sau elimina de două ori același payload IndexedDB. Nu schimbă API-ul public și nu modifică semantica de stocare.

## Contract verificat

- Două restaurări simultane ale aceluiași `storageId`, către destinații diferite: exact una reușește; cealaltă observă că payload-ul nu mai este orphan.
- Restaurare urmată concurent de ștergere: câștigă prima tranzacție readwrite; starea finală este fie metadata + payload restaurat, fie nici metadata, nici payload.
- Ștergere urmată concurent de restaurare: dacă ștergerea câștigă, restaurarea nu poate recrea metadata fără payload.
- Două ștergeri simultane: exact una reușește, iar cealaltă primește „Orphan payload not found”.

## Implementare

- Extinde `test/fleditor/storage_registry_smoke.mjs` cu un model de tranzacții IndexedDB care serializează tranzacțiile `readwrite` suprapuse printr-o coadă de activare.
- Adaugă scenarii concurente pentru restore/restore, restore/delete în ambele ordini și delete/delete.
- Verifică invariantul de consistență dintre metadata și payload după fiecare cursă.

## Limite de validare

Testul folosește fake IndexedDB-ul proiectului, îmbunătățit pentru a modela serializarea tranzacțiilor `readwrite`. Nu reprezintă un test de browser cu IndexedDB nativ și nu pretinde să valideze implementări specifice de browser. Codul runtime nu a fost modificat în această etapă; contractul testat se bazează pe tranzacțiile IndexedDB `readwrite` care se suprapun asupra acelorași object stores.

## Teste

- `node --check test/fleditor/storage_registry_smoke.mjs`
- `node test/fleditor/storage_registry_smoke.mjs`
- `node test/fleditor/storage_aware_project_model.mjs`
- `node test/fleditor/storage_explorer_integration_smoke.mjs`
- `node test/fleditor/project_archive_smoke.mjs`
- `node test/fleditor/storage_project_migration.mjs`
- `node test/fleditor/project_smoke.mjs`
- `node test/fleditor/hex_project_smoke.mjs`
