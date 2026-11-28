#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET TestSocket;
#define TEST_INVALID_SOCKET INVALID_SOCKET
static void test_close(TestSocket s) { if (s != INVALID_SOCKET) closesocket(s); }
static void test_pause(void) { Sleep(5); }
static int test_send(TestSocket s, const unsigned char *p, size_t n) {
    size_t off = 0;
    while (off < n) { int k = send(s, (const char *)p + off, (int)(n-off), 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv_exact(TestSocket s, unsigned char *p, size_t n) {
    size_t off = 0;
    while (off < n) { int k = recv(s, (char *)p + off, (int)(n-off), 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv_one(TestSocket s, unsigned char *p) { return recv(s, (char *)p, 1, 0); }
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>
typedef int TestSocket;
#define TEST_INVALID_SOCKET (-1)
static void test_close(TestSocket s) { if (s >= 0) close(s); }
static void test_pause(void) { struct timespec ts; ts.tv_sec=0; ts.tv_nsec=5000000L; nanosleep(&ts,NULL); }
static int test_send(TestSocket s, const unsigned char *p, size_t n) {
    size_t off = 0;
    while (off < n) { ssize_t k = send(s, p + off, n-off, 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv_exact(TestSocket s, unsigned char *p, size_t n) {
    size_t off = 0;
    while (off < n) { ssize_t k = recv(s, p + off, n-off, 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv_one(TestSocket s, unsigned char *p) { return (int)recv(s, p, 1, 0); }
#endif

static const char request[] =
    "GET /control HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

static int wait_event(FlatRuntime *runtime, uint64_t expected_peer,
                      FlatWsServerOpcode opcode) {
    unsigned i;
    for (i = 0; i < 1000; ++i) {
        uint64_t peer = 0;
        FlatWsServerFrameEvent event;
        int rc;
        memset(&event, 0, sizeof event);
        rc = flat_runtime_ws_server_next_event(runtime, &peer, &event);
        if (rc == 1) {
            int match = peer == expected_peer && event.opcode == opcode;
            flat_ws_server_frame_event_free(&event);
            if (match) return 0;
        } else if (rc < 0) return -1;
        test_pause();
    }
    return -1;
}

static int send_masked_control(TestSocket client, unsigned char opcode,
                               const unsigned char *payload, size_t length) {
    unsigned char frame[2 + 4 + 125];
    static const unsigned char mask[4] = {0x13, 0x57, 0x9b, 0xdf};
    size_t i;
    if (length > 125) return -1;
    frame[0] = (unsigned char)(0x80 | opcode);
    frame[1] = (unsigned char)(0x80 | length);
    memcpy(frame + 2, mask, sizeof mask);
    for (i = 0; i < length; ++i) frame[6 + i] = payload[i] ^ mask[i & 3];
    return test_send(client, frame, 6 + length);
}

int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, peer = 0, got_listener = 0, got_peer = 0;
    uint16_t port = 0;
    TestSocket client = TEST_INVALID_SOCKET;
    struct sockaddr_in address;
    char error[256] = {0}, response[1024];
    unsigned char wire[16];
    const unsigned char ping_payload[] = {'p','i','n','g'};
    const unsigned char close_payload[] = {0x03, 0xe8}; /* normal closure */
    size_t i;
    int n, rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    DWORD timeout = 3000;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#else
    struct timeval timeout;
    timeout.tv_sec = 3; timeout.tv_usec = 0;
#endif
    runtime = flat_runtime_create(NULL);
    if (!runtime) { rc = 3; goto done; }
    if (flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, error, sizeof error) != 0 || !port) goto done;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (client == TEST_INVALID_SOCKET) goto done;
#ifdef _WIN32
    (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof timeout);
#else
    (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
#endif
    if (connect(client, (struct sockaddr *)&address, sizeof address) != 0 ||
        test_send(client, (const unsigned char *)request, sizeof request - 1) != 0) goto done;
    for (i = 0; i < 1000; ++i) {
        int q = flat_runtime_ws_server_next_peer(runtime, &got_listener, &got_peer);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 1000 || got_listener != listener || !got_peer) goto done;
    peer = got_peer;
    n = (int)recv(client, response, sizeof response - 1, 0);
    if (n <= 0) goto done;
    response[n] = '\0';
    if (!strstr(response, "HTTP/1.1 101 Switching Protocols")) goto done;

    /* PING is answered by the I/O service without waiting for an application poll. */
    if (send_masked_control(client, 9, ping_payload, sizeof ping_payload) != 0 ||
        test_recv_exact(client, wire, 6) != 0 || wire[0] != 0x8a ||
        wire[1] != sizeof ping_payload ||
        memcmp(wire + 2, ping_payload, sizeof ping_payload) != 0) {
        fprintf(stderr, "automatic PONG mismatch\n"); goto done;
    }
    if (wait_event(runtime, peer, FLAT_WS_SERVER_PING) != 0) {
        fprintf(stderr, "PING event missing\n"); goto done;
    }

    /* CLOSE is echoed, then the server closes only after the echo is flushed. */
    if (send_masked_control(client, 8, close_payload, sizeof close_payload) != 0 ||
        test_recv_exact(client, wire, 4) != 0 || wire[0] != 0x88 || wire[1] != 2 ||
        wire[2] != close_payload[0] || wire[3] != close_payload[1]) {
        fprintf(stderr, "automatic CLOSE response mismatch\n"); goto done;
    }
    if (wait_event(runtime, peer, FLAT_WS_SERVER_CLOSE) != 0) {
        fprintf(stderr, "CLOSE event missing\n"); goto done;
    }
    if (flat_runtime_ws_server_send_queued(runtime, peer, FLAT_WS_SERVER_TEXT,
            "late", 4, error, sizeof error) != -1 ||
        flat_runtime_ws_server_send(runtime, peer, FLAT_WS_SERVER_TEXT,
            "late", 4, error, sizeof error) != -1) {
        fprintf(stderr, "send accepted after CLOSE was queued\n"); goto done;
    }
    n = test_recv_one(client, wire);
    if (n != 0) {
        fprintf(stderr, "peer was not closed after CLOSE flush (recv=%d)\n", n);
        goto done;
    }
    peer = 0; /* runtime completed close-after-flush */
    if (flat_runtime_ws_server_close_listener(runtime, listener) != 0) goto done;
    listener = 0;
    rc = 0;
done:
    if (runtime) {
        if (peer) (void)flat_runtime_ws_server_close_peer(runtime, peer);
        if (listener) (void)flat_runtime_ws_server_close_listener(runtime, listener);
    }
    test_close(client);
    if (runtime && flat_runtime_destroy(runtime) != 0) {
        fprintf(stderr, "runtime destroy failed\n"); rc = 9;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc == 0) puts("runtime-ws-control-close-queue-ok");
    return rc;
}
