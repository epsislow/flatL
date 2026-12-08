# Stage 746 — TLS Runtime Outbound Backpressure E2E

## Goal

Validate the server-side TLS runtime send path when the remote TLS peer stops
reading, and make the `flat_runtime_tcp_send()` acceptance contract unambiguous.

## Acceptance contract correction

For TLS peers, the runtime appends the entire caller fragment to its bounded
plaintext queue before attempting nonblocking TLS encryption. If encryption
then encounters internal ciphertext/output backpressure, the runtime already
owns the plaintext and must return `0`, not `1`. Returning `1` in that case
would tell the caller to retry bytes that were accepted and could duplicate
application data.

The API contract is now:

- `0`: the complete fragment was accepted by the runtime;
- `1`: no bytes from this call were accepted; retrying the same fragment is safe;
- `-1`: invalid peer or fatal error.

Internal encryption and ciphertext queue progress remains the runtime's
responsibility after acceptance.

## Real-socket test

`test/cases/tls/016_runtime_outbound_backpressure_e2e/` uses a real
`FlatRuntimeTcp` TLS listener and an independent OpenSSL client. The client
intentionally does not read while the server queues an 8 MiB deterministic
payload. The test requires an observed `1` backpressure result, starts the
client reader, retries only the rejected fragment, and verifies the exact
payload length and FNV-1a checksum.

Run:

```sh
bin/run_tests 'tls[16]'
```

## Validation performed

- `bin/run_tests 'tls[16]'` — pass;
- `bin/run_tests 'tls[14-16]'` — 3/3 pass;
- `bin/run_tests 'flvm[108,213]'` — 2/2 pass;
- repeated `tls[16]` harness runs — pass;
- `make flvm tls=1 -j2` — pass;
- `flat_runtime_tcp.c` compiles with `-Wall -Wextra -Werror` with TLS enabled
  and disabled;
- the new test source compiles with `-Wall -Wextra -Werror`.

The full FlatL suite was not run. This test validates outbound backpressure
through real sockets; it does not claim to cover every cancellation race or
client-side `tls.connect()` behavior.
