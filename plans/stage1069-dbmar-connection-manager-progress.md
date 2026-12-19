# Stage1069 – DBMAR Native Connection Manager Progress

## Increment 5 – Collection and row helpers

Added manager-owned, mutex-protected wrappers for the remaining result helpers:

- `flat_dbmar_manager_column_names()`
- `flat_dbmar_manager_row()`
- `flat_dbmar_manager_row_obj()`

Each wrapper validates the external generation-safe statement ID while holding the manager mutex, delegates to the existing runtime helper using the internal statement ID, and releases the mutex only after the helper completes. This is important for `row()` and `row_obj()`, because they fetch and materialize the current result row as one stateful operation.

The public DBMAR module API and runtime implementation are unchanged. The manager remains a separate native boundary intended for the upcoming bridge; callers must not access `manager.runtime` directly while it is active.

## Validation for increment 5

- C11 syntax check with `FLAT_WITH_DBMAR=1`, bundled Connector/C headers, and `-Wall -Wextra -Werror` for `flat_dbmar_runtime.c` and `flat_dbmar_manager.c`: passed.
- Full native build and DBMAR integration tests: not run in this increment.
- Concurrency behavior remains serialized by the manager-wide mutex; per-connection parallelism is intentionally deferred.

## Remaining Stage1069 work

- Add executable tests for two managers, multiple connections/statements, stale IDs, and close/finalize lifecycle.
- Validate manager operations against a live MariaDB/MySQL server.
- Revisit shutdown contract: manager destruction must only occur after callers have stopped entering manager APIs. The internal mutex cannot make destruction safe against new calls after the object lifetime ends.

## Revizia 6 — lifecycle și concurență de bază

- Adăugat `test/dbmar/manager_lifecycle.c`, un test C pentru inițializarea a două
  instanțe de manager, respingerea handle-urilor invalide și apeluri concurente
  `close()` cu ID-uri invalide pe ambele instanțe.
- Testul nu necesită server MariaDB, dar trebuie legat cu obiectele DBMAR normale
  și Connector/C deoarece verifică API-ul managerului real.
- Testul nu validează încă `close()` în timp ce un query valid este activ; pentru
  aceasta este necesară o conexiune reală și un test de integrare cu MariaDB.
- `flat_dbmar_manager_destroy()` trebuie apelat numai după oprirea și join-ul
  tuturor thread-urilor care folosesc managerul. Distrugerea concurentă cu API
  calls nu este suportată în acest increment.
- Mutex-ul unic continuă să serializeze toate operațiile managerului, inclusiv
  între conexiuni diferite. Aceasta este intenționat conservatoare.


### Revizia 7 — test executabil separat

- A fost adăugată ținta `make test-dbmar-manager-lifecycle` pentru testul C11 existent.
- Ținta compilează și linkează implementările reale `flat_dbmar_manager.c` și `flat_dbmar_runtime.c`, apoi execută testul.
- Testul nu necesită server MariaDB; verifică două instanțe de manager, apeluri cu handle-uri invalide și apeluri concurente din thread-uri.
- Acesta este un smoke test pentru lifecycle/sincronizare, nu o validare completă a operațiilor pe conexiuni reale.

### Revizia 8 — ID-uri izolate între instanțe și test live

- ID-urile externe de conexiune și statement includ acum un token unic al
  instanței managerului, pe lângă slot și generație. Un ID emis de un manager
  diferit este respins chiar dacă ambele instanțe au alocat același slot.
- Tokenurile sunt alocate atomic în proces; câmpul token are 24 de biți, iar
  generația slotului 32 de biți. Generațiile nu se reutilizează prin overflow:
  slotul este retras la epuizare.
- Adăugat `test/dbmar/manager_live.c` și ținta
  `make test-dbmar-manager-live`, care verifică două conexiuni persistente,
  variabile de sesiune independente, prepared statements, izolare între
  manageri și invalidarea ID-urilor după finalize/close.
- Testul live cere `FLAT_DBMAR_DSN` și un server de test activ; nu a fost rulat
  în mediul de construire al acestei revizii. Nu pretindem validare live până
  când este executat în Termux/WSL.
- Testul lifecycle existent și compilarea strictă C11 pentru ambele teste au
  fost verificate local cu Connector/C.
