# FB7-v25 — Schema (SCHM) section integration

Base: flatL-FB7-v24.zip.

Changes:
- FB7 compiler emits the existing SCHM catalog as an optional container section.
- FB7 loader parses SCHM and populates FlatBytecode.schemas before VM execution.
- FB7 container section count includes every emitted metadata section, including NATV and SCHM.
- SCHM corruption test helpers understand both legacy FB and FB7 containers.

Scope deliberately excludes unsupported legacy `for(...)` loop compilation (types#53); that test's program cannot reach schema runtime because FB7 currently rejects its loop instruction.
