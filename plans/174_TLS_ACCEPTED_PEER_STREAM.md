# TLS accepted-peer stream creation

Stage 726 adds `flat_runtime_tls_peer_stream_create()`. It obtains an independent
clone of the immutable TLS policy captured by `FlatRuntimeTcp` for an accepted
peer, creates a server-role `FlatTlsStream`, and releases the temporary policy
handle. The returned stream is caller-owned and begins in `FLAT_TLS_STATE_HANDSHAKE`.

This deliberately does not yet attach the stream to `TcpPeer`, change TCP read
or write processing, publish plaintext, or implement a FlatL native function.
It is the narrow adapter boundary needed by the later connection-handle/native
work. Raw TCP peers and invalid peer lookups return NULL.

The stream's OpenSSL connection retains its SSL context independently, so the
policy snapshot can be released immediately after stream creation.
