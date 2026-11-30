#include "flat_tunnel_connector.h"
#include "flat_io_reactor.h"
#include "flat_tcp_transport.h"
#include "flat_time.h"

#include <stdlib.h>
#include <string.h>

#define CONNECT_TIMEOUT_MAX_MS 300000u
#define CONNECT_TOKEN UINT64_C(1)

struct FlatTunnelConnector {
    FlatIoReactor *reactor;
    FlatTcpAddress addresses[16];
    size_t address_count;
    size_t next_address;
    FlatTcpDescriptor socket;
    FlatTunnelConnectStatus status;
    double deadline_ms;
    int platform_ready;
    const FlatTunnelDestinationPolicy *policy;
};

static void connector_close_socket(FlatTunnelConnector *c) {
    if (!c || c->socket == FLAT_TCP_INVALID_DESCRIPTOR) return;
    (void)flat_io_reactor_remove(c->reactor, (intptr_t)c->socket);
    (void)flat_tcp_socket_close(c->socket);
    c->socket = FLAT_TCP_INVALID_DESCRIPTOR;
}

static int connector_try_next(FlatTunnelConnector *c) {
    while (c->next_address < c->address_count) {
        const FlatTcpAddress *address = &c->addresses[c->next_address++];
        int rc;
        if (flat_tcp_socket_create_for_address(address, &c->socket) != 0) continue;
        rc = flat_tcp_socket_connect(c->socket, address);
        if (rc == 0) {
            c->status = FLAT_TUNNEL_CONNECTED;
            return 0;
        }
        if (rc == 1) {
            if (flat_io_reactor_add(c->reactor, (intptr_t)c->socket,
                                    FLAT_IO_EVENT_WRITE, CONNECT_TOKEN) == 0) {
                c->status = FLAT_TUNNEL_CONNECTING;
                return 0;
            }
        }
        (void)flat_tcp_socket_close(c->socket);
        c->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    }
    c->status = FLAT_TUNNEL_CONNECT_FAILED;
    return -1;
}

FlatTunnelConnector *flat_tunnel_connector_create(
    const FlatTunnelDestinationPolicy *policy) {
    FlatTunnelConnector *c = (FlatTunnelConnector *)calloc(1, sizeof *c);
    if (!c || !policy) { free(c); return NULL; }
    c->policy = policy;
    c->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    c->status = FLAT_TUNNEL_CONNECT_IDLE;
    if (flat_tcp_platform_init() != 0) { free(c); return NULL; }
    c->platform_ready = 1;
    c->reactor = flat_io_reactor_create();
    if (!c->reactor) {
        (void)flat_tcp_platform_cleanup();
        free(c);
        return NULL;
    }
    return c;
}

int flat_tunnel_connector_start(FlatTunnelConnector *c,
                                const FlatTunnelResolveResult *resolved,
                                uint32_t timeout_ms) {
    size_t i;
    if (!c || !resolved || c->status != FLAT_TUNNEL_CONNECT_IDLE ||
        resolved->status != FLAT_TUNNEL_RESOLVE_OK ||
        resolved->address_count == 0 || resolved->address_count > 16 ||
        timeout_ms == 0 || timeout_ms > CONNECT_TIMEOUT_MAX_MS) return -1;
    for (i = 0; i < resolved->address_count; ++i) {
        const FlatTcpAddress *a = &resolved->addresses[i];
        if ((a->family != 4 && a->family != 6) || a->port == 0 ||
            !flat_tunnel_destination_policy_check_address(c->policy, a)) return -1;
        if (i && a->port != resolved->addresses[0].port) return -1;
    }
    memcpy(c->addresses, resolved->addresses,
           resolved->address_count * sizeof c->addresses[0]);
    c->address_count = resolved->address_count;
    c->deadline_ms = flat_time_monotonic_ms() + (double)timeout_ms;
    if (c->deadline_ms <= 0.0) {
        c->status = FLAT_TUNNEL_CONNECT_FAILED;
        return -1;
    }
    return connector_try_next(c);
}

