# FB7-v26 – FOR loop integration

Base: complete validated `flatL-FB7-v25.zip`.

This stage wires the already-existing `FGIR_FOR` / `FB7_OP_FOR` representation
through the FB7 compiler and loader into the legacy `OP_FOR` instruction. It
retains the existing FLVM `setup_for()` implementation and runtime semantics.

Changes:
- FB7 compiler emits `FB7_OP_FOR` with the loop-body block operand and original
  `for(...)` source line constant.
- FB7 loader validates the FOR operands and UTF-8 line constant, calculates the
  legacy payload size, resolves the block offset, and adapts the opcode to
  `OP_FOR`.
- Legacy bytecode offset accounting includes FOR payloads.
- Adds `test/fb7/for_smoke.sh` and `make test-fb7-for-minimal` with FB7/FB6 parity
  for literal limits, variable limits, and zero iterations.

No new loop runtime or changed FOR semantics are introduced.
