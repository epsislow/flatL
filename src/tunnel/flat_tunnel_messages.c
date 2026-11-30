#include "flat_tunnel_messages.h"
#include "flat_tunnel_session.h"

#include <string.h>

static void put16(unsigned char *p, uint16_t v) {
    p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v;
}
static void put32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}
static void put64(unsigned char *p, uint64_t v) {
    put32(p, (uint32_t)(v >> 32)); put32(p + 4, (uint32_t)v);
}
static uint16_t get16(const unsigned char *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t get32(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}
static uint64_t get64(const unsigned char *p) {
    return ((uint64_t)get32(p) << 32) | get32(p + 4);
}
static int host_valid(const unsigned char *p, uint16_t n, int allow_empty) {
    uint16_t i, label_start = 0;
    int ipv6 = 0, bracketed = 0;
    if ((!p && n) || n > FLAT_TUNNEL_HOST_MAX || (!allow_empty && n == 0))
        return 0;
    if (n == 0) return allow_empty;
    if (p[0] == '[') {
        if (n < 4 || p[n - 1] != ']') return 0;
        ipv6 = 1;
        bracketed = 1;
    } else {
        if (p[n - 1] == ']') return 0;
        for (i = 0; i < n; ++i) if (p[i] == ':') ipv6 = 1;
    }
    if (ipv6) {
        uint16_t begin = bracketed ? 1u : 0u;
        uint16_t finish = bracketed ? (uint16_t)(n - 1u) : n;
        int colon_seen = 0;
        for (i = begin; i < finish; ++i) {
            unsigned char c = p[i];
            if (c == ':') { colon_seen = 1; continue; }
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                (c >= 'A' && c <= 'F')) continue;
            return 0;
        }
        return colon_seen;
    }
    for (i = 0; i < n; ++i) {
        unsigned char c = p[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9')) continue;
        if (c == '.') {
            if (i == label_start || p[i - 1] == '-') return 0;
            if (i - label_start > 63) return 0;
            label_start = (uint16_t)(i + 1u);
            continue;
        }
        if (c == '-') {
            if (i == label_start) return 0;
            continue;
        }
        return 0;
    }
    if (label_start == n && p[n - 1] == '.') return 1;
    if (label_start >= n || p[n - 1] == '-') return 0;
    return n - label_start <= 63;
}
static int error_valid(const unsigned char *p, uint16_t n, uint16_t status) {
    if (n > FLAT_TUNNEL_ERROR_MAX || (!p && n)) return 0;
    return status == 0 ? n == 0 : n != 0;
}
static int result_valid(uint16_t status, uint16_t port,
                        const unsigned char *error, uint16_t error_length) {
    if (!error_valid(error, error_length, status)) return 0;
    return status == 0 ? port != 0 : port == 0;
}
static int channel_valid(uint8_t type, uint32_t id) {
    switch (type) {
        case FLAT_TUNNEL_HELLO: case FLAT_TUNNEL_HELLO_ACK:
        case FLAT_TUNNEL_AUTH: case FLAT_TUNNEL_AUTH_OK:
        case FLAT_TUNNEL_AUTH_ERROR:
        case FLAT_TUNNEL_PING: case FLAT_TUNNEL_PONG:
            return id == FLAT_TUNNEL_CHANNEL_CONTROL;
        case FLAT_TUNNEL_TCP_OPEN: case FLAT_TUNNEL_TCP_OPENED:
        case FLAT_TUNNEL_TCP_DATA: case FLAT_TUNNEL_TCP_SHUTDOWN_WRITE:
        case FLAT_TUNNEL_TCP_CLOSE: case FLAT_TUNNEL_TCP_LISTEN:
        case FLAT_TUNNEL_TCP_LISTENED: case FLAT_TUNNEL_TCP_ACCEPTED:
        case FLAT_TUNNEL_TCP_STOP_LISTENER: case FLAT_TUNNEL_UDP_BIND:
        case FLAT_TUNNEL_UDP_BOUND: case FLAT_TUNNEL_UDP_DATAGRAM:
        case FLAT_TUNNEL_UDP_CLOSE:
            return id != 0;
        case FLAT_TUNNEL_WINDOW_UPDATE: case FLAT_TUNNEL_ERROR:
            return 1;
        default: return 0;
    }
}

static int payload_size(const FlatTunnelMessage *m, size_t *n) {
    size_t size = 0;
    if (!m || !n || !flat_tunnel_frame_type_valid(m->type) ||
        !channel_valid(m->type, m->channel_id)) return -1;
    switch (m->type) {
        case FLAT_TUNNEL_HELLO:
            if (!m->min_version || m->min_version > m->max_version) return -1;
            size = 4;
            break;
        case FLAT_TUNNEL_HELLO_ACK:
            if (m->selected_version != FLAT_TUNNEL_PROTOCOL_VERSION) return -1;
            size = 2;
            break;
        case FLAT_TUNNEL_AUTH:
            if (!m->data || m->data_length == 0 ||
                m->data_length > FLAT_TUNNEL_AUTH_TOKEN_MAX) return -1;
            size = 2u + m->data_length; break;
        case FLAT_TUNNEL_AUTH_OK: size = 0; break;
        case FLAT_TUNNEL_AUTH_ERROR: case FLAT_TUNNEL_ERROR:
            if (!error_valid(m->error, m->error_length, m->status)) return -1;
            size = 4u + m->error_length; break;
        case FLAT_TUNNEL_PING: case FLAT_TUNNEL_PONG: size = 8; break;
        case FLAT_TUNNEL_TCP_OPEN:
            if (!host_valid(m->host, m->host_length, 0) || !m->port) return -1;
            size = 4u + m->host_length; break;
        case FLAT_TUNNEL_TCP_LISTEN:
            if (!host_valid(m->host, m->host_length, 1) || !m->backlog) return -1;
            size = 6u + m->host_length; break;
        case FLAT_TUNNEL_TCP_OPENED: case FLAT_TUNNEL_TCP_LISTENED:
        case FLAT_TUNNEL_UDP_BOUND:
            if (!result_valid(m->status, m->port, m->error, m->error_length))
                return -1;
            size = 6u + m->error_length; break;
        case FLAT_TUNNEL_TCP_ACCEPTED:
            if (!m->related_channel_id || m->related_channel_id == m->channel_id ||
                !host_valid(m->host, m->host_length, 0) || !m->port) return -1;
            size = 8u + m->host_length; break;
        case FLAT_TUNNEL_TCP_DATA:
            if (!m->data || !m->data_length || m->data_length > FLAT_TUNNEL_MAX_PAYLOAD) return -1;
            size = m->data_length; break;
        case FLAT_TUNNEL_TCP_SHUTDOWN_WRITE: case FLAT_TUNNEL_TCP_CLOSE:
        case FLAT_TUNNEL_TCP_STOP_LISTENER: case FLAT_TUNNEL_UDP_CLOSE:
            size = 0; break;
        case FLAT_TUNNEL_UDP_BIND:
            if (!host_valid(m->host, m->host_length, 1)) return -1;
            size = 4u + m->host_length; break;
        case FLAT_TUNNEL_UDP_DATAGRAM:
            if (!host_valid(m->host, m->host_length, 0) || !m->port ||
                m->data_length > FLAT_TUNNEL_UDP_DATAGRAM_MAX ||
                (!m->data && m->data_length)) return -1;
            size = 6u + m->host_length + m->data_length; break;
        case FLAT_TUNNEL_WINDOW_UPDATE:
            if (!m->credit) return -1;
            size = 4; break;
        default: return -1;
    }
    if (size > FLAT_TUNNEL_MAX_PAYLOAD) return -1;
    *n = size; return 0;
}

int flat_tunnel_message_encode(const FlatTunnelMessage *m,
                               unsigned char *output, size_t capacity,
                               size_t *out_length) {
    unsigned char *p;
    size_t n, total;
    FlatTunnelFrame frame;
    if (out_length) *out_length = 0;
    if (!m || !output || !out_length || payload_size(m, &n) != 0) return -1;
    total = FLAT_TUNNEL_HEADER_SIZE + n;
    if (capacity < total) return -1;
    p = output + FLAT_TUNNEL_HEADER_SIZE;
    switch (m->type) {
        case FLAT_TUNNEL_HELLO:
            put16(p, m->min_version); put16(p + 2, m->max_version); break;
        case FLAT_TUNNEL_HELLO_ACK:
            put16(p, m->selected_version); break;
        case FLAT_TUNNEL_AUTH:
            put16(p, (uint16_t)m->data_length); memcpy(p + 2, m->data, m->data_length); break;
        case FLAT_TUNNEL_AUTH_ERROR: case FLAT_TUNNEL_ERROR:
            put16(p, m->status); put16(p + 2, m->error_length);
            if (m->error_length) memcpy(p + 4, m->error, m->error_length);
            break;
        case FLAT_TUNNEL_PING: case FLAT_TUNNEL_PONG: put64(p, m->nonce); break;
        case FLAT_TUNNEL_TCP_OPEN:
            put16(p, m->host_length); memcpy(p + 2, m->host, m->host_length);
            put16(p + 2 + m->host_length, m->port); break;
        case FLAT_TUNNEL_TCP_LISTEN:
            put16(p, m->host_length); if (m->host_length) memcpy(p + 2, m->host, m->host_length);
            put16(p + 2 + m->host_length, m->port); put16(p + 4 + m->host_length, m->backlog); break;
        case FLAT_TUNNEL_TCP_OPENED: case FLAT_TUNNEL_TCP_LISTENED: case FLAT_TUNNEL_UDP_BOUND:
            put16(p, m->status); put16(p + 2, m->port); put16(p + 4, m->error_length);
            if (m->error_length) memcpy(p + 6, m->error, m->error_length);
            break;
        case FLAT_TUNNEL_TCP_ACCEPTED:
            put32(p, m->related_channel_id); put16(p + 4, m->host_length);
            memcpy(p + 6, m->host, m->host_length); put16(p + 6 + m->host_length, m->port); break;
        case FLAT_TUNNEL_TCP_DATA:
            memcpy(p, m->data, m->data_length); break;
        case FLAT_TUNNEL_UDP_BIND:
            put16(p, m->host_length); if (m->host_length) memcpy(p + 2, m->host, m->host_length);
            put16(p + 2 + m->host_length, m->port); break;
        case FLAT_TUNNEL_UDP_DATAGRAM:
            put16(p, m->host_length); memcpy(p + 2, m->host, m->host_length);
            put16(p + 2 + m->host_length, m->port);
            put16(p + 4 + m->host_length, (uint16_t)m->data_length);
            if (m->data_length) memcpy(p + 6 + m->host_length, m->data, m->data_length);
            break;
        case FLAT_TUNNEL_WINDOW_UPDATE: put32(p, m->credit); break;
        default: break;
    }
    memset(&frame, 0, sizeof frame); frame.version = FLAT_TUNNEL_PROTOCOL_VERSION;
    frame.type = m->type; frame.channel_id = m->channel_id;
    frame.payload = n ? p : NULL; frame.payload_length = (uint32_t)n;
    return flat_tunnel_frame_encode(&frame, output, capacity, out_length);
}

int flat_tunnel_message_decode(const FlatTunnelFrame *f, FlatTunnelMessage *m) {
    const unsigned char *p;
    uint32_t n;
    uint16_t a, b;

    if (m) memset(m, 0, sizeof *m);
    if (!f || !m || f->version != FLAT_TUNNEL_PROTOCOL_VERSION || f->flags ||
        f->payload_length > FLAT_TUNNEL_MAX_PAYLOAD ||
        !channel_valid(f->type, f->channel_id) ||
        (f->payload_length && !f->payload)) return -1;
    p = f->payload;
    n = f->payload_length;
    m->type = f->type;
    m->channel_id = f->channel_id;

    switch (f->type) {
        case FLAT_TUNNEL_HELLO:
            if (n != 4) return -1;
            m->min_version = get16(p);
            m->max_version = get16(p + 2);
            if (!m->min_version || m->min_version > m->max_version) return -1;
            break;
        case FLAT_TUNNEL_HELLO_ACK:
            if (n != 2) return -1;
            m->selected_version = get16(p);
            if (m->selected_version != FLAT_TUNNEL_PROTOCOL_VERSION) return -1;
            break;
        case FLAT_TUNNEL_AUTH:
            if (n < 3) return -1;
            a = get16(p);
            if (!a || a > FLAT_TUNNEL_AUTH_TOKEN_MAX || n != (uint32_t)a + 2u)
                return -1;
            m->data = p + 2;
            m->data_length = a;
            break;
        case FLAT_TUNNEL_AUTH_OK:
            if (n != 0) return -1;
            break;
        case FLAT_TUNNEL_AUTH_ERROR:
        case FLAT_TUNNEL_ERROR:
            if (n < 4) return -1;
            m->status = get16(p);
            a = get16(p + 2);
            if (n != (uint32_t)a + 4u || !error_valid(p + 4, a, m->status))
                return -1;
            m->error = a ? p + 4 : NULL;
            m->error_length = a;
            break;
        case FLAT_TUNNEL_PING:
        case FLAT_TUNNEL_PONG:
            if (n != 8) return -1;
            m->nonce = get64(p);
            break;
        case FLAT_TUNNEL_TCP_OPEN:
        case FLAT_TUNNEL_TCP_LISTEN:
        case FLAT_TUNNEL_UDP_BIND: {
            uint32_t tail = f->type == FLAT_TUNNEL_TCP_LISTEN ? 6u : 4u;
            if (n < tail) return -1;
            a = get16(p);
            if (a > FLAT_TUNNEL_HOST_MAX || n < (uint32_t)a + tail)
                return -1;
            m->host = a ? p + 2 : NULL;
            m->host_length = a;
            if (!host_valid(m->host, a, f->type != FLAT_TUNNEL_TCP_OPEN))
                return -1;
            m->port = get16(p + 2 + a);
            if (f->type == FLAT_TUNNEL_TCP_OPEN && !m->port) return -1;
            if (f->type == FLAT_TUNNEL_TCP_LISTEN) {
                m->backlog = get16(p + 4 + a);
                if (!m->backlog) return -1;
            }
            if (n != (uint32_t)a + tail) return -1;
            break;
        }
        case FLAT_TUNNEL_TCP_OPENED:
        case FLAT_TUNNEL_TCP_LISTENED:
        case FLAT_TUNNEL_UDP_BOUND:
            if (n < 6) return -1;
            m->status = get16(p);
            m->port = get16(p + 2);
            a = get16(p + 4);
            if (n != (uint32_t)a + 6u ||
                !result_valid(m->status, m->port, p + 6, a)) return -1;
            m->error = a ? p + 6 : NULL;
            m->error_length = a;
            break;
        case FLAT_TUNNEL_TCP_ACCEPTED:
            if (n < 8) return -1;
            m->related_channel_id = get32(p);
            a = get16(p + 4);
            if (!m->related_channel_id || m->related_channel_id == f->channel_id ||
                a > FLAT_TUNNEL_HOST_MAX || n != (uint32_t)a + 8u) return -1;
            m->host = p + 6;
            m->host_length = a;
            m->port = get16(p + 6 + a);
            if (!host_valid(m->host, a, 0) || !m->port) return -1;
            break;
        case FLAT_TUNNEL_TCP_DATA:
            if (!n) return -1;
            m->data = p;
            m->data_length = n;
            break;
        case FLAT_TUNNEL_TCP_SHUTDOWN_WRITE:
        case FLAT_TUNNEL_TCP_CLOSE:
        case FLAT_TUNNEL_TCP_STOP_LISTENER:
        case FLAT_TUNNEL_UDP_CLOSE:
            if (n) return -1;
            break;
        case FLAT_TUNNEL_UDP_DATAGRAM:
            if (n < 6) return -1;
            a = get16(p);
            if (!a || a > FLAT_TUNNEL_HOST_MAX || n < (uint32_t)a + 6u)
                return -1;
            m->host = p + 2;
            m->host_length = a;
            m->port = get16(p + 2 + a);
            b = get16(p + 4 + a);
            if (!host_valid(m->host, a, 0) || !m->port ||
                b > FLAT_TUNNEL_UDP_DATAGRAM_MAX ||
                n != (uint32_t)a + 6u + b) return -1;
            m->data = b ? p + 6 + a : NULL;
            m->data_length = b;
            break;
        case FLAT_TUNNEL_WINDOW_UPDATE:
            if (n != 4) return -1;
            m->credit = get32(p);
            if (!m->credit) return -1;
            break;
        default:
            return -1;
    }
    return 0;
}
