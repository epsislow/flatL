#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET TestSocket;
#define TEST_INVALID_SOCKET INVALID_SOCKET
static void test_close(TestSocket s){if(s!=INVALID_SOCKET)closesocket(s);}
static void test_pause(void){Sleep(5);}
static int test_send_all(TestSocket s,const unsigned char*p,size_t n){size_t o=0;while(o<n){int k=send(s,(const char*)p+o,(int)(n-o),0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>
typedef int TestSocket;
#define TEST_INVALID_SOCKET (-1)
static void test_close(TestSocket s){if(s>=0)close(s);}
static void test_pause(void){struct timespec ts;ts.tv_sec=0;ts.tv_nsec=5000000L;nanosleep(&ts,NULL);}
static int test_send_all(TestSocket s,const unsigned char*p,size_t n){size_t o=0;while(o<n){ssize_t k=send(s,p+o,n-o,0);if(k<=0)return -1;o+=(size_t)k;}return 0;}
#endif

#define PEER_COUNT 5u
#define FRAME_BYTES (4u * 1024u * 1024u)
static const char request[] =
    "GET /budget HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
    "Connection: Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, peers[PEER_COUNT] = {0};
    TestSocket clients[PEER_COUNT];
    uint16_t port = 0;
    struct sockaddr_in address;
    unsigned char *payload = NULL;
    char error[256] = {0};
    size_t i;
    int rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#endif
    for (i = 0; i < PEER_COUNT; ++i) clients[i] = TEST_INVALID_SOCKET;
    runtime = flat_runtime_create(NULL);
    if (!runtime) { rc = 3; goto done; }
    if (flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, error, sizeof error) != 0 || !port) goto done;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    for (i = 0; i < PEER_COUNT; ++i) {
        char response[1024];
        size_t j;
        int n;
        uint64_t got_listener = 0, got_peer = 0;
        clients[i] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (clients[i] == TEST_INVALID_SOCKET) goto done;
        { int window = 4096;
#ifdef _WIN32
          (void)setsockopt(clients[i], SOL_SOCKET, SO_RCVBUF, (const char *)&window, sizeof window);
#else
          (void)setsockopt(clients[i], SOL_SOCKET, SO_RCVBUF, &window, sizeof window);
#endif
        }
        if (connect(clients[i], (struct sockaddr *)&address, sizeof address) != 0 ||
            test_send_all(clients[i], (const unsigned char *)request, sizeof request - 1) != 0)
            goto done;
        for (j = 0; j < 1000; ++j) {
            int q = flat_runtime_ws_server_next_peer(runtime, &got_listener, &got_peer);
            if (q == 1) break;
            if (q < 0) goto done;
            test_pause();
        }
        if (j == 1000 || got_listener != listener || !got_peer) goto done;
        peers[i] = got_peer;
        n = (int)recv(clients[i], response, sizeof response - 1, 0);
        if (n <= 0) goto done;
        response[n] = '\0';
        if (!strstr(response, "HTTP/1.1 101 Switching Protocols")) goto done;
    }

    payload = (unsigned char *)malloc(FRAME_BYTES - 10u);
    if (!payload) goto done;
    memset(payload, 0x5a, FRAME_BYTES - 10u);
    /* Four full per-peer queues reserve the complete 16 MiB runtime budget.
     * Clients deliberately do not read, so each 4 MiB frame remains pending. */
    for (i = 0; i < PEER_COUNT - 1u; ++i) {
        if (flat_runtime_ws_server_send_queued(runtime, peers[i], FLAT_WS_SERVER_BINARY,
                payload, (unsigned long)(FRAME_BYTES - 10u), error, sizeof error) != 0) {
            fprintf(stderr, "peer %lu enqueue failed: %s\n", (unsigned long)i, error);
            goto done;
        }
    }
    if (flat_runtime_ws_server_send_queued(runtime, peers[PEER_COUNT - 1u],
            FLAT_WS_SERVER_BINARY, "x", 1, error, sizeof error) != 1) {
        fprintf(stderr, "aggregate budget did not apply: %s\n", error);
        goto done;
    }

    /* Closing one peer must release its remaining reservation, allowing a
     * different peer to enqueue without waiting for the old socket to drain. */
    if (flat_runtime_ws_server_close_peer(runtime, peers[0]) != 0) goto done;
    peers[0] = 0;
    if (flat_runtime_ws_server_send_queued(runtime, peers[PEER_COUNT - 1u],
            FLAT_WS_SERVER_BINARY, "x", 1, error, sizeof error) != 0) {
        fprintf(stderr, "global budget was not released on close: %s\n", error);
        goto done;
    }
    rc = 0;
done:
    free(payload);
    if (runtime) {
        for (i = 0; i < PEER_COUNT; ++i)
            if (peers[i]) (void)flat_runtime_ws_server_close_peer(runtime, peers[i]);
        if (listener) (void)flat_runtime_ws_server_close_listener(runtime, listener);
    }
    for (i = 0; i < PEER_COUNT; ++i) test_close(clients[i]);
    if (runtime && flat_runtime_destroy(runtime) != 0) {
        fprintf(stderr, "runtime destroy failed\n"); rc = 9;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc == 0) puts("runtime-ws-global-outbound-budget-ok");
    return rc;
}
