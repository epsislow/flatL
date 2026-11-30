#include "flat_tunnel_ws_adapter.h"
#include "flat_tunnel_protocol.h"
#include "flat_tunnel_session.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#define CAPTURE_COUNT 8
#define CAPTURE_SIZE 256

typedef struct Mock {
    unsigned char sent[CAPTURE_COUNT][CAPTURE_SIZE];
    size_t sent_length[CAPTURE_COUNT];
    size_t sent_count;
    int send_fail_at;
    int close_count;
    int ready_count;
    int error_count;
    int closed_count;
    int message_count;
    int pong_count;
    int last_error;
    char last_error_message[128];
    uint64_t last_pong;
    uint8_t last_message_type;
    uint32_t last_message_channel;
} Mock;

static int mock_send(void *context, const unsigned char *data, size_t length) {
    Mock *mock = (Mock *)context;
    size_t slot = mock->sent_count;
    if (mock->send_fail_at >= 0 && (int)slot == mock->send_fail_at) return -1;
    if (slot >= CAPTURE_COUNT || length > CAPTURE_SIZE) return -1;
    memcpy(mock->sent[slot], data, length);
    mock->sent_length[slot] = length;
    mock->sent_count++;
    return 0;
}
static void mock_close(void *context) { ((Mock *)context)->close_count++; }
static void mock_ready(void *context) { ((Mock *)context)->ready_count++; }
static void mock_error(void *context, int code, const char *message) {
    Mock *mock = (Mock *)context;
    if (!message || !message[0]) mock->last_error = -999;
    else {
        mock->last_error = code;
        snprintf(mock->last_error_message, sizeof mock->last_error_message, "%s", message);
    }
    mock->error_count++;
}
static void mock_closed(void *context) { ((Mock *)context)->closed_count++; }
static void mock_message(void *context, const FlatTunnelMessage *message) {
    Mock *mock = (Mock *)context;
    mock->message_count++;
    mock->last_message_type = message->type;
    mock->last_message_channel = message->channel_id;
}
static void mock_pong(void *context, uint64_t nonce) {
    Mock *mock = (Mock *)context;
    mock->pong_count++;
    mock->last_pong = nonce;
}
static FlatTunnelWsAdapter *make_adapter(Mock *mock) {
    FlatTunnelWsAdapterCallbacks callbacks;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.send_binary = mock_send;
    callbacks.close_transport = mock_close;
    callbacks.on_ready = mock_ready;
    callbacks.on_message = mock_message;
    callbacks.on_error = mock_error;
    callbacks.on_closed = mock_closed;
    callbacks.on_pong = mock_pong;
    mock->send_fail_at = -1;
    return flat_tunnel_ws_adapter_create(&callbacks, mock,
                 FLAT_TUNNEL_HEADER_SIZE + 4096u);
}
static int make_wire(FlatTunnelMessage *message, unsigned char *wire,
                     size_t capacity, size_t *length) {
    return flat_tunnel_message_encode(message, wire, capacity, length);
}
static int decode_capture(Mock *mock, size_t index, FlatTunnelMessage *message) {
    FlatTunnelFrame frame;
    CHECK(index < mock->sent_count);
    CHECK(flat_tunnel_frame_decode(mock->sent[index], mock->sent_length[index], &frame) == 0);
    CHECK(flat_tunnel_message_decode(&frame, message) == 0);
    return 0;
}

