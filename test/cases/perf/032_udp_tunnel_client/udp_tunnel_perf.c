#define _POSIX_C_SOURCE 200809L
#include "flat_runtime.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_tunnel_runtime_udp_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_SOCKETS 8u
#define DATAGRAMS_PER_SOCKET 1000u
#define ROUNDS 3u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "udp perf setup failed at line %d: %s\n", __LINE__, #x); goto fail; } } while (0)

typedef struct BenchState { size_t datagrams; } BenchState;
static int route(void *ctx, const char *host, uint16_t port) {
    (void)ctx; return strcmp(host, "bench.example") == 0 && port == 8053 ? 1 : 0;
}
static int send_message(void *ctx, const FlatTunnelMessage *message) {
    BenchState *state = (BenchState *)ctx;
    if (message->type == FLAT_TUNNEL_UDP_DATAGRAM) ++state->datagrams;
    return 0;
}
static double elapsed_ms(const struct timespec *a, const struct timespec *b) {
    return ((double)(b->tv_sec - a->tv_sec) * 1000.0) +
           ((double)(b->tv_nsec - a->tv_nsec) / 1000000.0);
}
static int run_case(unsigned socket_count, size_t payload_size, unsigned round,
                    double *ms_out, size_t *datagrams_out) {
    FlatRuntime *runtime = NULL;
    FlatVirtualNet *network = NULL;
    FlatRuntimeVirtualUdp *udp;
    FlatTunnelRuntimeUdpClient *client = NULL;
    FlatTunnelRuntimeUdpClientConfig config;
    FlatTunnelRuntimeUdpClientCallbacks callbacks;
    uint64_t sockets[MAX_SOCKETS] = {0}, sources[MAX_SOCKETS] = {0};
    uint16_t local_port = 0;
    BenchState state = {0};
    unsigned char *payload = NULL;
    struct timespec begin, end;
    size_t i, j, expected = (size_t)socket_count * DATAGRAMS_PER_SOCKET;
    int ok = 0;
    memset(&config, 0, sizeof config);
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.send_message = send_message;
    callbacks.route = route;
    config.max_channels = socket_count;
    config.max_pending_datagrams = expected + socket_count + 8u;
    config.max_pending_bytes = (expected + socket_count + 8u) * payload_size;
    payload = (unsigned char *)malloc(payload_size ? payload_size : 1u);
    if (!payload) goto done;
    for (i = 0; i < payload_size; ++i) payload[i] = (unsigned char)((i * 31u + round * 17u) & 0xffu);
    runtime = flat_runtime_create(NULL);
    network = flat_virtual_net_create(NULL);
    if (!runtime || !network || flat_runtime_virtual_udp_attach(runtime, network) != 0) goto done;
    udp = flat_runtime_virtual_udp_get(runtime);
    if (!udp) goto done;
    client = flat_tunnel_runtime_udp_client_create(udp, &config, &callbacks, &state);
    if (!client || flat_runtime_virtual_udp_set_remote_ops(udp,
        flat_tunnel_runtime_udp_client_ops(), client) != 0) goto done;
    for (i = 0; i < socket_count; ++i) {
        if (flat_runtime_virtual_udp_bind(udp, "local", 0, &sockets[i], &sources[i], &local_port) != 0) goto done;
        if (flat_runtime_virtual_udp_send_to(udp, sockets[i], "bench.example", 8053, payload, payload_size) != 0) goto done;
    }
    /* Acknowledge every channel before timing the steady-state send path. */
    for (i = 0; i < socket_count; ++i) {
        FlatTunnelMessage bound;
        memset(&bound, 0, sizeof bound);
        bound.type = FLAT_TUNNEL_UDP_BOUND;
        /* Channel IDs are allocated sequentially by the client in this isolated fixture. */
        bound.channel_id = UINT32_C(0x20000000) + (uint32_t)i;
        if (flat_tunnel_runtime_udp_client_message(client, &bound) != 0) goto done;
    }
    if (flat_tunnel_runtime_udp_client_poll(client, socket_count + 1u) != socket_count) goto done;
    state.datagrams = 0;
    if (clock_gettime(CLOCK_MONOTONIC, &begin) != 0) goto done;
    for (j = 0; j < DATAGRAMS_PER_SOCKET; ++j) {
        for (i = 0; i < socket_count; ++i) {
            if (flat_runtime_virtual_udp_send_to(udp, sockets[i], "bench.example", 8053,
                                                  payload, payload_size) != 0) goto done;
        }
        if (flat_tunnel_runtime_udp_client_poll(client, socket_count) != socket_count) goto done;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) goto done;
    if (state.datagrams != expected) goto done;
    *ms_out = elapsed_ms(&begin, &end);
    *datagrams_out = state.datagrams;
    ok = 1;
done:
    if (runtime) {
        for (i = 0; i < socket_count; ++i)
            if (sockets[i]) (void)flat_runtime_virtual_udp_close(flat_runtime_virtual_udp_get(runtime), sockets[i]);
    }
    if (client) flat_tunnel_runtime_udp_client_destroy(client);
    if (runtime && flat_runtime_destroy(runtime) != 0) ok = 0;
    if (network) (void)flat_virtual_net_destroy(network);
    free(payload);
    return ok ? 0 : -1;
}
int main(void) {
    static const unsigned socket_counts[] = {1u, 2u, 4u, 8u};
    static const size_t payload_sizes[] = {16u, 256u, 1200u};
    size_t s, p;
    unsigned r;
    puts("UDP Remote Tunnel client benchmark (native adapter; setup excluded)");
    puts("sockets,payload_bytes,datagrams,avg_ms,datagrams_per_sec,mebibytes_per_sec");
    for (s = 0; s < sizeof socket_counts / sizeof socket_counts[0]; ++s) {
        for (p = 0; p < sizeof payload_sizes / sizeof payload_sizes[0]; ++p) {
            double total_ms = 0.0;
            size_t total_datagrams = 0;
            for (r = 0; r < ROUNDS; ++r) {
                double ms = 0.0;
                size_t datagrams = 0;
                if (run_case(socket_counts[s], payload_sizes[p], r, &ms, &datagrams) != 0 || ms <= 0.0) {
                    fprintf(stderr, "udp perf case failed: sockets=%u payload=%zu round=%u\n",
                            socket_counts[s], payload_sizes[p], r + 1u);
                    return 1;
                }
                total_ms += ms;
                total_datagrams += datagrams;
            }
            {
                double avg_ms = total_ms / ROUNDS;
                double dps = ((double)total_datagrams / ROUNDS) * 1000.0 / avg_ms;
                double mibps = dps * (double)payload_sizes[p] / (1024.0 * 1024.0);
                printf("%u,%zu,%zu,%.3f,%.0f,%.3f\n", socket_counts[s], payload_sizes[p],
                       total_datagrams / ROUNDS, avg_ms, dps, mibps);
            }
        }
    }
    puts("udp_tunnel_perf: ok");
    return 0;
}
