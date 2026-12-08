#include "flat_tls_tcp_bridge.h"
#include "flat_tcp_transport.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#define QUEUE_LIMIT (256u * 1024u)
#define IO_CHUNK 16384u
#define TEST_TIMEOUT_MS 10000u

typedef struct Endpoint {
    FlatTcpDescriptor socket;
    FlatTcpBuffer *cipher_out;
    FlatTcpBuffer *plain_in;
} Endpoint;

static int enqueue_cipher(void *context, const void *data, size_t length) {
    Endpoint *endpoint = (Endpoint *)context;
    return flat_tcp_buffer_append(endpoint->cipher_out, data, length);
}
static int deliver_plain(void *context, const void *data, size_t length) {
    Endpoint *endpoint = (Endpoint *)context;
    return flat_tcp_buffer_append(endpoint->plain_in, data, length);
}
static unsigned long long monotonic_ms(void) {
    struct timespec ts;
#if defined(_WIN32)
    timespec_get(&ts, TIME_UTC);
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (unsigned long long)ts.tv_sec * 1000ULL +
           (unsigned long long)ts.tv_nsec / 1000000ULL;
}
static void short_sleep(void) {
#ifdef _WIN32
    Sleep(1);
#else
    struct timespec ts = {0, 1000000L};
    (void)nanosleep(&ts, NULL);
#endif
}
static int flush_cipher(Endpoint *endpoint) {
    unsigned char buffer[IO_CHUNK];
    for (;;) {
        size_t pending = flat_tcp_buffer_peek(endpoint->cipher_out, buffer, sizeof buffer);
        long written;
        if (!pending) return 0;
        written = flat_tcp_socket_write(endpoint->socket, buffer, pending);
        if (written == FLAT_TCP_IO_WOULD_BLOCK) return 0;
        if (written <= 0) return -1;
        (void)flat_tcp_buffer_read(endpoint->cipher_out, buffer, (size_t)written);
    }
}
static int receive_cipher(Endpoint *endpoint, FlatTlsTcpBridge *bridge) {
    unsigned char buffer[IO_CHUNK];
    for (;;) {
        long received = flat_tcp_socket_read(endpoint->socket, buffer, sizeof buffer);
        if (received == FLAT_TCP_IO_WOULD_BLOCK) return 0;
        if (received <= 0) return -1;
        if (flat_tls_tcp_bridge_receive(bridge, buffer, (size_t)received) != 0) return -1;
    }
}
typedef struct WaitState {
    Endpoint *client;
    Endpoint *server;
    int expect_client;
    int expect_server;
} WaitState;
static int exchange_complete(void *context) {
    WaitState *state = (WaitState *)context;
    unsigned char buffer[64];
    size_t n;
    if (state->expect_server && flat_tcp_buffer_size(state->server->plain_in) >= 10) {
        n = flat_tcp_buffer_read(state->server->plain_in, buffer, sizeof buffer);
        if (n != 10 || memcmp(buffer, "hello TLS!", 10) != 0) return -1;
        state->expect_server = 0;
    }
    if (state->expect_client && flat_tcp_buffer_size(state->client->plain_in) >= 10) {
        n = flat_tcp_buffer_read(state->client->plain_in, buffer, sizeof buffer);
        if (n != 10 || memcmp(buffer, "world TLS!", 10) != 0) return -1;
        state->expect_client = 0;
    }
    return !state->expect_client && !state->expect_server;
}
static int drive(Endpoint *client, FlatTlsTcpBridge *client_bridge,
                 Endpoint *server, FlatTlsTcpBridge *server_bridge,
                 WaitState *wait_state, int wait_for_messages) {
    unsigned long long deadline = monotonic_ms() + TEST_TIMEOUT_MS;
    for (;;) {
        if (flat_tls_tcp_bridge_pump(client_bridge) == FLAT_TLS_ERROR ||
            flat_tls_tcp_bridge_pump(server_bridge) == FLAT_TLS_ERROR ||
            flush_cipher(client) != 0 || flush_cipher(server) != 0 ||
            receive_cipher(client, client_bridge) != 0 ||
            receive_cipher(server, server_bridge) != 0 ||
            flat_tls_tcp_bridge_pump(client_bridge) == FLAT_TLS_ERROR ||
            flat_tls_tcp_bridge_pump(server_bridge) == FLAT_TLS_ERROR) return -1;
        if (wait_for_messages && exchange_complete(wait_state) == 1) return 0;
        if (!wait_for_messages &&
            flat_tls_tcp_bridge_state(client_bridge) == FLAT_TLS_STATE_OPEN &&
            flat_tls_tcp_bridge_state(server_bridge) == FLAT_TLS_STATE_OPEN) return 0;
        if (monotonic_ms() >= deadline) return -1;
        short_sleep();
    }
}
int main(int argc, char **argv) {
    FlatTcpAddress address, bound, remote;
    FlatTcpDescriptor listener = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor client_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTcpDescriptor server_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    FlatTlsContext *client_context = NULL, *server_context = NULL;
    FlatTlsStream *client_stream = NULL, *server_stream = NULL;
    FlatTlsTcpBridge *client_bridge = NULL, *server_bridge = NULL;
    Endpoint client, server;
    WaitState wait_state;
    unsigned long long deadline;
    int connect_rc, rc = 1;
    memset(&client, 0, sizeof client); memset(&server, 0, sizeof server);
    client.socket = server.socket = FLAT_TCP_INVALID_DESCRIPTOR;
    if (argc != 3) return 2;
    if (flat_tcp_platform_init() != 0 ||
        flat_tcp_address_parse("127.0.0.1", 0, &address) != 0 ||
        flat_tcp_socket_listen(&address, 8, &listener, &bound) != 0 ||
        flat_tcp_address_parse("127.0.0.1", bound.port, &address) != 0 ||
        flat_tcp_socket_create_for_address(&address, &client_socket) != 0) goto done;
    connect_rc = flat_tcp_socket_connect(client_socket, &address);
    if (connect_rc < 0) goto done;
    deadline = monotonic_ms() + TEST_TIMEOUT_MS;
    while (monotonic_ms() < deadline) {
        int accept_rc = flat_tcp_socket_accept(listener, &server_socket, &remote);
        if (accept_rc == 0) break;
        if (accept_rc < 0) goto done;
        short_sleep();
    }
    if (server_socket == FLAT_TCP_INVALID_DESCRIPTOR) goto done;
    client.socket = client_socket; client_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    server.socket = server_socket; server_socket = FLAT_TCP_INVALID_DESCRIPTOR;
    client.cipher_out = flat_tcp_buffer_create(QUEUE_LIMIT);
    client.plain_in = flat_tcp_buffer_create(QUEUE_LIMIT);
    server.cipher_out = flat_tcp_buffer_create(QUEUE_LIMIT);
    server.plain_in = flat_tcp_buffer_create(QUEUE_LIMIT);
    client_context = flat_tls_client_context_create(0, NULL);
    server_context = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!client.cipher_out || !client.plain_in || !server.cipher_out || !server.plain_in ||
        !client_context || !server_context) goto done;
    client_stream = flat_tls_stream_create(client_context, FLAT_TLS_CLIENT, "localhost",
                                            QUEUE_LIMIT, QUEUE_LIMIT);
    server_stream = flat_tls_stream_create(server_context, FLAT_TLS_SERVER, NULL,
                                            QUEUE_LIMIT, QUEUE_LIMIT);
    if (!client_stream || !server_stream) goto done;
    client_bridge = flat_tls_tcp_bridge_create(client_stream, enqueue_cipher, deliver_plain,
                                                &client, QUEUE_LIMIT);
    server_bridge = flat_tls_tcp_bridge_create(server_stream, enqueue_cipher, deliver_plain,
                                                &server, QUEUE_LIMIT);
    if (!client_bridge || !server_bridge) goto done;
    memset(&wait_state, 0, sizeof wait_state);
    wait_state.client = &client; wait_state.server = &server;
    if (drive(&client, client_bridge, &server, server_bridge, &wait_state, 0) != 0) goto done;
    {
        size_t accepted = 0;
        if (flat_tls_tcp_bridge_send(client_bridge, "hello TLS!", 10, &accepted) == FLAT_TLS_ERROR ||
            accepted != 10) goto done;
    }
    wait_state.expect_server = 1;
    if (drive(&client, client_bridge, &server, server_bridge, &wait_state, 1) != 0) goto done;
    {
        size_t accepted = 0;
        if (flat_tls_tcp_bridge_send(server_bridge, "world TLS!", 10, &accepted) == FLAT_TLS_ERROR ||
            accepted != 10) goto done;
    }
    wait_state.expect_client = 1;
    if (drive(&client, client_bridge, &server, server_bridge, &wait_state, 1) != 0) goto done;
    puts("TLS nonblocking TCP loopback handshake and bidirectional plaintext exchange: PASS");
    rc = 0;
done:
    flat_tls_tcp_bridge_destroy(client_bridge); flat_tls_tcp_bridge_destroy(server_bridge);
    flat_tls_stream_destroy(client_stream); flat_tls_stream_destroy(server_stream);
    flat_tls_context_destroy(client_context); flat_tls_context_destroy(server_context);
    if (client.cipher_out) flat_tcp_buffer_destroy(client.cipher_out);
    if (client.plain_in) flat_tcp_buffer_destroy(client.plain_in);
    if (server.cipher_out) flat_tcp_buffer_destroy(server.cipher_out);
    if (server.plain_in) flat_tcp_buffer_destroy(server.plain_in);
    if (client.socket != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client.socket);
    if (server.socket != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(server.socket);
    if (client_socket != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(client_socket);
    if (server_socket != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(server_socket);
    if (listener != FLAT_TCP_INVALID_DESCRIPTOR) flat_tcp_socket_close(listener);
    (void)flat_tcp_platform_cleanup();
    return rc;
}
