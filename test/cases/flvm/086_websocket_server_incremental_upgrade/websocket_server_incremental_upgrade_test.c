#include "flat_ws_server_transport.h"
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif

int main(void) {
    FlatWsServerListener *listener = NULL;
    FlatWsServerUpgrade *upgrade = NULL;
    intptr_t peer = (intptr_t)-1;
    uint16_t port = 0;
    char error[256] = {0};
    const char first[] = "GET /chat HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n";
    const char second[] = "Connection: keep-alive, Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\nXYZ";
    char response[1024], tail[4] = {0};
    int rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    SOCKET client = INVALID_SOCKET;
    int n;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#else
    int client = -1;
    ssize_t n;
#endif
    struct sockaddr_in address;
    if (flat_ws_server_listener_open("127.0.0.1", 0, 4, &listener, &port,
                                     error, sizeof error) != 0 || !port) goto done;
    client = socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
    if (client == INVALID_SOCKET) goto done;
#else
    if (client < 0) goto done;
#endif
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    if (connect(client, (struct sockaddr *)&address, sizeof address) != 0) goto done;
    if (flat_ws_server_listener_accept(listener, 2000, &peer, error, sizeof error) != 0) goto done;
    upgrade = flat_ws_server_upgrade_begin(peer, error, sizeof error);
    if (!upgrade) goto done;
    /* With no request bytes available, step must return immediately. */
    if (flat_ws_server_upgrade_step(upgrade, error, sizeof error) != 0) {
        fprintf(stderr, "empty upgrade step should remain pending: %s\n", error);
        goto done;
    }
    if (send(client, first, (int)strlen(first), 0) != (int)strlen(first)) goto done;
    if (flat_ws_server_upgrade_step(upgrade, error, sizeof error) != 0) {
        fprintf(stderr, "first partial step should remain pending: %s\n", error);
        goto done;
    }
    if (send(client, second, (int)strlen(second), 0) != (int)strlen(second)) goto done;
    {
        int step = 0, i;
        for (i = 0; i < 1000 && step == 0; ++i)
            step = flat_ws_server_upgrade_step(upgrade, error, sizeof error);
        if (step != 1) {
            fprintf(stderr, "incremental upgrade did not complete (step=%d): %s\n", step, error);
            goto done;
        }
    }
    flat_ws_server_upgrade_destroy(upgrade);
    upgrade = NULL;
#ifndef _WIN32
    if (fcntl((int)peer, F_GETFL, 0) & O_NONBLOCK) {
        fprintf(stderr, "upgrade destroy did not restore blocking mode\n");
        goto done;
    }
#endif
    n = recv(client, response, (int)sizeof response - 1, 0);
    if (n <= 0) goto done;
    response[n] = '\0';
    if (!strstr(response, "HTTP/1.1 101 Switching Protocols") ||
        !strstr(response, "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")) goto done;
    n = (int)recv((
#ifdef _WIN32
        SOCKET
#else
        int
#endif
        )peer, tail, 3, 0);
    if (n != 3 || memcmp(tail, "XYZ", 3) != 0) {
        fprintf(stderr, "pipelined bytes were consumed by the HTTP parser (n=%d)\n", (int)n);
        goto done;
    }
    rc = 0;
done:
    if (upgrade) flat_ws_server_upgrade_destroy(upgrade);
    if (peer != (intptr_t)-1) flat_ws_server_peer_close(peer);
    if (listener) flat_ws_server_listener_close(listener);
#ifdef _WIN32
    if (client != INVALID_SOCKET) closesocket(client);
    WSACleanup();
#else
    if (client >= 0) close(client);
#endif
    if (rc == 0) puts("websocket-server-incremental-upgrade-ok");
    else fprintf(stderr, "incremental WebSocket upgrade test failed: %s\n", error);
    return rc;
}
