#include "flat_tls_stream.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int transfer(FlatTlsStream *from, FlatTlsStream *to, size_t fragment) {
    unsigned char bytes[257];
    size_t n = 0;
    do {
        size_t cap = fragment < sizeof bytes ? fragment : sizeof bytes;
        if (flat_tls_stream_drain(from, bytes, cap, &n) != 0) return -1;
        if (n && flat_tls_stream_feed(to, bytes, n) != 0) return -1;
    } while (n);
    return 0;
}

static int roundtrip(FlatTlsStream *from, FlatTlsStream *to,
                     const char *message, size_t fragment) {
    unsigned char received[256];
    size_t written = 0, read_bytes = 0;
    FlatTlsResult result;
    result = flat_tls_stream_write(from, message, strlen(message), &written);
    if (result != FLAT_TLS_DONE || written != strlen(message)) return -1;
    if (flat_tls_stream_pending_ciphertext(from) == 0) return -1;
    if (transfer(from, to, fragment) != 0) return -1;
    result = flat_tls_stream_pump(to);
    if (result == FLAT_TLS_ERROR) return -1;
    if (flat_tls_stream_pending_plaintext(to) != strlen(message)) return -1;
    if (flat_tls_stream_read(to, received, sizeof received, &read_bytes) != 0) return -1;
    if (read_bytes != strlen(message) || memcmp(received, message, read_bytes) != 0) return -1;
    return flat_tls_stream_pending_plaintext(to) == 0 ? 0 : -1;
}

int main(int argc, char **argv) {
    FlatTlsContext *client_context, *server_context;
    FlatTlsStream *client, *server;
    unsigned i;
    CHECK(argc == 3);
    client_context = flat_tls_client_context_create(1, argv[1]);
    server_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    CHECK(client_context && server_context);
    client = flat_tls_client_stream_create(client_context, "localhost", 32768, 32768);
    server = flat_tls_stream_create(server_context, FLAT_TLS_SERVER, NULL, 32768, 32768);
    CHECK(client && server);

    for (i = 0; i < 1000 &&
         (flat_tls_stream_state(client) != FLAT_TLS_STATE_OPEN ||
          flat_tls_stream_state(server) != FLAT_TLS_STATE_OPEN); ++i) {
        CHECK(flat_tls_stream_pump(client) != FLAT_TLS_ERROR);
        CHECK(flat_tls_stream_pump(server) != FLAT_TLS_ERROR);
        CHECK(transfer(client, server, 17) == 0);
        CHECK(transfer(server, client, 23) == 0);
    }
    CHECK(flat_tls_stream_state(client) == FLAT_TLS_STATE_OPEN);
    CHECK(flat_tls_stream_state(server) == FLAT_TLS_STATE_OPEN);
    CHECK(roundtrip(client, server, "client-to-server plaintext", 19) == 0);
    CHECK(roundtrip(server, client, "server-to-client plaintext", 29) == 0);

    flat_tls_stream_destroy(client);
    flat_tls_stream_destroy(server);

    /* A trusted certificate for localhost must not authenticate another name. */
    client = flat_tls_client_stream_create(client_context, "wrong-host.invalid", 32768, 32768);
    server = flat_tls_stream_create(server_context, FLAT_TLS_SERVER, NULL, 32768, 32768);
    CHECK(client && server);
    for (i = 0; i < 1000 && flat_tls_stream_state(client) != FLAT_TLS_STATE_FAILED; ++i) {
        CHECK(flat_tls_stream_pump(client) != FLAT_TLS_ERROR ||
              flat_tls_stream_state(client) == FLAT_TLS_STATE_FAILED);
        CHECK(transfer(client, server, 31) == 0);
        (void)flat_tls_stream_pump(server);
        CHECK(transfer(server, client, 37) == 0);
        (void)flat_tls_stream_pump(client);
    }
    CHECK(flat_tls_stream_state(client) == FLAT_TLS_STATE_FAILED);

    flat_tls_stream_destroy(client);
    flat_tls_stream_destroy(server);
    flat_tls_context_destroy(client_context);
    flat_tls_context_destroy(server_context);
    puts("TLS application records: bidirectional records, SNI hostname verification and mismatch rejection PASS");
    return 0;
}
