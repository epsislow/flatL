#include "flat_tunnel_ws_native.h"
#include "flat_ws_server_transport.h"
#include "flat_tunnel_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#ifndef _WIN32
#include <pthread.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#ifndef _WIN32
typedef struct NativeTest {
    FlatWsServerListener *listener;
    uint16_t port;
    FlatTunnelWsNativePeer *peer;
    atomic_int server_open_received;
    atomic_int server_failed;
    atomic_int client_ready;
    atomic_int client_response;
    char error[256];
} NativeTest;

static int verify_auth(const unsigned char *token, size_t length, void *context) {
    (void)context;
    return length == 6 && memcmp(token, "secret", 6) == 0;
}
static void server_message(void *context, const FlatTunnelMessage *message) {
    NativeTest *test = (NativeTest *)context;
    FlatTunnelMessage response;
    if (message->type != FLAT_TUNNEL_TCP_OPEN || message->channel_id != 7 ||
        message->host_length != 9 || memcmp(message->host, "localhost", 9) != 0 ||
        message->port != 8080) {
        atomic_store(&test->server_failed, 1);
        return;
    }
    memset(&response, 0, sizeof response);
    response.type = FLAT_TUNNEL_TCP_OPENED;
    response.channel_id = 7;
    response.status = 0;
    response.port = 8080;
    if (flat_tunnel_ws_native_peer_send(test->peer, &response) != 0)
        atomic_store(&test->server_failed, 1);
    else
        atomic_store(&test->server_open_received, 1);
}
static void server_error(void *context, int code, const char *message) {
    NativeTest *test = (NativeTest *)context;
    (void)code;
    snprintf(test->error, sizeof test->error, "%s", message ? message : "gateway error");
    atomic_store(&test->server_failed, 1);
}
static void *server_main(void *argument) {
    NativeTest *test = (NativeTest *)argument;
    FlatTunnelWsGatewayCallbacks callbacks;
    intptr_t descriptor = -1;
    char error[256] = {0};
    int i;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.verify_auth = verify_auth;
    callbacks.on_message = server_message;
    callbacks.on_error = server_error;
    if (flat_ws_server_listener_accept(test->listener, 5000, &descriptor,
                                       error, sizeof error) != 0) goto fail;
    if (flat_ws_server_peer_accept_upgrade(descriptor, 5000,
                                           error, sizeof error) != 0) {
        flat_ws_server_peer_close(descriptor);
        goto fail;
    }
    test->peer = flat_tunnel_ws_native_peer_create(descriptor, 65536,
                                                   &callbacks, test);
    if (!test->peer) {
        flat_ws_server_peer_close(descriptor);
        snprintf(error, sizeof error, "unable to create native gateway peer");
        goto fail;
    }
    for (i = 0; i < 10 && !atomic_load(&test->server_open_received); ++i) {
        int poll_rc = flat_tunnel_ws_native_peer_poll(test->peer, 3000,
                                                      error, sizeof error);
        if (poll_rc < 0 || poll_rc == 2) goto fail_peer;
    }
    if (!atomic_load(&test->server_open_received)) {
        snprintf(error, sizeof error, "native gateway did not receive TCP_OPEN");
        goto fail_peer;
    }
    flat_tunnel_ws_native_peer_destroy(test->peer);
    test->peer = NULL;
    return NULL;
fail_peer:
    flat_tunnel_ws_native_peer_destroy(test->peer);
    test->peer = NULL;
fail:
    snprintf(test->error, sizeof test->error, "%s", error[0] ? error : "native server failed");
    atomic_store(&test->server_failed, 1);
    return NULL;
}
static void client_ready(void *context) {
    NativeTest *test = (NativeTest *)context;
    atomic_store(&test->client_ready, 1);
}
static void client_message(void *context, const FlatTunnelMessage *message) {
    NativeTest *test = (NativeTest *)context;
    if (message->type == FLAT_TUNNEL_TCP_OPENED && message->channel_id == 7 &&
        message->status == 0 && message->port == 8080)
        atomic_store(&test->client_response, 1);
}
static void client_error(void *context, int code, const char *message) {
    NativeTest *test = (NativeTest *)context;
    (void)code;
    snprintf(test->error, sizeof test->error, "%s", message ? message : "client error");
    atomic_store(&test->server_failed, 1);
}

