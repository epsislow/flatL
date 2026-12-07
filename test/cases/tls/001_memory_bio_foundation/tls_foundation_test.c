#include "flat_tls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int pump(FlatTlsConnection *from, FlatTlsConnection *to) {
    unsigned char buffer[16384];
    size_t n = 0;
    CHECK(flat_tls_drain_ciphertext(from, buffer, sizeof buffer, &n) == 0);
    if (n) CHECK(flat_tls_feed_ciphertext(to, buffer, n) == 0);
    return (int)n;
}

int main(int argc, char **argv) {
    FlatTlsContext *client_ctx, *server_ctx;
    FlatTlsConnection *client, *server;
    FlatTlsResult cr = FLAT_TLS_WANT_IO, sr = FLAT_TLS_WANT_IO;
    int i;
    size_t n = 0;
    char received[128];
    const char message[] = "FlatL TLS memory BIO foundation";
    if (argc != 3) { fprintf(stderr, "usage: %s CERT KEY\n", argv[0]); return 2; }
    client_ctx = flat_tls_client_context_create(1, argv[1]);
    server_ctx = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    CHECK(client_ctx && server_ctx);
    client = flat_tls_connection_create(client_ctx, FLAT_TLS_CLIENT, "localhost");
    server = flat_tls_connection_create(server_ctx, FLAT_TLS_SERVER, NULL);
    CHECK(client && server);

    for (i = 0; i < 100 && (cr != FLAT_TLS_DONE || sr != FLAT_TLS_DONE); ++i) {
        if (cr != FLAT_TLS_DONE) cr = flat_tls_handshake(client);
        CHECK(cr != FLAT_TLS_ERROR);
        (void)pump(client, server);
        if (sr != FLAT_TLS_DONE) sr = flat_tls_handshake(server);
        CHECK(sr != FLAT_TLS_ERROR);
        (void)pump(server, client);
    }
    CHECK(cr == FLAT_TLS_DONE && sr == FLAT_TLS_DONE);
    CHECK(flat_tls_connection_state(client) == FLAT_TLS_STATE_OPEN);
    CHECK(flat_tls_connection_state(server) == FLAT_TLS_STATE_OPEN);
    CHECK(flat_tls_connection_version(client) != NULL);
    CHECK(flat_tls_connection_cipher(client) != NULL);

    CHECK(flat_tls_write_plaintext(client, message, sizeof message - 1, &n) == FLAT_TLS_DONE);
    CHECK(n == sizeof message - 1);
    CHECK(pump(client, server) > 0);
    CHECK(flat_tls_read_plaintext(server, received, sizeof received, &n) == FLAT_TLS_DONE);
    CHECK(n == sizeof message - 1);
    CHECK(memcmp(received, message, n) == 0);

    flat_tls_connection_destroy(client);
    flat_tls_connection_destroy(server);
    flat_tls_context_destroy(client_ctx);
    flat_tls_context_destroy(server_ctx);
    puts("TLS foundation memory-BIO handshake and plaintext roundtrip: PASS");
    return 0;
}
