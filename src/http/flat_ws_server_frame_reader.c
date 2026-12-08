#include "flat_ws_server_transport.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <limits.h>

struct FlatWsServerFrameReader {
    unsigned long max_message;
    unsigned char header[2];
    size_t header_used;
    unsigned char ext[8];
    size_t ext_need, ext_used;
    unsigned char mask[4];
    size_t mask_used;
    uint64_t frame_length, frame_used;
    unsigned char frame_opcode;
    int frame_fin;
    unsigned char *frame_data;
    size_t frame_alloc;
    int stage; /* 0=base header, 1=extended length, 2=mask, 3=payload */
    int fragmented;
    unsigned char message_opcode;
    unsigned char *message;
    size_t message_used, message_alloc;
    int failed;
};

static void reader_error(char *e, unsigned long n, const char *s) {
    if (e && n) snprintf(e, (size_t)n, "%s", s);
}
static int reader_utf8(const unsigned char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned c = s[i++], need;
        uint32_t cp;
        if (c < 0x80) continue;
        if (c >= 0xc2 && c <= 0xdf) { need = 1; cp = c & 31; }
        else if (c >= 0xe0 && c <= 0xef) { need = 2; cp = c & 15; }
        else if (c >= 0xf0 && c <= 0xf4) { need = 3; cp = c & 7; }
        else return 0;
        if (i + need > n) return 0;
        while (need--) {
            unsigned d = s[i++];
            if ((d & 0xc0) != 0x80) return 0;
            cp = (cp << 6) | (d & 63);
        }
        if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) ||
            cp < 0x80 || (cp < 0x800 && c >= 0xe0) ||
            (cp < 0x10000 && c >= 0xf0)) return 0;
    }
    return 1;
}
static int reader_close_code(unsigned c) {
    return c >= 1000 && c < 5000 && c != 1004 && c != 1005 &&
           c != 1006 && c != 1015 && !(c >= 1016 && c < 3000);
}
static int reserve_bytes(unsigned char **p, size_t *cap, size_t need,
                         size_t limit) {
    size_t next;
    unsigned char *q;
    if (need > limit) return -1;
    if (need <= *cap) return 0;
    next = *cap ? *cap : 256;
    if (next > limit) next = limit;
    while (next < need) {
        if (next > limit / 2) { next = limit; break; }
        next *= 2;
    }
    q = (unsigned char *)realloc(*p, next ? next : 1);
    if (!q) return -1;
    *p = q; *cap = next;
    return 0;
}
static void reset_frame(FlatWsServerFrameReader *r) {
    free(r->frame_data); r->frame_data = NULL; r->frame_alloc = 0;
    r->header_used = r->ext_need = r->ext_used = r->mask_used = 0;
    r->frame_length = r->frame_used = 0;
    r->frame_opcode = 0; r->frame_fin = 0; r->stage = 0;
}
static int frame_length_ready(FlatWsServerFrameReader *r, char *e, unsigned long ec);
static int frame_header_ready(FlatWsServerFrameReader *r, char *e, unsigned long ec) {
    unsigned a = r->header[0], b = r->header[1];
    unsigned len7 = b & 127;
    r->frame_fin = (a >> 7) & 1;
    r->frame_opcode = (unsigned char)(a & 15);
    if ((a & 0x70) || !(b & 0x80) ||
        !(r->frame_opcode == 0 || r->frame_opcode == 1 || r->frame_opcode == 2 ||
          r->frame_opcode == 8 || r->frame_opcode == 9 || r->frame_opcode == 10)) {
        reader_error(e, ec, "invalid RFC 6455 frame header"); return -1;
    }
    if ((r->frame_opcode & 8) && (!r->frame_fin || len7 > 125)) {
        reader_error(e, ec, "invalid WebSocket control frame"); return -1;
    }
    r->ext_need = len7 == 126 ? 2 : (len7 == 127 ? 8 : 0);
    r->frame_length = r->ext_need ? 0 : len7;
    r->stage = r->ext_need ? 1 : 2;
    if (!r->ext_need) return frame_length_ready(r, e, ec);
    return 0;
}
static int frame_length_ready(FlatWsServerFrameReader *r, char *e, unsigned long ec) {
    size_t i;
    for (i = 0; i < r->ext_need; ++i)
        r->frame_length = (r->frame_length << 8) | r->ext[i];
    if ((r->ext_need == 2 && r->frame_length < 126) ||
        (r->ext_need == 8 && (r->frame_length < 65536 || (r->ext[0] & 0x80)))) {
        reader_error(e, ec, "non-canonical WebSocket payload length"); return -1;
    }
    if ((r->frame_opcode & 8) && r->frame_length > 125) {
        reader_error(e, ec, "WebSocket control payload exceeds 125 bytes"); return -1;
    }
    if (r->frame_length > SIZE_MAX ||
        (!(r->frame_opcode & 8) && r->frame_length > r->max_message)) {
        reader_error(e, ec, "WebSocket frame exceeds configured limit"); return -1;
    }
    if (r->frame_opcode == 0) {
        if (!r->fragmented) { reader_error(e, ec, "unexpected continuation frame"); return -1; }
    } else if (!(r->frame_opcode & 8)) {
        if (r->fragmented) { reader_error(e, ec, "new data frame during fragmented message"); return -1; }
        r->message_opcode = r->frame_opcode;
    }
    if (r->frame_opcode & 8) {
        if (r->frame_length > sizeof r->mask + 125) return -1;
    } else if (r->frame_length > r->max_message - r->message_used) {
        reader_error(e, ec, "WebSocket message exceeds configured limit"); return -1;
    }
    r->stage = 2;
    return 0;
}
FlatWsServerFrameReader *flat_ws_server_frame_reader_create(unsigned long max) {
    FlatWsServerFrameReader *r;
    if (!max) return NULL;
#if ULONG_MAX > SIZE_MAX
    if (max > (unsigned long)SIZE_MAX) return NULL;
#endif
    r = (FlatWsServerFrameReader *)calloc(1, sizeof *r);
    if (r) r->max_message = max;
    return r;
}
void flat_ws_server_frame_reader_destroy(FlatWsServerFrameReader *r) {
    if (!r) return;
    free(r->frame_data); free(r->message); free(r);
}
void flat_ws_server_frame_event_free(FlatWsServerFrameEvent *e) {
    if (e) { free(e->data); memset(e, 0, sizeof *e); }
}
int flat_ws_server_frame_reader_feed(FlatWsServerFrameReader *r,
                                     const unsigned char *data, size_t length,
                                     size_t *consumed, FlatWsServerFrameEvent *out,
                                     char *error, unsigned long ec) {
    size_t pos = 0;
    if (consumed) *consumed = 0;
    if (out) memset(out, 0, sizeof *out);
    if (!r || (!data && length) || !consumed || !out || r->failed) {
        reader_error(error, ec, "invalid or failed WebSocket frame reader"); return -1;
    }
    while (pos < length || (r->stage == 3 && r->frame_length == r->frame_used)) {
        if (r->stage == 0) {
            size_t take = 2 - r->header_used;
            if (take > length - pos) take = length - pos;
            if (take) memcpy(r->header + r->header_used, data + pos, take);
            r->header_used += take; pos += take;
            if (r->header_used < 2) break;
            if (frame_header_ready(r, error, ec) != 0) goto fail;
        }
        if (r->stage == 1) {
            size_t take = r->ext_need - r->ext_used;
            if (take > length - pos) take = length - pos;
            if (take) memcpy(r->ext + r->ext_used, data + pos, take);
            r->ext_used += take; pos += take;
            if (r->ext_used < r->ext_need) break;
            if (frame_length_ready(r, error, ec) != 0) goto fail;
        } else if (r->stage == 2) {
            { size_t take = 4 - r->mask_used;
              if (take > length - pos) take = length - pos;
              if (take) memcpy(r->mask + r->mask_used, data + pos, take);
              r->mask_used += take; pos += take; }
            if (r->mask_used < 4) break;
            if (r->frame_length) {
                r->frame_data = (unsigned char *)malloc((size_t)r->frame_length);
                if (!r->frame_data) { reader_error(error, ec, "out of memory"); goto fail; }
                r->frame_alloc = (size_t)r->frame_length;
            }
            r->stage = 3;
        }
        if (r->stage == 3) {
            size_t remain = (size_t)(r->frame_length - r->frame_used);
            size_t take = remain;
            size_t i;
            if (take > length - pos) take = length - pos;
            for (i = 0; i < take; ++i)
                r->frame_data[(size_t)r->frame_used + i] = data[pos + i] ^ r->mask[(size_t)(r->frame_used + i) & 3];
            r->frame_used += take; pos += take;
            if (r->frame_used < r->frame_length) break;
            if (r->frame_opcode & 8) {
                unsigned op = r->frame_opcode;
                if (op == 8) {
                    if (r->frame_length == 1) goto protocol;
                    if (r->frame_length >= 2) {
                        unsigned code = ((unsigned)r->frame_data[0] << 8) | r->frame_data[1];
                        if (!reader_close_code(code) || !reader_utf8(r->frame_data + 2, (size_t)r->frame_length - 2)) goto protocol;
                    }
                }
                out->opcode = (FlatWsServerOpcode)op;
                out->data = r->frame_data; out->length = (unsigned long)r->frame_length;
                r->frame_data = NULL; r->frame_alloc = 0;
                reset_frame(r); *consumed = pos;
                if (error && ec) error[0] = 0;
                return 1;
            }
            if (r->frame_length) {
                size_t need = r->message_used + (size_t)r->frame_length;
                if (reserve_bytes(&r->message, &r->message_alloc, need, (size_t)r->max_message) != 0) {
                    reader_error(error, ec, "out of memory or message limit exceeded"); goto fail;
                }
                memcpy(r->message + r->message_used, r->frame_data, (size_t)r->frame_length);
                r->message_used = need;
            }
            if (!r->frame_fin) r->fragmented = 1;
            else {
                if (r->message_opcode == FLAT_WS_SERVER_TEXT && !reader_utf8(r->message, r->message_used)) goto protocol;
                out->opcode = (FlatWsServerOpcode)r->message_opcode;
                out->data = r->message; out->length = (unsigned long)r->message_used;
                r->message = NULL; r->message_used = r->message_alloc = 0;
                r->fragmented = 0; r->message_opcode = 0;
                reset_frame(r); *consumed = pos;
                if (error && ec) error[0] = 0;
                return 1;
            }
            reset_frame(r);
        }
    }
    *consumed = pos;
    if (error && ec) error[0] = 0;
    return 0;
protocol:
    reader_error(error, ec, "invalid RFC 6455 WebSocket frame or message");
    goto fail;
fail:
    r->failed = 1; *consumed = pos; return -1;
}
