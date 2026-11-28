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
static void test_pause(void) { Sleep(10); }
static int test_send(TestSocket s, const char *p, size_t n) {
    size_t off = 0;
    while (off < n) { int k = send(s, p + off, (int)(n - off), 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv(TestSocket s, char *p, size_t n) { return recv(s, p, (int)n, 0); }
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
static void test_pause(void) { struct timespec ts; ts.tv_sec=0; ts.tv_nsec=10000000L; nanosleep(&ts,NULL); }
static int test_send(TestSocket s, const char *p, size_t n) {
    size_t off = 0;
    while (off < n) { ssize_t k = send(s, p + off, n - off, 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv(TestSocket s, char *p, size_t n) { return (int)recv(s, p, n, 0); }
#endif

static const char request_prefix[] =
    "GET /incremental HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n";
static const char request_suffix[] =
    "Connection: keep-alive, Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, peer_a = 0, peer_b = 0, got_listener = 0, got_peer = 0;
    uint16_t port = 0;
    TestSocket a = TEST_INVALID_SOCKET, b = TEST_INVALID_SOCKET, pending = TEST_INVALID_SOCKET;
    struct sockaddr_in address;
    char error[256] = {0}, response[1024];
    int i, rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#endif
    runtime = flat_runtime_create(NULL);
    if (!runtime) { rc = 3; goto done; }
    if (flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, error, sizeof error) != 0 || !port) goto done;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);

    a = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (a == TEST_INVALID_SOCKET || connect(a, (struct sockaddr *)&address, sizeof address) != 0 ||
        test_send(a, request_prefix, sizeof request_prefix - 1) != 0) goto done;
    /* A partial request must remain pending and must not be published. */
    for (i = 0; i < 10; ++i) test_pause();
    if (flat_runtime_ws_server_next_peer(runtime, &got_listener, &got_peer) != 0) {
        fprintf(stderr, "incomplete handshake was published early\n"); goto done;
    }

    b = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (b == TEST_INVALID_SOCKET || connect(b, (struct sockaddr *)&address, sizeof address) != 0 ||
        test_send(b, request_prefix, sizeof request_prefix - 1) != 0 ||
        test_send(b, request_suffix, sizeof request_suffix - 1) != 0) goto done;
    /* The second peer must complete while the first is still waiting for bytes. */
    for (i = 0; i < 500; ++i) {
        int q = flat_runtime_ws_server_next_peer(runtime, &got_listener, &got_peer);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 500 || got_listener != listener || !got_peer) {
        fprintf(stderr, "complete second handshake did not progress independently\n"); goto done;
    }
    peer_b = got_peer;

    if (test_send(a, request_suffix, sizeof request_suffix - 1) != 0) goto done;
    for (i = 0; i < 500; ++i) {
        int q = flat_runtime_ws_server_next_peer(runtime, &got_listener, &got_peer);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 500 || got_listener != listener || !got_peer || got_peer == peer_b) {
        fprintf(stderr, "first handshake did not complete after remaining bytes\n"); goto done;
    }
    peer_a = got_peer;

    if (flat_runtime_ws_server_upgrade(runtime, peer_a, 0, error, sizeof error) != 0 ||
        flat_runtime_ws_server_upgrade(runtime, peer_b, 0, error, sizeof error) != 0) {
        fprintf(stderr, "completed runtime upgrade status failed: %s\n", error); goto done;
    }
    for (i = 0; i < 2; ++i) {
        TestSocket client = i == 0 ? a : b;
        int n = test_recv(client, response, sizeof response - 1);
        if (n <= 0) goto done;
        response[n] = '\0';
        if (!strstr(response, "HTTP/1.1 101 Switching Protocols") ||
            !strstr(response, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")) goto done;
    }
    if (flat_runtime_ws_server_close_peer(runtime, peer_a) != 0 ||
        flat_runtime_ws_server_close_peer(runtime, peer_b) != 0) goto done;
    peer_a = peer_b = 0;

    /* Leave one accepted peer mid-handshake: service shutdown must join the
     * callback thread before registry teardown destroys its upgrade state. */
    pending = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (pending == TEST_INVALID_SOCKET ||
        connect(pending, (struct sockaddr *)&address, sizeof address) != 0) goto done;
    for (i = 0; i < 10; ++i) test_pause();
    if (flat_runtime_ws_server_close_listener(runtime, listener) != 0) goto done;
    listener = 0;
    rc = 0;
done:
    if (runtime) {
        if (peer_a) (void)flat_runtime_ws_server_close_peer(runtime, peer_a);
        if (peer_b) (void)flat_runtime_ws_server_close_peer(runtime, peer_b);
        if (listener) (void)flat_runtime_ws_server_close_listener(runtime, listener);
    }
    test_close(a); test_close(b); test_close(pending);
    if (runtime && flat_runtime_destroy(runtime) != 0) { fprintf(stderr, "runtime destroy failed\n"); rc = 9; }
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc == 0) puts("runtime-ws-incremental-upgrade-ok");
    return rc;
}
