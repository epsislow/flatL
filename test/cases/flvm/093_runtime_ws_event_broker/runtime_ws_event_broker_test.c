#include "flat_runtime.h"
#include "flat_runtime_ws_server.h"
#include "flat_runtime_event.h"
#include "flat_task.h"
#include "flat_value.h"
#include "flat_number.h"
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
    while (off < n) { int k = send(s, (const char *)p + off, (int)(n - off), 0); if (k <= 0) return -1; off += (size_t)k; }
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
static void test_pause(void) { struct timespec ts; ts.tv_sec=0; ts.tv_nsec=5000000L; nanosleep(&ts,NULL); }
static int test_send(TestSocket s, const unsigned char *p, size_t n) {
    size_t off = 0;
    while (off < n) { ssize_t k = send(s, p + off, n - off, 0); if (k <= 0) return -1; off += (size_t)k; }
    return 0;
}
static int test_recv(TestSocket s, char *p, size_t n) { return (int)recv(s, p, n, 0); }
#endif

static const char request[] =
    "GET /events HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
    "Connection: keep-alive, Upgrade\r\n"
    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
    "Sec-WebSocket-Version: 13\r\n\r\n";

int main(void) {
    FlatRuntime *runtime = NULL;
    uint64_t listener = 0, peer = 0, peer2 = 0, peer_source_id = 0, peer2_source_id = 0, got_listener = 0, got_peer = 0, event_peer = 0;
    uint16_t port = 0;
    TestSocket client = TEST_INVALID_SOCKET;
    struct sockaddr_in address;
    char error[256] = {0}, response[1024];
    unsigned char frames[16], text_frame[11], short_frame[8], pong[16];
    FlatWsServerFrameEvent event;
    FlatWsServerMessage message;
    FlatCollectionPool *event_coll = NULL;
    FlatStringPool *event_pool = NULL;
    FlatEventSubscriptionId open_sub = 0, receive_sub = 0, close_sub = 0, error_sub = 0;
    FlatValue broker_value, broker_field;
    size_t i;
    int n, rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2,2), &wsa) != 0) return 2;
