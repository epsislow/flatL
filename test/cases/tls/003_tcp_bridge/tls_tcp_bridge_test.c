#include "flat_tls_tcp_bridge.h"
#include <stdio.h>
#include <string.h>

typedef struct Probe Probe;
struct Probe {
    FlatTlsTcpBridge *peer;
    unsigned char wire[131072];
    size_t wire_length;
    char plain[128];
    size_t plain_length;
    unsigned ready_calls;
};
static int enqueue(void *opaque, const void *data, size_t n) {
    Probe *p = (Probe *)opaque;
    if (!data || !n || n > sizeof p->wire - p->wire_length) return -1;
    memcpy(p->wire + p->wire_length, data, n); p->wire_length += n; return 0;
}
static int deliver(void *opaque, const void *data, size_t n) {
    Probe *p = (Probe *)opaque;
    if (!data || n > sizeof p->plain - p->plain_length) return -1;
    memcpy(p->plain + p->plain_length, data, n); p->plain_length += n; return 0;
}
static int ready(void *opaque) { ((Probe *)opaque)->ready_calls++; return 0; }
static int transfer(Probe *from) {
    unsigned char copy[131072]; size_t n = from->wire_length;
    if (!n) return 0;
    memcpy(copy, from->wire, n); from->wire_length = 0;
    return flat_tls_tcp_bridge_receive(from->peer, copy, n) < 0 ? -1 : 0;
}
int main(int argc, char **argv) {
    FlatTlsContext *cc = NULL, *sc = NULL;
    FlatTlsStream *cs = NULL, *ss = NULL;
    FlatTlsTcpBridge *cb = NULL, *sb = NULL;
    Probe cp = {0}, sp = {0};
    unsigned i; size_t accepted = 0; FlatTlsResult wr; int rc = 1;
    if (argc != 3) return 2;
    cc = flat_tls_client_context_create(0, NULL);
    sc = flat_tls_server_context_create(argv[1], argv[2], 0, NULL);
    if (!cc || !sc) goto done;
    cs = flat_tls_stream_create(cc, FLAT_TLS_CLIENT, "localhost", 65536, 65536);
    ss = flat_tls_stream_create(sc, FLAT_TLS_SERVER, NULL, 65536, 65536);
    if (!cs || !ss) goto done;
    cb = flat_tls_tcp_bridge_create_ex(cs, enqueue, deliver, ready, &cp, 65536);
    sb = flat_tls_tcp_bridge_create_ex(ss, enqueue, deliver, ready, &sp, 65536);
    if (!cb || !sb) goto done;
    cp.peer = sb; sp.peer = cb;
    for (i = 0; i < 100 && (!flat_tls_tcp_bridge_is_open(cb) || !flat_tls_tcp_bridge_is_open(sb)); ++i) {
        if (flat_tls_tcp_bridge_pump(cb) == FLAT_TLS_ERROR || transfer(&cp) != 0 ||
            flat_tls_tcp_bridge_pump(sb) == FLAT_TLS_ERROR || transfer(&sp) != 0) goto done;
    }
    if (!flat_tls_tcp_bridge_is_open(cb) || !flat_tls_tcp_bridge_is_open(sb) ||
        cp.ready_calls != 1 || sp.ready_calls != 1) goto done;
    wr = flat_tls_tcp_bridge_send(cb, "hello", 5, &accepted);
    if (wr == FLAT_TLS_ERROR || accepted != 5 || transfer(&cp) != 0 ||
        flat_tls_tcp_bridge_pump(sb) == FLAT_TLS_ERROR || sp.plain_length != 5 ||
        memcmp(sp.plain, "hello", 5) != 0) goto done;
    if (cp.ready_calls != 1 || sp.ready_calls != 1) goto done;
    rc = 0; puts("TLS TCP bridge automatic handshake gate and plaintext exchange: PASS");
done:
    flat_tls_tcp_bridge_destroy(cb); flat_tls_tcp_bridge_destroy(sb);
    flat_tls_stream_destroy(cs); flat_tls_stream_destroy(ss);
    flat_tls_context_destroy(cc); flat_tls_context_destroy(sc);
    return rc;
}
