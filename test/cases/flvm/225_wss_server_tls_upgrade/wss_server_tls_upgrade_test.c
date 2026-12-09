#include "flat_ws_server_registry.h"
#include "flat_ws_peer_transport.h"
#include "flat_ws_server_transport.h"
#include "flat_io_reactor.h"
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#define LIMIT (64u * 1024u)
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int contains_bytes(const unsigned char *data, size_t length, const char *needle) {
    size_t n = strlen(needle), i;
    if (n > length) return 0;
    for (i = 0; i + n <= length; ++i)
        if (memcmp(data + i, needle, n) == 0) return 1;
    return 0;
}

#ifndef _WIN32
static int connect_loopback(uint16_t port) {
    struct sockaddr_in address;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (connect(fd, (struct sockaddr *)&address, sizeof address) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}
static void pause_1ms(void) { usleep(1000); }
#endif

int main(void) {
#ifdef _WIN32
    puts("wss-server-tls-upgrade-skipped");
    return 0;
#else
    FlatWsServerRegistry *registry = NULL;
    FlatTlsContext *server_context = NULL, *client_context = NULL;
    FlatTlsStream *client_stream = NULL;
    FlatWsPeerTransport *client = NULL;
    uint64_t listener_id = 0, peer_id = 0;
    uint16_t port = 0;
    intptr_t listener_fd = -1, peer_fd = -1;
    unsigned wanted = 0, client_wanted = 0;
    char error[256] = {0};
    int client_fd = -1, accepted = 0, server_rc = 0, client_rc = 0;
    unsigned i;
    unsigned char response[2048];
    size_t response_length = 0;
    const char request[] =
        "GET /secure HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";

    registry = flat_ws_server_registry_create();
    CHECK(registry != NULL);
    server_context = flat_tls_server_context_create(
        "test/cases/tls/001_memory_bio_foundation/server-cert.pem",
        "test/cases/tls/001_memory_bio_foundation/server-key.pem", 0, NULL);
    client_context = flat_tls_client_context_create(0, NULL);
    CHECK(server_context && client_context);
    CHECK(flat_ws_server_registry_listen_tls(registry, "127.0.0.1", 0, 8,
        server_context, &listener_id, &port, error, sizeof error) == 0);
    CHECK(listener_id != 0 && port != 0);
    CHECK(flat_ws_server_registry_listener_descriptor(registry, listener_id,
        &listener_fd) == 0 && listener_fd != (intptr_t)-1);

    client_fd = connect_loopback(port);
    CHECK(client_fd >= 0);
    CHECK(flat_ws_server_peer_set_nonblocking((intptr_t)client_fd, 1) == 0);
    for (i = 0; i < 100; ++i) {
        if (flat_ws_server_registry_accept(registry, listener_id, 0,
                &peer_id, error, sizeof error) == 0) { accepted = 1; break; }
        pause_1ms();
    }
    CHECK(accepted && peer_id != 0);
    CHECK(flat_ws_server_registry_peer_descriptor(registry, peer_id, &peer_fd) == 0);
    CHECK(flat_ws_server_registry_upgrade_begin(registry, peer_id, &peer_fd,
        &wanted, error, sizeof error) == 0);
    CHECK((wanted & FLAT_IO_EVENT_READ) != 0);

    client_stream = flat_tls_client_stream_create(client_context, "localhost", LIMIT, LIMIT);
    CHECK(client_stream != NULL);
    client = flat_ws_peer_transport_tls_create((intptr_t)client_fd, client_stream, 1);
    CHECK(client != NULL);
    client_stream = NULL;

    /* Drive both nonblocking TLS endpoints. The server side is advanced through
     * the same registry step used by the runtime WebSocket I/O callback. */
    for (i = 0; i < 512; ++i) {
        server_rc = flat_ws_server_registry_upgrade_step_io(registry, peer_id,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &wanted, error, sizeof error);
        client_rc = flat_ws_peer_transport_tls_handshake_io(client,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &client_wanted);
        CHECK(server_rc >= 0 && client_rc >= 0);
        if (flat_ws_peer_transport_tls_state(client) == FLAT_TLS_STATE_OPEN &&
            server_rc == 0 && (wanted & FLAT_IO_EVENT_READ)) break;
        pause_1ms();
    }
    CHECK(i < 512 && flat_ws_peer_transport_tls_state(client) == FLAT_TLS_STATE_OPEN);

    CHECK(flat_ws_peer_transport_write(client, (const unsigned char *)request,
        sizeof request - 1, &response_length) == 0);
    CHECK(response_length == sizeof request - 1);
    for (i = 0; i < 512; ++i) {
        client_rc = flat_ws_peer_transport_tls_handshake_io(client,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &client_wanted);
        server_rc = flat_ws_server_registry_upgrade_step_io(registry, peer_id,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &wanted, error, sizeof error);
        CHECK(client_rc >= 0 && server_rc >= 0);
        if (server_rc == 1) break;
        pause_1ms();
    }
    CHECK(i < 512 && server_rc == 1);
    CHECK(flat_ws_server_registry_peer_state(registry, peer_id) == 2);
    CHECK(flat_ws_server_registry_frame_start(registry, peer_id) == 0);

    for (i = 0; i < 128; ++i) {
        CHECK(flat_ws_peer_transport_tls_handshake_io(client,
            FLAT_IO_EVENT_READ | FLAT_IO_EVENT_WRITE, &client_wanted) >= 0);
        response_length = 0;
        CHECK(flat_ws_peer_transport_read(client, response, sizeof response,
            &response_length) >= 0);
        if (response_length) break;
        pause_1ms();
    }
    CHECK(i < 128 && response_length > 0);
    CHECK(contains_bytes(response, response_length, "101 Switching Protocols"));
    CHECK(contains_bytes(response, response_length, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));

    flat_ws_peer_transport_destroy(client);
    close(client_fd);
    flat_ws_server_registry_close_peer(registry, peer_id);
    flat_ws_server_registry_close_listener(registry, listener_id);
    flat_ws_server_registry_destroy(registry);
    flat_tls_context_destroy(client_context);
    flat_tls_context_destroy(server_context);
    puts("wss-server-tls-upgrade-ok");
    return 0;
#endif
}
