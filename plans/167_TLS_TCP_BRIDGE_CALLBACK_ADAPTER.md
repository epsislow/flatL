# TLS TCP bridge callback adapter

Stage 718 adds `FlatTlsTcpBridge`, a callback-based boundary between the bounded
TLS stream and a runtime TCP event/queue owner. The bridge never owns sockets,
threads, or the FlatRuntime lock. Ciphertext is handed to the transport enqueue
callback; decrypted plaintext is handed to the runtime receive/event callback.
Both callbacks support bounded backpressure (`1`) and fatal errors (`-1`).

This is an integration seam, not yet a `FlatRuntimeTcp` attachment or public FlatL
`tls.client` / `tls.server` API. Listener handshake gating, outbound TLS setup,
peer lifetime/refcounts, and runtime-level backpressure tests remain follow-up work.