#endif
    memset(&event, 0, sizeof event);
    memset(&message, 0, sizeof message);
    memset(&broker_value, 0, sizeof broker_value);
    memset(&broker_field, 0, sizeof broker_field);
    runtime = flat_runtime_create(NULL);
    event_coll = flat_coll_create();
    event_pool = flat_pool_create();
    if (!runtime || !event_coll || !event_pool) { rc = 3; goto done; }
    if (flat_runtime_ws_server_listen(runtime, "127.0.0.1", 0, 8,
            &listener, &port, error, sizeof error) != 0 || !port) goto done;
    memset(&address, 0, sizeof address);
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (client == TEST_INVALID_SOCKET ||
        connect(client, (struct sockaddr *)&address, sizeof address) != 0 ||
        test_send(client, (const unsigned char *)request, sizeof request - 1) != 0) goto done;
    for (i = 0; i < 1000; ++i) {
        int q = flat_runtime_ws_server_next_peer_ex(runtime, &got_listener, &got_peer, &peer_source_id);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 1000 || got_listener != listener || !got_peer) goto done;
    peer = got_peer;
    if (!peer_source_id || flat_runtime_ws_server_peer_source_id(runtime, peer, &got_peer) != 0 ||
        got_peer != peer_source_id) goto done;
    n = test_recv(client, response, sizeof response - 1);
    if (n <= 0) goto done;
    response[n] = '\0';
    if (!strstr(response, "HTTP/1.1 101 Switching Protocols")) goto done;

    /* The scheduler-side bridge publishes OPEN before FlatL subscribes; the
     * generic socket broker must retain and replay the one-shot notification. */
    {
        uint64_t quanta = 0;
        /* A listener-level connection notification is queued before the peer
         * OPEN notification; advance both scheduler-side broker records. */
        if (flat_runtime_schedule(runtime, 100, 1, &quanta) != 0 ||
            flat_runtime_schedule(runtime, 100, 1, &quanta) != 0 ||
            flat_runtime_event_subscribe(runtime, peer_source_id, "socket", "open", &open_sub) != 0 ||
            flat_runtime_event_subscribe(runtime, peer_source_id, "socket", "receive", &receive_sub) != 0 ||
            flat_runtime_event_subscribe(runtime, peer_source_id, "socket", "close", &close_sub) != 0 ||
            flat_runtime_event_next(runtime, open_sub, event_coll, event_pool, NULL, &broker_value) != 1 ||
            broker_value.tag != VAL_NULL) goto done;
        flat_value_release(event_coll, event_pool, &broker_value);
        memset(&broker_value, 0, sizeof broker_value);
    }

    /* A masked TEXT frame, deliberately delivered one byte at a time. */
    text_frame[0] = 0x81; text_frame[1] = 0x85;
    text_frame[2] = 0x11; text_frame[3] = 0x22;
    text_frame[4] = 0x33; text_frame[5] = 0x44;
    text_frame[6] = (unsigned char)('h' ^ 0x11);
    text_frame[7] = (unsigned char)('e' ^ 0x22);
    text_frame[8] = (unsigned char)('l' ^ 0x33);
    text_frame[9] = (unsigned char)('l' ^ 0x44);
    text_frame[10] = (unsigned char)('o' ^ 0x11);
    for (i = 0; i < sizeof text_frame; ++i) {
        if (test_send(client, text_frame + i, 1) != 0) goto done;
        test_pause();
    }
    for (i = 0; i < 1000; ++i) {
        int q = flat_runtime_ws_server_next_event(runtime, &event_peer, &event);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 1000 || event_peer != peer || event.opcode != FLAT_WS_SERVER_TEXT ||
        event.length != 5 || memcmp(event.data, "hello", 5) != 0) {
        fprintf(stderr, "TEXT event mismatch\n"); goto done;
    }
    flat_ws_server_frame_event_free(&event);

    /* The same completed data message is also published as the shared socket
     * receive payload: { opcode: TEXT, data: "hello" }. */
    for (i = 0; i < 1000; ++i) {
        uint64_t quanta = 0;
        int q = flat_runtime_event_next(runtime, receive_sub, event_coll, event_pool, NULL, &broker_value);
        if (q == 1) break;
        if (q < 0 || flat_runtime_schedule(runtime, 100, 1, &quanta) != 0) goto done;
        test_pause();
    }
    if (i == 1000 || broker_value.tag != VAL_OBJECT ||
        flat_obj_get(event_coll, broker_value.u.coll_id, "opcode", &broker_field) != 0 ||
        broker_field.tag != VAL_NUMBER || flat_number_as_f64(&broker_field) != FLAT_WS_SERVER_TEXT) goto done;
    flat_value_release(event_coll, event_pool, &broker_field);
    memset(&broker_field, 0, sizeof broker_field);
    if (flat_obj_get(event_coll, broker_value.u.coll_id, "data", &broker_field) != 0 ||
        broker_field.tag != VAL_STR_REF) goto done;
    {
        size_t length = 0;
        const unsigned char *bytes = flat_pool_read(event_pool, broker_field.u.ref_id, &length);
        if (!bytes || length != 5 || memcmp(bytes, "hello", 5) != 0) goto done;
    }
    flat_value_release(event_coll, event_pool, &broker_field);
    memset(&broker_field, 0, sizeof broker_field);
    flat_value_release(event_coll, event_pool, &broker_value);
    memset(&broker_value, 0, sizeof broker_value);

    /* PING remains visible to the host, while the I/O service queues PONG. */
    frames[0] = 0x89; frames[1] = 0x81;
    frames[2] = 0xaa; frames[3] = 0xbb; frames[4] = 0xcc; frames[5] = 0xdd;
    frames[6] = (unsigned char)('p' ^ 0xaa);
    if (test_send(client, frames, 7) != 0) goto done;
    for (i = 0; i < 1000; ++i) {
        int q = flat_runtime_ws_server_next_event(runtime, &event_peer, &event);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 1000 || event_peer != peer || event.opcode != FLAT_WS_SERVER_PING ||
        event.length != 1 || event.data[0] != 'p') {
        fprintf(stderr, "PING event mismatch\n"); goto done;
    }
    flat_ws_server_frame_event_free(&event);
    n = test_recv(client, (char *)pong, sizeof pong);
    if (n != 3 || pong[0] != 0x8a || pong[1] != 1 || pong[2] != 'p') {
        fprintf(stderr, "automatic PONG response mismatch\n"); goto done;
    }

    /* The compatibility receive API consumes the same runtime queue. */
    short_frame[0] = 0x81; short_frame[1] = 0x82;
    short_frame[2] = 0x01; short_frame[3] = 0x02;
    short_frame[4] = 0x03; short_frame[5] = 0x04;
    short_frame[6] = (unsigned char)('o' ^ 0x01);
    short_frame[7] = (unsigned char)('k' ^ 0x02);
    if (test_send(client, short_frame, sizeof short_frame) != 0 ||
        flat_runtime_ws_server_receive(runtime, peer, 1000, 1024,
            &message, error, sizeof error) != 0 ||
        message.opcode != FLAT_WS_SERVER_TEXT || message.length != 2 ||
        memcmp(message.data, "ok", 2) != 0) {
        fprintf(stderr, "compatibility receive queue mismatch: %s\n", error); goto done;
    }
    flat_ws_server_message_free(&message);

    /* Legacy receive ignores the already-answered PING event and still times out. */
    frames[0] = 0x89; frames[1] = 0x81;
    frames[2] = 0x10; frames[3] = 0x20; frames[4] = 0x30; frames[5] = 0x40;
    frames[6] = (unsigned char)('q' ^ 0x10);
    if (test_send(client, frames, 7) != 0 ||
        flat_runtime_ws_server_receive(runtime, peer, 50, 1024,
            &message, error, sizeof error) != 1) goto done;
    n = test_recv(client, (char *)pong, sizeof pong);
    if (n != 3 || pong[0] != 0x8a || pong[1] != 1 || pong[2] != 'q') {
        fprintf(stderr, "compatibility PONG response mismatch\n"); goto done;
    }
    if (flat_runtime_ws_server_close_peer(runtime, peer) != 0) goto done;
    peer = 0;
    for (i = 0; i < 1000; ++i) {
        uint64_t quanta = 0;
        int q = flat_runtime_event_next(runtime, close_sub, event_coll, event_pool, NULL, &broker_value);
        if (q == 1) break;
        if (q < 0 || flat_runtime_schedule(runtime, 100, 1, &quanta) != 0) goto done;
        test_pause();
    }
    if (i == 1000 || broker_value.tag != VAL_NULL) goto done;
    flat_value_release(event_coll, event_pool, &broker_value);
    memset(&broker_value, 0, sizeof broker_value);
    if (flat_runtime_event_unsubscribe(runtime, open_sub) != 0 ||
        flat_runtime_event_unsubscribe(runtime, receive_sub) != 0 ||
        flat_runtime_event_unsubscribe(runtime, close_sub) != 0) goto done;
    open_sub = receive_sub = close_sub = 0;
    test_close(client);
    client = TEST_INVALID_SOCKET;
    /* A malformed unmasked client frame produces ERROR followed by CLOSE. */
    client = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (client == TEST_INVALID_SOCKET ||
        connect(client, (struct sockaddr *)&address, sizeof address) != 0 ||
        test_send(client, (const unsigned char *)request, sizeof request - 1) != 0) goto done;
    for (i = 0; i < 1000; ++i) {
        int q = flat_runtime_ws_server_next_peer_ex(runtime, &got_listener, &got_peer, &peer2_source_id);
        if (q == 1) break;
        if (q < 0) goto done;
        test_pause();
    }
    if (i == 1000 || got_listener != listener || !got_peer) goto done;
    peer2 = got_peer;
    if (!peer2_source_id || peer2_source_id == peer_source_id ||
        flat_runtime_ws_server_peer_source_id(runtime, peer2, &got_peer) != 0 ||
        got_peer != peer2_source_id) goto done;
    n = test_recv(client, response, sizeof response);
    if (n <= 0) goto done;
    {
        uint64_t quanta = 0;
        if (flat_runtime_schedule(runtime, 100, 1, &quanta) != 0 ||
            flat_runtime_event_subscribe(runtime, peer2_source_id, "socket", "error", &error_sub) != 0 ||
            flat_runtime_event_subscribe(runtime, peer2_source_id, "socket", "close", &close_sub) != 0) goto done;
    }
    {
        const unsigned char invalid_unmasked_text[] = {0x81, 0x01, 'x'};
        if (test_send(client, invalid_unmasked_text, sizeof invalid_unmasked_text) != 0) goto done;
    }
    for (i = 0; i < 1000; ++i) {
        uint64_t quanta = 0;
        int q = flat_runtime_event_next(runtime, error_sub, event_coll, event_pool, NULL, &broker_value);
        if (q == 1) break;
        if (q < 0 || flat_runtime_schedule(runtime, 100, 1, &quanta) != 0) goto done;
        test_pause();
    }
    if (i == 1000 || broker_value.tag != VAL_STR_REF) goto done;
    {
        size_t length = 0;
        const unsigned char *bytes = flat_pool_read(event_pool, broker_value.u.ref_id, &length);
        static const char expected[] = "WebSocket peer transport or protocol error";
        if (!bytes || length != sizeof expected - 1 || memcmp(bytes, expected, length) != 0) goto done;
    }
    flat_value_release(event_coll, event_pool, &broker_value);
    memset(&broker_value, 0, sizeof broker_value);
    for (i = 0; i < 1000; ++i) {
        uint64_t quanta = 0;
        int q = flat_runtime_event_next(runtime, close_sub, event_coll, event_pool, NULL, &broker_value);
        if (q == 1) break;
        if (q < 0 || flat_runtime_schedule(runtime, 100, 1, &quanta) != 0) goto done;
        test_pause();
    }
    if (i == 1000 || broker_value.tag != VAL_NULL) goto done;
    flat_value_release(event_coll, event_pool, &broker_value);
    memset(&broker_value, 0, sizeof broker_value);
    if (flat_runtime_event_unsubscribe(runtime, error_sub) != 0 ||
        flat_runtime_event_unsubscribe(runtime, close_sub) != 0) goto done;
    error_sub = close_sub = 0;
    test_close(client);
    client = TEST_INVALID_SOCKET;
    peer2 = 0;
    if (flat_runtime_ws_server_close_listener(runtime, listener) != 0) goto done;
    listener = 0;
    rc = 0;
