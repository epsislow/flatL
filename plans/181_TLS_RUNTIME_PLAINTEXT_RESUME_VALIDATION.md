# TLS Runtime Plaintext Resume Validation

Stage 741 validates the scheduler-driven receive resume behavior introduced in
`flat_runtime_tcp.c`.

The runtime now resumes the TLS stream's nonblocking record pump after the
previously blocked plaintext fragment has been accepted by the event broker.
This prevents additional plaintext already buffered in the TLS stream from
remaining stranded while the socket waits for another READ event.

Validation performed:

- All 13 existing TLS Makefile targets passed.
- `make flvm -j2` passed.
- `src/common/flat_runtime_tcp.c` compiled with `-Wall -Wextra -Werror` in both
  TLS-enabled and TLS-disabled configurations (with the POSIX feature macro
  required by this source on the Linux build host).

No full FlatL test suite or real FlatRuntimeTcp + external TLS-client end-to-end
backpressure test was run in this stage.