static int test_handshake_send_receive_and_heartbeat(void) {
    Mock mock;
    FlatTunnelWsAdapter *adapter;
    FlatTunnelMessage message, decoded;
    unsigned char token[] = { 't', 'o', 'k', 0, 'e', 'n' };
    unsigned char inbound[256];
    size_t inbound_length = 0;
    memset(&mock, 0, sizeof mock);
    adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_NEW);
    CHECK(flat_tunnel_ws_adapter_send(adapter, &(FlatTunnelMessage){0}) == FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR);
    CHECK(flat_tunnel_ws_adapter_start(adapter, token, sizeof token) == FLAT_TUNNEL_WS_ADAPTER_OK);
    memset(token, 'x', sizeof token);
    CHECK(mock.sent_count == 1);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_HELLO_SENT);
    CHECK(decode_capture(&mock, 0, &decoded) == 0);
    CHECK(decoded.type == FLAT_TUNNEL_HELLO && decoded.min_version == 1 && decoded.max_version == 1);

    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_HELLO_ACK;
    message.selected_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    CHECK(make_wire(&message, inbound, sizeof inbound, &inbound_length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, inbound, inbound_length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(mock.sent_count == 2);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_AUTH_SENT);
    CHECK(decode_capture(&mock, 1, &decoded) == 0);
    CHECK(decoded.type == FLAT_TUNNEL_AUTH && decoded.data_length == 6);
    CHECK(decoded.data[0] == 't' && decoded.data[3] == 0 && decoded.data[5] == 'n');

    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_AUTH_OK;
    CHECK(make_wire(&message, inbound, sizeof inbound, &inbound_length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, inbound, inbound_length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED);
    CHECK(mock.ready_count == 1);

    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_PING;
    message.nonce = UINT64_C(0x1020304050607080);
    CHECK(make_wire(&message, inbound, sizeof inbound, &inbound_length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, inbound, inbound_length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(mock.sent_count == 3);
    CHECK(decode_capture(&mock, 2, &decoded) == 0);
    CHECK(decoded.type == FLAT_TUNNEL_PONG && decoded.nonce == message.nonce);

    CHECK(flat_tunnel_ws_adapter_ping(adapter, 77) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(flat_tunnel_ws_adapter_ping(adapter, 78) == FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR);
    CHECK(decode_capture(&mock, 3, &decoded) == 0);
    CHECK(decoded.type == FLAT_TUNNEL_PING && decoded.nonce == 77);
    message.type = FLAT_TUNNEL_PONG; message.nonce = 77;
    CHECK(make_wire(&message, inbound, sizeof inbound, &inbound_length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, inbound, inbound_length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(mock.pong_count == 1 && mock.last_pong == 77);

    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_TCP_OPEN;
    message.channel_id = 4; message.host = (const unsigned char *)"example.test";
    message.host_length = 12; message.port = 443;
    CHECK(flat_tunnel_ws_adapter_send(adapter, &message) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(decode_capture(&mock, 4, &decoded) == 0);
    CHECK(decoded.type == FLAT_TUNNEL_TCP_OPEN && decoded.channel_id == 4 && decoded.port == 443);

    message.type = FLAT_TUNNEL_TCP_OPENED; message.port = 50000;
    CHECK(make_wire(&message, inbound, sizeof inbound, &inbound_length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, inbound, inbound_length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(mock.message_count == 1 && mock.last_message_type == FLAT_TUNNEL_TCP_OPENED && mock.last_message_channel == 4);
    CHECK(flat_tunnel_ws_adapter_close(adapter) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(mock.close_count == 1);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_CLOSING);
    flat_tunnel_ws_adapter_transport_closed(adapter);
    flat_tunnel_ws_adapter_transport_closed(adapter);
    CHECK(mock.closed_count == 1);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_CLOSED);
    flat_tunnel_ws_adapter_destroy(adapter);
    return 0;
}

static int test_rejections_and_auth_failure(void) {
    Mock mock;
    FlatTunnelWsAdapter *adapter;
    FlatTunnelMessage message;
    unsigned char wire[256];
    size_t length = 0;
    memset(&mock, 0, sizeof mock);
    adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, 0) == FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR);
    CHECK(mock.error_count == 1 && mock.close_count == 1);
    flat_tunnel_ws_adapter_destroy(adapter);

    /* A syntactically valid FLT1 frame selecting an unsupported version is rejected. */
    memset(&mock, 0, sizeof mock); adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_start(adapter, (const unsigned char *)"secret", 6) == FLAT_TUNNEL_WS_ADAPTER_OK);
    {
        FlatTunnelFrame bad_ack;
        const unsigned char unsupported[] = { 0, 2 };
        size_t bad_length = 0;
        memset(&bad_ack, 0, sizeof bad_ack);
        bad_ack.version = FLAT_TUNNEL_PROTOCOL_VERSION;
        bad_ack.type = FLAT_TUNNEL_HELLO_ACK;
        bad_ack.channel_id = FLAT_TUNNEL_CHANNEL_CONTROL;
        bad_ack.payload = unsupported;
        bad_ack.payload_length = sizeof unsupported;
        CHECK(flat_tunnel_frame_encode(&bad_ack, wire, sizeof wire, &bad_length) == 0);
        CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, bad_length) == FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR);
        CHECK(mock.sent_count == 1 && mock.close_count == 1);
    }
    flat_tunnel_ws_adapter_destroy(adapter);

    memset(&mock, 0, sizeof mock); adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_start(adapter, (const unsigned char *)"secret", 6) == FLAT_TUNNEL_WS_ADAPTER_OK);
    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_HELLO_ACK;
    message.selected_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    CHECK(make_wire(&message, wire, sizeof wire, &length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    memset(&message, 0, sizeof message); message.type = FLAT_TUNNEL_AUTH_ERROR;
    message.status = 7; message.error = (const unsigned char *)"denied"; message.error_length = 6;
    CHECK(make_wire(&message, wire, sizeof wire, &length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, length) == FLAT_TUNNEL_WS_ADAPTER_AUTH_REJECTED);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_FAILED);
    CHECK(mock.error_count == 1 && mock.close_count == 1);
    CHECK(strstr(mock.last_error_message, "denied") != NULL);
    CHECK(flat_tunnel_ws_adapter_send(adapter, &message) == FLAT_TUNNEL_WS_ADAPTER_STATE_ERROR);
    flat_tunnel_ws_adapter_destroy(adapter);

    memset(&mock, 0, sizeof mock); adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_start(adapter, (const unsigned char *)"secret", 6) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 1, wire, length) == FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR);
    CHECK(mock.close_count == 1);
    flat_tunnel_ws_adapter_destroy(adapter);
    return 0;
}

static int test_mismatched_pong_fails_session(void) {
    Mock mock;
    FlatTunnelWsAdapter *adapter;
    FlatTunnelMessage message;
    unsigned char wire[64];
    size_t length = 0;
    memset(&mock, 0, sizeof mock);
    adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    CHECK(flat_tunnel_ws_adapter_start(adapter, (const unsigned char *)"k", 1) == FLAT_TUNNEL_WS_ADAPTER_OK);
    memset(&message, 0, sizeof message);
    message.type = FLAT_TUNNEL_HELLO_ACK;
    message.selected_version = FLAT_TUNNEL_PROTOCOL_VERSION;
    CHECK(make_wire(&message, wire, sizeof wire, &length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    message.type = FLAT_TUNNEL_AUTH_OK;
    CHECK(make_wire(&message, wire, sizeof wire, &length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, length) == FLAT_TUNNEL_WS_ADAPTER_OK);
    CHECK(flat_tunnel_ws_adapter_ping(adapter, 100) == FLAT_TUNNEL_WS_ADAPTER_OK);
    message.type = FLAT_TUNNEL_PONG;
    message.nonce = 101;
    CHECK(make_wire(&message, wire, sizeof wire, &length) == 0);
    CHECK(flat_tunnel_ws_adapter_receive(adapter, 2, wire, length) == FLAT_TUNNEL_WS_ADAPTER_PROTOCOL_ERROR);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_FAILED);
    CHECK(mock.error_count == 1 && mock.close_count == 1 && mock.pong_count == 0);
    flat_tunnel_ws_adapter_destroy(adapter);
    return 0;
}

static int test_transport_failure_and_argument_bounds(void) {
    Mock mock;
    FlatTunnelWsAdapter *adapter;
    memset(&mock, 0, sizeof mock);
    adapter = make_adapter(&mock);
    CHECK(adapter != NULL);
    mock.send_fail_at = 0;
    CHECK(flat_tunnel_ws_adapter_start(adapter, (const unsigned char *)"x", 1) == FLAT_TUNNEL_WS_ADAPTER_TRANSPORT_ERROR);
    CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_FAILED);
    CHECK(mock.close_count == 1 && mock.error_count == 1);
    flat_tunnel_ws_adapter_destroy(adapter);
    CHECK(flat_tunnel_ws_adapter_create(NULL, NULL, 64) == NULL);
    CHECK(flat_tunnel_ws_adapter_create(&(FlatTunnelWsAdapterCallbacks){0}, NULL, 64) == NULL);
    {
        FlatTunnelWsAdapterCallbacks callbacks;
        unsigned char long_token[FLAT_TUNNEL_AUTH_TOKEN_MAX];
        memset(&callbacks, 0, sizeof callbacks);
        callbacks.send_binary = mock_send;
        adapter = flat_tunnel_ws_adapter_create(&callbacks, &mock, 32);
        CHECK(adapter != NULL);
        memset(long_token, 'z', sizeof long_token);
        CHECK(flat_tunnel_ws_adapter_start(adapter, long_token, sizeof long_token) == FLAT_TUNNEL_WS_ADAPTER_INVALID);
        CHECK(mock.sent_count == 0);
        CHECK(flat_tunnel_ws_adapter_state(adapter) == FLAT_TUNNEL_WS_ADAPTER_NEW);
        flat_tunnel_ws_adapter_destroy(adapter);
    }
    return 0;
}

int main(void) {
    CHECK(test_handshake_send_receive_and_heartbeat() == 0);
    CHECK(test_rejections_and_auth_failure() == 0);
    CHECK(test_mismatched_pong_fails_session() == 0);
    CHECK(test_transport_failure_and_argument_bounds() == 0);
    puts("tunnel-ws-adapter-ok");
    return 0;
}
