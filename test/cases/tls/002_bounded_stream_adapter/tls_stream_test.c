#include "flat_tls_stream.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
static int transfer(FlatTlsStream *from, FlatTlsStream *to, size_t fragment) {
    unsigned char bytes[257]; size_t n = 0;
    do { size_t cap = fragment < sizeof bytes ? fragment : sizeof bytes;
        if (flat_tls_stream_drain(from, bytes, cap, &n) != 0) return -1;
        if (n && flat_tls_stream_feed(to, bytes, n) != 0) return -1;
    } while (n);
    return 0;
}
int main(int argc, char **argv) {
    FlatTlsContext *cc, *sc; FlatTlsStream *client, *server;
    FlatTlsResult cr = FLAT_TLS_WANT_IO, sr = FLAT_TLS_WANT_IO;
    unsigned char received[128]; const char message[] = "FlatL TLS stream adapter";
    size_t written = 0, read_bytes = 0; unsigned i;
    CHECK(argc == 3);
    cc = flat_tls_client_context_create(1, argv[1]);
    sc = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    CHECK(cc && sc);
    client = flat_tls_stream_create(cc, FLAT_TLS_CLIENT, "localhost", 32768, 32768);
    server = flat_tls_stream_create(sc, FLAT_TLS_SERVER, NULL, 32768, 32768);
    CHECK(client && server);
    for (i = 0; i < 1000 &&
         (flat_tls_stream_state(client) != FLAT_TLS_STATE_OPEN ||
          flat_tls_stream_state(server) != FLAT_TLS_STATE_OPEN); ++i) {
        cr = flat_tls_stream_pump(client); sr = flat_tls_stream_pump(server);
        CHECK(cr != FLAT_TLS_ERROR && sr != FLAT_TLS_ERROR);
        CHECK(transfer(client, server, 7) == 0);
        CHECK(transfer(server, client, 11) == 0);
    }
    CHECK(flat_tls_stream_state(client) == FLAT_TLS_STATE_OPEN);
    CHECK(flat_tls_stream_state(server) == FLAT_TLS_STATE_OPEN);
    CHECK(flat_tls_stream_write(client, message, sizeof message, &written) == FLAT_TLS_DONE);
    CHECK(written == sizeof message);
    CHECK(transfer(client, server, 13) == 0);
    CHECK(flat_tls_stream_pump(server) == FLAT_TLS_DONE);
    CHECK(flat_tls_stream_read(server, received, sizeof received, &read_bytes) == 0);
    CHECK(read_bytes == sizeof message && memcmp(received, message, sizeof message) == 0);
    flat_tls_stream_destroy(client); flat_tls_stream_destroy(server);
    flat_tls_context_destroy(cc); flat_tls_context_destroy(sc);
    puts("TLS bounded stream adapter fragmented handshake and plaintext roundtrip: PASS");
    return 0;
}
