#include "flat_ws_server_transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t make_frame(unsigned char *out, unsigned opcode, int fin,
                         const unsigned char *payload, size_t length,
                         unsigned seed) {
    unsigned char mask[4];
    size_t h = 2, i;
    out[0] = (unsigned char)((fin ? 0x80 : 0) | opcode);
    if (length < 126) out[1] = (unsigned char)(0x80 | length);
    else if (length <= 65535) {
        out[1] = 0xfe; out[2] = (unsigned char)(length >> 8);
        out[3] = (unsigned char)length; h = 4;
    } else return 0;
    mask[0] = (unsigned char)seed; mask[1] = (unsigned char)(seed + 1);
    mask[2] = (unsigned char)(seed + 2); mask[3] = (unsigned char)(seed + 3);
    memcpy(out + h, mask, 4); h += 4;
    for (i = 0; i < length; ++i) out[h + i] = payload[i] ^ mask[i & 3];
    return h + length;
}
static int feed_bytewise(FlatWsServerFrameReader *r, const unsigned char *p,
                         size_t n, FlatWsServerFrameEvent *events, size_t cap,
                         size_t *out_count) {
    size_t i, count = 0;
    char error[128];
    for (i = 0; i < n; ++i) {
        size_t used = 0;
        FlatWsServerFrameEvent event;
        int rc = flat_ws_server_frame_reader_feed(r, p + i, 1, &used,
                                                   &event, error, sizeof error);
        if (used != 1 && rc != 1) return -1;
        if (rc < 0) { fprintf(stderr, "feed failed: %s\n", error); return -1; }
        if (rc == 1) {
            if (count >= cap) { flat_ws_server_frame_event_free(&event); return -1; }
            events[count++] = event;
        }
    }
    *out_count = count;
    return 0;
}
static int expect_invalid(const unsigned char *p, size_t n, unsigned long max) {
    FlatWsServerFrameReader *r = flat_ws_server_frame_reader_create(max);
    FlatWsServerFrameEvent event;
    size_t used = 0;
    char error[128];
    int rc;
    if (!r) return -1;
    rc = flat_ws_server_frame_reader_feed(r, p, n, &used, &event, error, sizeof error);
    flat_ws_server_frame_event_free(&event);
    flat_ws_server_frame_reader_destroy(r);
    return rc == -1 ? 0 : -1;
}
int main(void) {
    FlatWsServerFrameReader *r;
    FlatWsServerFrameEvent events[4];
    unsigned char stream[512], payload[130];
    size_t n = 0, count = 0, i, used;
    char error[128];
    int rc;
    for (i = 0; i < sizeof payload; ++i) payload[i] = (unsigned char)i;
    n += make_frame(stream + n, 1, 0, (const unsigned char *)"hel", 3, 7);
    n += make_frame(stream + n, 9, 1, (const unsigned char *)"?", 1, 11);
    n += make_frame(stream + n, 0, 1, (const unsigned char *)"lo", 2, 15);
    r = flat_ws_server_frame_reader_create(256);
    if (!r) return 2;
    if (feed_bytewise(r, stream, n, events, 4, &count) || count != 2) return 3;
    if (events[0].opcode != FLAT_WS_SERVER_PING || events[0].length != 1 || events[0].data[0] != '?') return 4;
    if (events[1].opcode != FLAT_WS_SERVER_TEXT || events[1].length != 5 || memcmp(events[1].data, "hello", 5)) return 5;
    flat_ws_server_frame_event_free(&events[0]); flat_ws_server_frame_event_free(&events[1]);
    flat_ws_server_frame_reader_destroy(r);

    /* Extended payload length and exact consumed boundary between frames. */
    n = make_frame(stream, 2, 1, payload, sizeof payload, 23);
    n += make_frame(stream + n, 10, 1, NULL, 0, 31);
    r = flat_ws_server_frame_reader_create(256);
    if (!r) return 6;
    used = 0;
    rc = flat_ws_server_frame_reader_feed(r, stream, n, &used, &events[0], error, sizeof error);
    if (rc != 1 || used != 138 || events[0].opcode != FLAT_WS_SERVER_BINARY ||
        events[0].length != sizeof payload || memcmp(events[0].data, payload, sizeof payload)) return 7;
    flat_ws_server_frame_event_free(&events[0]);
    rc = flat_ws_server_frame_reader_feed(r, stream + used, n - used, &i, &events[0], error, sizeof error);
    if (rc != 1 || i != n - used || events[0].opcode != FLAT_WS_SERVER_PONG || events[0].length != 0) return 8;
    flat_ws_server_frame_event_free(&events[0]); flat_ws_server_frame_reader_destroy(r);

    /* Unmasked frame, non-canonical extended length, invalid UTF-8 and bad continuation. */
    { const unsigned char unmasked[] = {0x81, 0x00}; if (expect_invalid(unmasked, sizeof unmasked, 256)) return 9; }
    { const unsigned char noncanonical[] = {0x82, 0xfe, 0x00, 0x01, 1,2,3,4, 0}; if (expect_invalid(noncanonical, sizeof noncanonical, 256)) return 10; }
    { const unsigned char invalid_utf8[] = {0x81, 0x81, 1,2,3,4, (unsigned char)(0xc0 ^ 1)}; if (expect_invalid(invalid_utf8, sizeof invalid_utf8, 256)) return 11; }
    { const unsigned char bad_cont[] = {0x80, 0x80, 1,2,3,4}; if (expect_invalid(bad_cont, sizeof bad_cont, 256)) return 12; }
    { const unsigned char oversized[] = {0x82, 0x82, 1,2,3,4, 0,0}; if (expect_invalid(oversized, sizeof oversized, 1)) return 13; }
    { const unsigned char fragmented_control[] = {0x09, 0x80, 1,2,3,4}; if (expect_invalid(fragmented_control, sizeof fragmented_control, 256)) return 14; }
    puts("websocket-server-incremental-frames-ok");
    return 0;
}
