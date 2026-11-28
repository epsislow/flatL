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
#endif

static int test_send_upgrade(TestSocket socket_fd) {
    static const char request[] =
        "GET /runtime HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Upgrade: websocket\r\n"
        "Connection: keep-alive, Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
#ifdef _WIN32
    return send(socket_fd, request, (int)(sizeof request - 1), 0) ==
           (int)(sizeof request - 1) ? 0 : -1;
#else
    return send(socket_fd, request, sizeof request - 1, 0) ==
           (ssize_t)(sizeof request - 1) ? 0 : -1;
#endif
}

int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener_id = 0, queued_listener = 0, peer_id = 0, accepted_peer_id = 0;
    uint16_t port = 0;
    char error[256] = {0};
    TestSocket client = TEST_INVALID_SOCKET, client2 = TEST_INVALID_SOCKET, client3 = TEST_INVALID_SOCKET;
    struct sockaddr_in address;
    int i, rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#endif
    runtime = flat_runtime_create(NULL);
    if (!runtime) { rc=3; goto done; }
    if (flat_runtime_ws_server_listen(runtime,"127.0.0.1",0,8,
            &listener_id,&port,error,sizeof error) != 0 || !listener_id || !port) {
        fprintf(stderr,"listen failed: %s\n",error); rc=4; goto done;
    }
    client = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (client == TEST_INVALID_SOCKET) { rc=5; goto done; }
    memset(&address,0,sizeof address);
    address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    address.sin_port=htons(port);
    if (connect(client,(struct sockaddr *)&address,sizeof address) != 0 ||
        test_send_upgrade(client) != 0) {
        fprintf(stderr,"connect/upgrade request failed\n"); rc=6; goto done;
    }
    for (i=0;i<500;i++) {
        rc=flat_runtime_ws_server_next_peer(runtime,&queued_listener,&peer_id);
        if (rc==1) break;
        if (rc<0) { fprintf(stderr,"next_peer failed\n"); rc=7; goto done; }
        test_pause();
    }
    if (rc!=1 || queued_listener!=listener_id || !peer_id) {
        fprintf(stderr,"accepted peer was not queued (rc=%d listener=%llu peer=%llu)\n",
            rc,(unsigned long long)queued_listener,(unsigned long long)peer_id);
        rc=8; goto done;
    }
    accepted_peer_id = peer_id;
    if (flat_runtime_ws_server_next_peer(runtime,&queued_listener,&peer_id)!=0) {
        fprintf(stderr,"duplicate peer queue entry\n"); rc=9; goto done;
    }
    if (flat_runtime_ws_server_upgrade(runtime, accepted_peer_id, 0,
                                       error, sizeof error) != 0) {
        fprintf(stderr,"completed async upgrade was not visible: %s\n",error);
        rc=10; goto done;
    }
    if (flat_runtime_ws_server_close_peer(runtime,accepted_peer_id)!=0) {
        fprintf(stderr,"peer close failed\n"); rc=10; goto done;
    }
    client2 = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (client2 == TEST_INVALID_SOCKET ||
        connect(client2,(struct sockaddr *)&address,sizeof address) != 0 ||
        test_send_upgrade(client2) != 0) {
        fprintf(stderr,"second connect failed\n"); rc=13; goto done;
    }
    if (flat_runtime_ws_server_accept(runtime,listener_id,2000,&accepted_peer_id,
                                      error,sizeof error) != 0 || !accepted_peer_id) {
        fprintf(stderr,"queue-backed accept failed: %s\n",error); rc=14; goto done;
    }
    if (flat_runtime_ws_server_close_peer(runtime,accepted_peer_id)!=0) {
        fprintf(stderr,"second peer close failed\n"); rc=15; goto done;
    }
    client3 = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (client3 == TEST_INVALID_SOCKET ||
        connect(client3,(struct sockaddr *)&address,sizeof address) != 0 ||
        test_send_upgrade(client3) != 0) {
        fprintf(stderr,"third connect failed\n"); rc=16; goto done;
    }
    for (i=0;i<500;i++) {
        rc=flat_runtime_ws_server_next_peer(runtime,&queued_listener,&accepted_peer_id);
        if (rc==1) break;
        if (rc<0) { fprintf(stderr,"third next_peer failed\n"); rc=17; goto done; }
        test_pause();
    }
    if (rc!=1 || queued_listener!=listener_id || !accepted_peer_id) {
        fprintf(stderr,"third peer was not accepted\n"); rc=18; goto done;
    }
    /* Leave this peer open: registry destruction closes it after joining I/O.
     * Earlier peers were explicitly closed; their mutexes must remain alive
     * until registry destruction, which owns their one-time finalization. */
    if (flat_runtime_ws_server_close_listener(runtime,listener_id)!=0) {
        fprintf(stderr,"listener close failed\n"); rc=11; goto done;
    }
    rc=0;
done:
    test_close(client);
    test_close(client2);
    test_close(client3);
    if (runtime && flat_runtime_destroy(runtime)!=0) {
        fprintf(stderr,"runtime destroy failed\n"); rc=12;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc==0) puts("runtime-ws-nonblocking-accept-ok");
    return rc;
}