FlatTunnelConnectStatus flat_tunnel_connector_poll(FlatTunnelConnector *c,
                                                    uint32_t wait_ms) {
    FlatIoEvent event;
    double now, remaining;
    long timeout;
    int count, error = 0;
    if (!c) return FLAT_TUNNEL_CONNECT_FAILED;
    if (c->status != FLAT_TUNNEL_CONNECTING) return c->status;
    now = flat_time_monotonic_ms();
    remaining = c->deadline_ms - now;
    if (remaining <= 0.0) {
        connector_close_socket(c);
        c->status = FLAT_TUNNEL_CONNECT_TIMEOUT;
        return c->status;
    }
    timeout = wait_ms > CONNECT_TIMEOUT_MAX_MS ? (long)CONNECT_TIMEOUT_MAX_MS : (long)wait_ms;
    if ((double)timeout > remaining) timeout = (long)remaining;
    count = flat_io_reactor_wait(c->reactor, &event, 1, timeout);
    if (count < 0) {
        connector_close_socket(c);
        c->status = FLAT_TUNNEL_CONNECT_FAILED;
        return c->status;
    }
    if (count == 0) {
        if (flat_time_monotonic_ms() >= c->deadline_ms) {
            connector_close_socket(c);
            c->status = FLAT_TUNNEL_CONNECT_TIMEOUT;
        }
        return c->status;
    }
    if (event.token != CONNECT_TOKEN ||
        !(event.events & (FLAT_IO_EVENT_WRITE | FLAT_IO_EVENT_ERROR | FLAT_IO_EVENT_HANGUP)) ||
        flat_tcp_socket_get_error(c->socket, &error) != 0 || error != 0) {
        connector_close_socket(c);
        (void)connector_try_next(c);
        return c->status;
    }
    /* SO_ERROR is authoritative after write readiness; getpeername guards
     * against platform-specific spurious writable notifications. */
    {
        FlatTcpAddress remote;
        if (flat_tcp_socket_get_remote_address(c->socket, &remote) != 0) {
            connector_close_socket(c);
            (void)connector_try_next(c);
            return c->status;
        }
    }
    (void)flat_io_reactor_remove(c->reactor, (intptr_t)c->socket);
    c->status = FLAT_TUNNEL_CONNECTED;
    return c->status;
}

FlatTunnelConnectStatus flat_tunnel_connector_status(const FlatTunnelConnector *c) {
    return c ? c->status : FLAT_TUNNEL_CONNECT_FAILED;
}

int flat_tunnel_connector_take_socket(FlatTunnelConnector *c,
                                      FlatTcpDescriptor *out_socket,
                                      FlatTcpAddress *out_remote_address) {
    if (!c || !out_socket || c->status != FLAT_TUNNEL_CONNECTED ||
        c->socket == FLAT_TCP_INVALID_DESCRIPTOR) return -1;
    if (out_remote_address && flat_tcp_socket_get_remote_address(c->socket, out_remote_address) != 0)
        return -1;
    *out_socket = c->socket;
    c->socket = FLAT_TCP_INVALID_DESCRIPTOR;
    c->status = FLAT_TUNNEL_CONNECT_TAKEN;
    return 0;
}

void flat_tunnel_connector_cancel(FlatTunnelConnector *c) {
    if (!c || c->status == FLAT_TUNNEL_CONNECT_TAKEN ||
        c->status == FLAT_TUNNEL_CONNECT_CANCELLED ||
        c->status == FLAT_TUNNEL_CONNECT_FAILED ||
        c->status == FLAT_TUNNEL_CONNECT_TIMEOUT) return;
    connector_close_socket(c);
    c->status = FLAT_TUNNEL_CONNECT_CANCELLED;
}

void flat_tunnel_connector_destroy(FlatTunnelConnector *c) {
    if (!c) return;
    connector_close_socket(c);
    if (c->reactor) (void)flat_io_reactor_destroy(c->reactor);
    if (c->platform_ready) (void)flat_tcp_platform_cleanup();
    free(c);
}