done:
    flat_ws_server_frame_event_free(&event);
    flat_ws_server_message_free(&message);
    flat_value_release(event_coll, event_pool, &broker_field);
    flat_value_release(event_coll, event_pool, &broker_value);
    if (runtime) {
        if (peer) (void)flat_runtime_ws_server_close_peer(runtime, peer);
        if (peer2) (void)flat_runtime_ws_server_close_peer(runtime, peer2);
        if (listener) (void)flat_runtime_ws_server_close_listener(runtime, listener);
        if (open_sub) (void)flat_runtime_event_unsubscribe(runtime, open_sub);
        if (receive_sub) (void)flat_runtime_event_unsubscribe(runtime, receive_sub);
        if (close_sub) (void)flat_runtime_event_unsubscribe(runtime, close_sub);
        if (error_sub) (void)flat_runtime_event_unsubscribe(runtime, error_sub);
    }
    test_close(client);
    if (runtime && flat_runtime_destroy(runtime) != 0) {
        fprintf(stderr, "runtime destroy failed\n"); rc = 9;
    }
    if (event_coll) flat_coll_destroy(event_coll);
    if (event_pool) flat_pool_destroy(event_pool);
#ifdef _WIN32
    WSACleanup();
#endif
    if (rc == 0) puts("runtime-ws-event-broker-ok");
    return rc;
}
