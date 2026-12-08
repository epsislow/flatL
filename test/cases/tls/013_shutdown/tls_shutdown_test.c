#include "flat_tls_stream.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int transfer(FlatTlsStream *from, FlatTlsStream *to) {
    unsigned char bytes[257];
    size_t n = 0;
    do {
        if (flat_tls_stream_drain(from, bytes, sizeof bytes, &n) != 0) return -1;
        if (n && flat_tls_stream_feed(to, bytes, n) != 0) return -1;
    } while (n);
    return 0;
}

static int handshake(FlatTlsStream *client, FlatTlsStream *server) {
    unsigned i;
    for (i = 0; i < 1000; ++i) {
        FlatTlsResult cr = flat_tls_stream_pump(client);
        FlatTlsResult sr = flat_tls_stream_pump(server);
        if (cr == FLAT_TLS_ERROR || sr == FLAT_TLS_ERROR) return -1;
        if (transfer(client, server) != 0 || transfer(server, client) != 0) return -1;
        if (flat_tls_stream_state(client) == FLAT_TLS_STATE_OPEN &&
            flat_tls_stream_state(server) == FLAT_TLS_STATE_OPEN) return 0;
    }
    return -1;
}

int main(int argc, char **argv) {
    FlatTlsContext *cc, *sc;
    FlatTlsStream *client, *server, *abrupt_client, *abrupt_server;
    FlatTlsResult result;
    unsigned char reply[32];
    size_t written = 0, read_bytes = 0;
    CHECK(argc == 3);
    cc = flat_tls_client_context_create(1, argv[1]);
    sc = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    CHECK(cc && sc);
    client = flat_tls_stream_create(cc, FLAT_TLS_CLIENT, "localhost", 32768, 32768);
    server = flat_tls_stream_create(sc, FLAT_TLS_SERVER, NULL, 32768, 32768);
    CHECK(client && server);
    CHECK(handshake(client, server) == 0);

    result = flat_tls_stream_shutdown(client);
    CHECK(result == FLAT_TLS_WANT_IO || result == FLAT_TLS_DONE);
    CHECK(flat_tls_stream_state(client) == FLAT_TLS_STATE_CLOSING ||
          flat_tls_stream_state(client) == FLAT_TLS_STATE_CLOSED);
    CHECK(transfer(client, server) == 0);
    result = flat_tls_stream_pump(server);
    CHECK(result != FLAT_TLS_ERROR);
    CHECK(flat_tls_stream_state(server) == FLAT_TLS_STATE_CLOSING);
    /* Receiving the peer close_notify closes only its write half: the server
     * may still send its already-queued response before replying with notify. */
    result = flat_tls_stream_write(server, "reply", 5, &written);
    CHECK(result == FLAT_TLS_DONE && written == 5);
    CHECK(transfer(server, client) == 0);
    result = flat_tls_stream_pump(client);
    CHECK(result != FLAT_TLS_ERROR);
    CHECK(flat_tls_stream_pending_plaintext(client) == 5);
    CHECK(flat_tls_stream_read(client, reply, sizeof reply, &read_bytes) == 0);
    CHECK(read_bytes == 5 && memcmp(reply, "reply", 5) == 0);
    result = flat_tls_stream_shutdown(server);
    CHECK(result == FLAT_TLS_DONE);
    CHECK(flat_tls_stream_state(server) == FLAT_TLS_STATE_CLOSED);
    CHECK(transfer(server, client) == 0);
    result = flat_tls_stream_pump(client);
    CHECK(result != FLAT_TLS_ERROR);
    CHECK(flat_tls_stream_state(client) == FLAT_TLS_STATE_CLOSED);

    abrupt_client = flat_tls_stream_create(cc, FLAT_TLS_CLIENT, "localhost", 32768, 32768);
    abrupt_server = flat_tls_stream_create(sc, FLAT_TLS_SERVER, NULL, 32768, 32768);
    CHECK(abrupt_client && abrupt_server);
    CHECK(handshake(abrupt_client, abrupt_server) == 0);
    CHECK(flat_tls_stream_feed_eof(abrupt_server) == 0);
    CHECK(flat_tls_stream_pump(abrupt_server) == FLAT_TLS_ERROR);
    CHECK(flat_tls_stream_state(abrupt_server) == FLAT_TLS_STATE_FAILED);

    flat_tls_stream_destroy(abrupt_client);
    flat_tls_stream_destroy(abrupt_server);
    flat_tls_stream_destroy(client);
    flat_tls_stream_destroy(server);
    flat_tls_context_destroy(cc);
    flat_tls_context_destroy(sc);
    puts("TLS shutdown: bidirectional close_notify and abrupt EOF rejection PASS");
    return 0;
}