static int send_all(int fd, const unsigned char *data, size_t length) {
    while (length) {
#ifdef MSG_NOSIGNAL
        ssize_t n = send(fd, data, length, MSG_NOSIGNAL);
#else
        ssize_t n = send(fd, data, length, 0);
#endif
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += (size_t)n;
        length -= (size_t)n;
    }
    return 0;
}
static int recv_all(int fd, unsigned char *data, size_t length) {
    while (length) {
        ssize_t n = recv(fd, data, length, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += (size_t)n;
        length -= (size_t)n;
    }
    return 0;
}
static int raw_ws_connect(uint16_t port) {
    int fd;
    struct sockaddr_in address;
    char request[512];
    int length;
    unsigned char response[2048];
    size_t used = 0;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&address, sizeof address) != 0) { close(fd); return -1; }
    length = snprintf(request, sizeof request,
        "GET /tunnel HTTP/1.1\r\nHost: 127.0.0.1:%u\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n", (unsigned)port);
    if (length <= 0 || (size_t)length >= sizeof request ||
        send_all(fd, (const unsigned char *)request, (size_t)length) != 0) {
        close(fd); return -1;
    }
    while (used + 1 < sizeof response) {
        if (recv_all(fd, response + used, 1) != 0) { close(fd); return -1; }
        ++used;
        if (used >= 4 && memcmp(response + used - 4, "\r\n\r\n", 4) == 0) break;
    }
    if (used < 12 || memcmp(response, "HTTP/1.1 101", 12) != 0) { close(fd); return -1; }
    return fd;
}
static int raw_ws_send_binary(int fd, const unsigned char *data, size_t length) {
    unsigned char header[8], mask[4] = {0x13, 0x57, 0x9b, 0xdf};
    unsigned char *frame;
    size_t header_length, i;
    if (length > 65535) return -1;
    header[0] = 0x82;
    if (length < 126) { header[1] = (unsigned char)(0x80u | length); header_length = 2; }
    else { header[1] = 0xfe; header[2] = (unsigned char)(length >> 8); header[3] = (unsigned char)length; header_length = 4; }
    memcpy(header + header_length, mask, 4); header_length += 4;
    frame = (unsigned char *)malloc(header_length + length);
    if (!frame) return -1;
    memcpy(frame, header, header_length);
    for (i = 0; i < length; ++i) frame[header_length + i] = data[i] ^ mask[i & 3u];
    i = (size_t)(send_all(fd, frame, header_length + length) == 0);
    free(frame);
    return i ? 0 : -1;
}
static int raw_ws_receive_binary(int fd, unsigned char *data, size_t capacity,
                                 size_t *out_length) {
    unsigned char header[4];
    size_t length, header_length = 2;
    if (out_length) *out_length = 0;
    if (recv_all(fd, header, 2) != 0 || (header[0] & 0x0fu) != 2 || (header[1] & 0x80u)) return -1;
    length = header[1] & 0x7fu;
    if (length == 126) {
        if (recv_all(fd, header + 2, 2) != 0) return -1;
        length = ((size_t)header[2] << 8) | header[3];
        header_length = 4;
    } else if (length == 127) return -1;
    (void)header_length;
    if (length > capacity || recv_all(fd, data, length) != 0) return -1;
    if (out_length) *out_length = length;
    return 0;
}
static int raw_send_tunnel(int fd, const FlatTunnelMessage *message) {
    unsigned char frame[4096];
    size_t length = 0;
    if (flat_tunnel_message_encode(message, frame, sizeof frame, &length) != 0) return -1;
    return raw_ws_send_binary(fd, frame, length);
}
static int raw_receive_tunnel(int fd, FlatTunnelMessage *message,
                              unsigned char *storage, size_t capacity) {
    size_t length = 0;
    FlatTunnelFrame frame;
    if (raw_ws_receive_binary(fd, storage, capacity, &length) != 0 ||
        flat_tunnel_frame_decode(storage, length, &frame) != 0 ||
        flat_tunnel_message_decode(&frame, message) != 0) return -1;
    return 0;
}
static int run_gateway_peer_loopback(void) {
    NativeTest test;
    pthread_t server;
    int fd = -1, started = 0, rc = -1;
    unsigned char storage[4096];
    FlatTunnelMessage message;
    static const unsigned char token[] = "secret";
    static const unsigned char host[] = "localhost";
    char error[256] = {0};
    memset(&test, 0, sizeof test);
    atomic_init(&test.server_open_received, 0);
    atomic_init(&test.server_failed, 0);
    if (flat_ws_server_listener_open("127.0.0.1", 0, 8,
            &test.listener, &test.port, error, sizeof error) != 0) goto done;
    if (pthread_create(&server, NULL, server_main, &test) != 0) goto done;
    started = 1;
    fd = raw_ws_connect(test.port);
    if (fd < 0) goto done;
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_HELLO;
    message.min_version = message.max_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    if (raw_send_tunnel(fd, &message) != 0 || raw_receive_tunnel(fd, &message, storage, sizeof storage) != 0 ||
        message.type != FLAT_TUNNEL_HELLO_ACK || message.selected_version != FLAT_TUNNEL_PROTOCOL_VERSION) goto done;
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_AUTH;
    message.data = token;
    message.data_length = sizeof token - 1;
    if (raw_send_tunnel(fd, &message) != 0 || raw_receive_tunnel(fd, &message, storage, sizeof storage) != 0 ||
        message.type != FLAT_TUNNEL_AUTH_OK) goto done;
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_TCP_OPEN;
    message.channel_id = 7;
    message.host = host;
    message.host_length = sizeof host - 1;
    message.port = 8080;
    if (raw_send_tunnel(fd, &message) != 0 || raw_receive_tunnel(fd, &message, storage, sizeof storage) != 0 ||
        message.type != FLAT_TUNNEL_TCP_OPENED || message.channel_id != 7 ||
        message.status != 0 || message.port != 8080) goto done;
    rc = 0;
done:
    if (fd >= 0) close(fd);
    if (started) pthread_join(server, NULL);
    if (atomic_load(&test.server_failed)) rc = -1;
    if (test.peer) flat_tunnel_ws_native_peer_destroy(test.peer);
    if (test.listener) flat_ws_server_listener_close(test.listener);
    if (rc != 0) fprintf(stderr, "native gateway peer loopback failed: %s %s\n", error, test.error);
    return rc;
}
static int run_native_client_loopback(void) {
    NativeTest test;
    FlatTunnelWsAdapterCallbacks callbacks;
    FlatTunnelWsNativeClient *client = NULL;
    FlatTunnelMessage request;
    pthread_t server;
    char error[256] = {0};
    int i, thread_started = 0, rc = -1;
    static const unsigned char token[] = "secret";
    static const unsigned char host[] = "localhost";
    memset(&test, 0, sizeof test);
    atomic_init(&test.server_open_received, 0);
    atomic_init(&test.server_failed, 0);
    atomic_init(&test.client_ready, 0);
    atomic_init(&test.client_response, 0);
    if (flat_ws_server_listener_open("127.0.0.1", 0, 8,
            &test.listener, &test.port, error, sizeof error) != 0) goto done;
    if (pthread_create(&server, NULL, server_main, &test) != 0) goto done;
    thread_started = 1;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.on_ready = client_ready;
    callbacks.on_message = client_message;
    callbacks.on_error = client_error;
    {
        char url[128];
        snprintf(url, sizeof url, "ws://127.0.0.1:%u/tunnel", (unsigned)test.port);
        if (flat_tunnel_ws_native_client_connect(url, token, sizeof token - 1,
                3000, 3000, 65536, &callbacks, &test, &client,
                error, sizeof error) != 0) goto done;
    }
    for (i = 0; i < 10 && !atomic_load(&test.client_ready); ++i) {
        int poll_rc = flat_tunnel_ws_native_client_poll(client, 3000, error, sizeof error);
        if (poll_rc < 0 || poll_rc == 2) goto done;
    }
    if (!atomic_load(&test.client_ready)) goto done;
    memset(&request, 0, sizeof request);
    request.type = FLAT_TUNNEL_TCP_OPEN;
    request.channel_id = 7;
    request.host = host;
    request.host_length = sizeof host - 1;
    request.port = 8080;
    if (flat_tunnel_ws_native_client_send(client, &request) != 0) goto done;
    for (i = 0; i < 10 && !atomic_load(&test.client_response); ++i) {
        int poll_rc = flat_tunnel_ws_native_client_poll(client, 3000, error, sizeof error);
        if (poll_rc < 0 || poll_rc == 2) goto done;
    }
    if (!atomic_load(&test.client_response) || atomic_load(&test.server_failed)) goto done;
    rc = 0;
done:
    if (client) flat_tunnel_ws_native_client_destroy(client);
    if (thread_started) pthread_join(server, NULL);
    if (test.peer) flat_tunnel_ws_native_peer_destroy(test.peer);
    if (test.listener) flat_ws_server_listener_close(test.listener);
    if (rc) fprintf(stderr, "native tunnel WebSocket client loopback failed: %s %s\n", error, test.error);
    return rc;
}
#endif

int main(void) {
#ifdef _WIN32
    puts("tunnel-ws-native-skip-windows-loopback-harness");
    return 0;
#else
    if (run_gateway_peer_loopback() != 0) return 1;
    if (flat_ws_supported()) {
        if (run_native_client_loopback() != 0) return 1;
        puts("tunnel-ws-native-client-and-peer-loopback-ok");
    } else {
        puts("tunnel-ws-native-peer-loopback-ok; client-skip-no-ws-libcurl");
    }
    return 0;
#endif
}
