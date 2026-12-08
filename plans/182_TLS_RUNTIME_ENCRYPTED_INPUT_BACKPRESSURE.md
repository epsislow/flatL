# Stage 742 — TLS Runtime Encrypted-Input Backpressure

## Problem

`flat_tls_stream_feed()` has an all-or-nothing contract: `0` accepts the entire
ciphertext fragment, `1` means the bounded encrypted-input budget is full, and
negative values are fatal. The runtime previously treated `1` like an I/O
failure, closing a peer and discarding a valid TCP read chunk.

## Implementation

- Add one peer-owned pending ciphertext fragment, bounded to `TCP_READ_CHUNK`.
- If feed returns `1`, copy and retain that exact fragment and suppress further
  socket READ readiness.
- Pump the TLS stream before retrying the retained fragment.
- Release the retained buffer only after feed accepts the complete fragment.
- Apply the same behavior in server handshake and application-record paths.
- Retry retained input after scheduler receive-event consumption, together
  with the existing plaintext resume path.
- Restore READ readiness only after the pending ciphertext fragment is fully
  accepted; never read a second fragment over a pending one.
- Free pending ciphertext with the peer on close/cancellation.

## Invariants

1. A TCP chunk is either accepted in full by `flat_tls_stream_feed()` or held
   unchanged by the peer.
2. No later socket read occurs while a retained ciphertext chunk is pending.
3. Retrying a chunk never advances or mutates its bytes.
4. Plaintext publication remains the only receive path visible to FlatL.
5. TCP peers without TLS policy retain their existing code path.

## Validation

- Run all existing TLS targets (13 targets) as regression coverage.
- Compile `flat_runtime_tcp.c` with TLS enabled and disabled using
  `-Wall -Wextra -Werror` and `_GNU_SOURCE`.
- Build `flvm` with the project Makefile.
- A dedicated real-socket runtime stress test that forces the TLS encrypted
  input budget to fill is still required; this stage does not claim that test.
