#include "flat_ws_peer_transport.h"
#include "flat_ws_server_transport.h"
#include "flat_io_reactor.h"
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <sys/socket.h>
#include <unistd.h>
#endif

#define LIMIT (64u * 1024u)
static int contains_bytes(const unsigned char *haystack, size_t haystack_length,
                          const char *needle) {
    size_t n = strlen(needle), i;
    if (n > haystack_length) return 0;
    for (i = 0; i + n <= haystack_length; ++i)
        if (memcmp(haystack + i, needle, n) == 0) return 1;
    return 0;
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int transfer(FlatWsPeerTransport *from, FlatWsPeerTransport *to) {
    unsigned char bytes[32768];
    size_t count = 0;
    int rc = flat_ws_peer_transport_tls_drain(from, bytes, sizeof bytes, &count);
    if (rc != 0) return -1;
    if (!count) return 0;
    rc = flat_ws_peer_transport_tls_feed(to, bytes, count);
    return rc == 0 ? 1 : -1;
}

static int upgrade_read(void *context, unsigned char *buffer, size_t capacity, size_t *out_read) {
    return flat_ws_peer_transport_read((FlatWsPeerTransport *)context, buffer, capacity, out_read);
}
static int upgrade_write(void *context, const unsigned char *data, size_t length, size_t *out_written) {
    return flat_ws_peer_transport_write((FlatWsPeerTransport *)context, data, length, out_written);
}

int main(void) {
    FlatTlsContext *server_context = NULL, *client_context = NULL;
    FlatTlsStream *server_stream = NULL, *client_stream = NULL;
    FlatWsPeerTransport *server = NULL, *client = NULL, *tcp = NULL;
    unsigned char buffer[512];
    size_t written = 0, read_count = 0;
    unsigned i;
    const char request[] = "GET /wss-test HTTP/1.1\r\n";
    const char response[] = "HTTP/1.1 101 Switching Protocols\r\n";
    const char upgrade_request[] =
        "GET /wss-test HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
    const unsigned char pipelined_frame[] = {0x81, 0x80, 0, 0, 0, 0};
    FlatWsServerUpgrade *upgrade = NULL;
    char error[256];
    unsigned step;
    int upgrade_rc = 0;

    tcp = flat_ws_peer_transport_tcp_create((intptr_t)42);
    CHECK(tcp != NULL);
    CHECK(flat_ws_peer_transport_kind(tcp) == FLAT_WS_PEER_TRANSPORT_TCP);
    CHECK(flat_ws_peer_transport_descriptor(tcp) == (intptr_t)42);
    flat_ws_peer_transport_destroy(tcp);

    server_context = flat_tls_server_context_create(
        "test/cases/tls/001_memory_bio_foundation/server-cert.pem",
        "test/cases/tls/001_memory_bio_foundation/server-key.pem", 0, NULL);
    client_context = flat_tls_client_context_create(0, NULL);
    CHECK(server_context != NULL && client_context != NULL);
#ifndef _WIN32
    /* Exercise the actual nonblocking socket-to-TLS handshake driver. */
    {
        int pair[2];
        FlatTlsStream *wire_server_stream, *wire_client_stream;
        FlatWsPeerTransport *wire_server, *wire_client;
        unsigned wanted_server = 0, wanted_client = 0;
        int server_rc = 0, client_rc = 0;
        CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
        CHECK(flat_ws_server_peer_set_nonblocking((intptr_t)pair[0], 1) == 0);
        CHECK(flat_ws_server_peer_set_nonblocking((intptr_t)pair[1], 1) == 0);
        wire_server_stream = flat_tls_stream_create(server_context, FLAT_TLS_SERVER,
                                                     NULL, LIMIT, LIMIT);
        wire_client_stream = flat_tls_client_stream_create(client_context,
                                                "localhost", LIMIT, LIMIT);
        CHECK(wire_server_stream && wire_client_stream);
        wire_server = flat_ws_peer_transport_tls_create((intptr_t)pair[0],
                                                         wire_server_stream, 1);
        wire_client = flat_ws_peer_transport_tls_create((intptr_t)pair[1],
                                                         wire_client_stream, 1);
        CHECK(wire_server && wire_client);
        for (i = 0; i < 256; ++i) {
            server_rc = flat_ws_peer_transport_tls_handshake_io(wire_server,
                FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &wanted_server);
            client_rc = flat_ws_peer_transport_tls_handshake_io(wire_client,
                FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &wanted_client);
            CHECK(server_rc >= 0 && client_rc >= 0);
            if (server_rc == 1 && client_rc == 1) break;
        }
        CHECK(i < 256 && server_rc == 1 && client_rc == 1);
        flat_ws_peer_transport_destroy(wire_client);
        flat_ws_peer_transport_destroy(wire_server);
        close(pair[0]); close(pair[1]);
    }
#endif
    server_stream = flat_tls_stream_create(server_context, FLAT_TLS_SERVER, NULL, LIMIT, LIMIT);
    client_stream = flat_tls_client_stream_create(client_context, "localhost", LIMIT, LIMIT);
    CHECK(server_stream != NULL && client_stream != NULL);
    server = flat_ws_peer_transport_tls_create((intptr_t)42, server_stream, 1);
    client = flat_ws_peer_transport_tls_create((intptr_t)43, client_stream, 1);
    CHECK(server != NULL && client != NULL);
    server_stream = client_stream = NULL; /* transport owns both streams */

    for (i = 0; i < 128; ++i) {
        (void)flat_ws_peer_transport_tls_pump(client);
        (void)transfer(client, server);
        (void)flat_ws_peer_transport_tls_pump(server);
        (void)transfer(server, client);
        if (flat_ws_peer_transport_tls_state(client) == FLAT_TLS_STATE_OPEN &&
            flat_ws_peer_transport_tls_state(server) == FLAT_TLS_STATE_OPEN) break;
    }
    CHECK(i < 128);

    CHECK(flat_ws_peer_transport_write(client, (const unsigned char *)request,
                                       sizeof request - 1, &written) == 0);
    CHECK(written == sizeof request - 1);
    CHECK(transfer(client, server) == 1);
    CHECK(flat_ws_peer_transport_tls_pump(server) != FLAT_TLS_ERROR);
    CHECK(flat_ws_peer_transport_read(server, buffer, sizeof buffer, &read_count) == 1);
    CHECK(read_count == sizeof request - 1);
    CHECK(memcmp(buffer, request, read_count) == 0);

    CHECK(flat_ws_peer_transport_write(server, (const unsigned char *)response,
                                       sizeof response - 1, &written) == 0);
    CHECK(written == sizeof response - 1);
    CHECK(transfer(server, client) == 1);
    CHECK(flat_ws_peer_transport_tls_pump(client) != FLAT_TLS_ERROR);
    CHECK(flat_ws_peer_transport_read(client, buffer, sizeof buffer, &read_count) == 1);
    CHECK(read_count == sizeof response - 1);
    CHECK(memcmp(buffer, response, read_count) == 0);

    /* Exercise the actual incremental HTTP Upgrade parser over TLS plaintext. */
    {
        unsigned char request_and_frame[sizeof upgrade_request - 1 + sizeof pipelined_frame];
        memcpy(request_and_frame, upgrade_request, sizeof upgrade_request - 1);
        memcpy(request_and_frame + sizeof upgrade_request - 1,
               pipelined_frame, sizeof pipelined_frame);
        CHECK(flat_ws_peer_transport_write(client, request_and_frame,
            sizeof request_and_frame, &written) == 0);
        CHECK(written == sizeof request_and_frame);
    }
    CHECK(transfer(client, server) == 1);
    CHECK(flat_ws_peer_transport_tls_pump(server) != FLAT_TLS_ERROR);
    upgrade = flat_ws_server_upgrade_begin_io((intptr_t)42, server,
        upgrade_read, upgrade_write, error, sizeof error);
    CHECK(upgrade != NULL);
    for (step = 0; step < 512; ++step) {
        upgrade_rc = flat_ws_server_upgrade_step(upgrade, error, sizeof error);
        CHECK(upgrade_rc >= 0);
        if (upgrade_rc == 1) break;
    }
    CHECK(upgrade_rc == 1 && step < 512);
    CHECK(transfer(server, client) == 1);
    CHECK(flat_ws_peer_transport_tls_pump(client) != FLAT_TLS_ERROR);
    read_count = 0;
    CHECK(flat_ws_peer_transport_read(client, buffer, sizeof buffer, &read_count) == 1);
    CHECK(read_count > 0);
    CHECK(contains_bytes(buffer, read_count, "101 Switching Protocols"));
    CHECK(contains_bytes(buffer, read_count, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
    /* Bytes pipelined after CRLFCRLF remain untouched for the frame reader. */
    read_count = 0;
    CHECK(flat_ws_peer_transport_read(server, buffer, sizeof buffer, &read_count) == 1);
    CHECK(read_count == sizeof pipelined_frame);
    CHECK(memcmp(buffer, pipelined_frame, sizeof pipelined_frame) == 0);
    flat_ws_server_upgrade_destroy(upgrade);

    flat_ws_peer_transport_destroy(client);
    flat_ws_peer_transport_destroy(server);
    flat_tls_context_destroy(client_context);
    flat_tls_context_destroy(server_context);
    puts("WSS peer transport TCP/TLS plaintext adapter: PASS");
    return 0;
}
