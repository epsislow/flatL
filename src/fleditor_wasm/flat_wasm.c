#include "flat_wasm.h"
#include "flat_http_transport.h"
#include "flat_ws_event_client.h"
#include "flat_disasm.h"
#include "flat.h"
#include "flat_env.h"
#include "flat_path.h"
#include "fb_format.h"
#include "flat_link.h"
#include "flat_native_mods.h"
#include "fgir.h"
#include "vm.h"
#include "flat_runtime.h"
#include "flat_runtime_topic.h"
#include "flat_mem_stats.h"
#include "flat_runtime_tcp.h"
#include "flat_runtime_virtual_tcp.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_tunnel_ws_browser.h"
#include "flat_tunnel_session.h"
#include "flat_tunnel_runtime_tcp_client.h"
#include "flat_tunnel_runtime_udp_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

EM_JS(int, flat_wasm_uiweb_host_reset, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return 0;
  try { host.reset(); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_create, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return 0;
  try { var id = host.createWindow({}); return Number.isSafeInteger(id) && id > 0 && id <= 0x7fffffff ? id : 0; }
  catch (_e) { return 0; }
});
EM_JS(int, flat_wasm_uiweb_host_start, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host || host.stopped) return -1;
  try { host.start(); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_html, (unsigned int window_id, const char *html), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { host.setHtml(window_id, UTF8ToString(html)); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_title, (unsigned int window_id, const char *title), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { host.setTitle(window_id, UTF8ToString(title)); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_evaljs, (unsigned int window_id, const char *javascript), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { host.evalJs(window_id, UTF8ToString(javascript)); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_close, (unsigned int window_id), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { host.closeWindow(window_id); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_shutdown, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return 0;
  try { host.stop(true); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_stop, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { host.stop(); return 0; } catch (_e) { return -1; }
});
EM_JS(int, flat_wasm_uiweb_host_state, (void), {
  var host = (typeof window !== 'undefined') ? window.fleditorUiWebHost : null;
  if (!host) return -1;
  try { var state = host.getRuntimeState(); return state === 'created' ? 0 : state === 'running' ? 1 : state === 'stopped' ? 2 : -1; }
  catch (_e) { return -1; }
});
#endif



#ifdef FLAT_WASM_BUILD
#include <unistd.h>
#endif

#define FLAT_WASM_SRC_PATH "/fleditor_src.fl"
#define FLAT_WASM_FB_PATH "/fleditor_out.fb"

static int g_last_termination;
static FlatMemAllocatorStats g_memory_stats;
static int g_wasm_monitoring_enabled = 1;

/* FLEditor owns a separate long-lived runtime for its optional Remote Tunnel
 * connection. It is intentionally independent from the short-lived runtime
 * created for each FlatL program execution and from the local virtual LAN. */
static FlatRuntime *g_fleditor_tunnel_runtime;
static FlatTunnelWsBrowserClient *g_fleditor_tunnel_client;
static uint64_t g_fleditor_tunnel_socket_id;
static char g_fleditor_tunnel_error[512];
static unsigned long long g_fleditor_tunnel_messages;
static unsigned long long g_fleditor_tunnel_pongs;
static int g_fleditor_tunnel_authenticated;
static int g_fleditor_tunnel_close_requested;
static FlatTunnelRuntimeTcpClient *g_fleditor_run_tcp_client;
static FlatTunnelRuntimeUdpClient *g_fleditor_run_udp_client;

typedef struct FleditorTcpRouteRule {
    char host[FLAT_TUNNEL_HOST_MAX + 1u];
    uint16_t port_start, port_end;
    int remote;
} FleditorTcpRouteRule;
static FleditorTcpRouteRule g_fleditor_tcp_routes[64];
static size_t g_fleditor_tcp_route_count;
typedef struct FleditorUdpRouteRule {
    char host[FLAT_TUNNEL_HOST_MAX + 1u];
    uint16_t port_start, port_end;
    int remote;
} FleditorUdpRouteRule;
static FleditorUdpRouteRule g_fleditor_udp_routes[64];
static size_t g_fleditor_udp_route_count;
static int g_fleditor_remote_udp_enabled, g_fleditor_local_udp_enabled;
static int g_fleditor_remote_enabled, g_fleditor_remote_tcp_enabled;
static int g_fleditor_local_enabled, g_fleditor_local_tcp_enabled;
static int g_fleditor_default_remote, g_fleditor_fallback;

static int fleditor_tunnel_send_message(void *context, const FlatTunnelMessage *message) {
    (void)context;
    if (!g_fleditor_tunnel_client || !g_fleditor_tunnel_authenticated) return -1;
    return flat_tunnel_ws_browser_client_send(g_fleditor_tunnel_client, message);
}
static int fleditor_tunnel_route_tcp(void *context, const char *host, uint16_t port) {
    size_t i, n;
    char normalized[FLAT_TUNNEL_HOST_MAX + 1u];
    int desired, local_available, remote_available;
    (void)context;
    if (!host || !(n = strlen(host)) || n > FLAT_TUNNEL_HOST_MAX || !port) return -1;
    if (host[0] == '[' && n >= 2 && host[n - 1] == ']') {
        host++; n -= 2;
    }
    if (!n || n > FLAT_TUNNEL_HOST_MAX) return -1;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)host[i];
        if (c <= 0x20 || c == '/' || c == '@' || c == '?' || c == '#' || c == '*') return -1;
        normalized[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    normalized[n] = '\0';
    if (n && normalized[n - 1] == '.') normalized[n - 1] = '\0';
    desired = g_fleditor_default_remote;
    for (i = 0; i < g_fleditor_tcp_route_count; ++i) {
        const FleditorTcpRouteRule *r = &g_fleditor_tcp_routes[i];
        if (strcmp(normalized, r->host) == 0 && port >= r->port_start && port <= r->port_end) {
            desired = r->remote;
            break;
        }
    }
    local_available = g_fleditor_local_enabled && g_fleditor_local_tcp_enabled;
    remote_available = g_fleditor_remote_enabled && g_fleditor_remote_tcp_enabled &&
                       g_fleditor_tunnel_authenticated && g_fleditor_tunnel_client != NULL;
    if (desired ? remote_available : local_available) return desired ? 1 : 0;
    if (g_fleditor_fallback == 1 && desired && local_available) return 0;
    if (g_fleditor_fallback == 2 && !desired && remote_available) return 1;
    return -1;
}
static int fleditor_tunnel_run_tcp_attach(FlatRuntime *runtime,
        FlatRuntimeVirtualTcp *tcp, void *context) {
    FlatTunnelRuntimeTcpClientConfig config;
    FlatTunnelRuntimeTcpClientCallbacks callbacks;
    (void)runtime; (void)context;
    if (g_fleditor_run_tcp_client) return -1;
    memset(&config, 0, sizeof config);
    config.initial_receive_window_bytes = 64u * 1024u;
    config.max_pending_receive_bytes = 256u * 1024u;
    config.max_pending_receive_frames = 64u;
    config.max_channels = 128u;
    config.initial_session_window_bytes = 1024u * 1024u;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.send_message = fleditor_tunnel_send_message;
    callbacks.route = fleditor_tunnel_route_tcp;
    g_fleditor_run_tcp_client = flat_tunnel_runtime_tcp_client_create(tcp,
        &config, &callbacks, NULL);
    if (!g_fleditor_run_tcp_client) return -1;
    if (g_fleditor_tunnel_authenticated &&
        flat_tunnel_runtime_tcp_client_start(g_fleditor_run_tcp_client) != 0) {
        flat_tunnel_runtime_tcp_client_destroy(g_fleditor_run_tcp_client);
        g_fleditor_run_tcp_client = NULL;
        return -1;
    }
    return 0;
}
static int fleditor_tunnel_route_udp(void *context, const char *host, uint16_t port) {
    size_t i, n;
    char normalized[FLAT_TUNNEL_HOST_MAX + 1u];
    int desired, local_available, remote_available;
    (void)context;
    if (!host || !(n = strlen(host)) || n > FLAT_TUNNEL_HOST_MAX || !port) return -1;
    if (host[0] == '[' && n >= 2 && host[n - 1] == ']') { host++; n -= 2; }
    if (!n || n > FLAT_TUNNEL_HOST_MAX) return -1;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)host[i];
        if (c <= 0x20 || c == '/' || c == '@' || c == '?' || c == '#' || c == '*') return -1;
        normalized[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    normalized[n] = '\0';
    if (n && normalized[n - 1] == '.') normalized[n - 1] = '\0';
    desired = g_fleditor_default_remote;
    for (i = 0; i < g_fleditor_udp_route_count; ++i) {
        const FleditorUdpRouteRule *r = &g_fleditor_udp_routes[i];
        if (strcmp(normalized, r->host) == 0 && port >= r->port_start && port <= r->port_end) {
            desired = r->remote; break;
        }
    }
    local_available = g_fleditor_local_enabled && g_fleditor_local_udp_enabled;
    remote_available = g_fleditor_remote_enabled && g_fleditor_remote_udp_enabled &&
        g_fleditor_tunnel_authenticated && g_fleditor_tunnel_client != NULL;
    if (desired ? remote_available : local_available) return desired ? 1 : 0;
    if (g_fleditor_fallback == 1 && desired && local_available) return 0;
    if (g_fleditor_fallback == 2 && !desired && remote_available) return 1;
    return -1;
}
static int fleditor_tunnel_run_udp_attach(FlatRuntime *runtime,
        FlatRuntimeVirtualUdp *udp, void *context) {
    FlatTunnelRuntimeUdpClientConfig config;
    FlatTunnelRuntimeUdpClientCallbacks callbacks;
    (void)runtime; (void)context;
    if (g_fleditor_run_udp_client) return -1;
    memset(&config, 0, sizeof config);
    config.max_channels = 128u;
    config.max_pending_datagrams = 256u;
    config.max_pending_bytes = 1024u * 1024u;
    memset(&callbacks, 0, sizeof callbacks);
    callbacks.send_message = fleditor_tunnel_send_message;
    callbacks.route = fleditor_tunnel_route_udp;
    g_fleditor_run_udp_client = flat_tunnel_runtime_udp_client_create(udp,
        &config, &callbacks, NULL);
    if (!g_fleditor_run_udp_client) return -1;
    return flat_runtime_virtual_udp_set_remote_ops(udp,
        flat_tunnel_runtime_udp_client_ops(), g_fleditor_run_udp_client);
}
static void fleditor_tunnel_run_udp_detach(FlatRuntime *runtime,
        FlatRuntimeVirtualUdp *udp, void *context) {
    (void)runtime; (void)udp; (void)context;
    if (g_fleditor_run_udp_client) {
        if (udp) (void)flat_runtime_virtual_udp_set_remote_ops(udp, NULL, NULL);
        flat_tunnel_runtime_udp_client_destroy(g_fleditor_run_udp_client);
        g_fleditor_run_udp_client = NULL;
    }
}

static void fleditor_tunnel_run_tcp_detach(FlatRuntime *runtime,
        FlatRuntimeVirtualTcp *tcp, void *context) {
    (void)runtime; (void)tcp; (void)context;
    if (g_fleditor_run_tcp_client) {
        flat_tunnel_runtime_tcp_client_destroy(g_fleditor_run_tcp_client);
        g_fleditor_run_tcp_client = NULL;
    }
}
static void fleditor_tunnel_on_ready(void *context) {
    (void)context;
    g_fleditor_tunnel_authenticated = 1;
    g_fleditor_tunnel_error[0] = '\0';
    if (g_fleditor_run_tcp_client &&
        flat_tunnel_runtime_tcp_client_restart(g_fleditor_run_tcp_client) != 0) {
        snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                 "unable to initialize Remote TCP session flow control");
    }
    if (g_fleditor_run_udp_client &&
        flat_tunnel_runtime_udp_client_restart(g_fleditor_run_udp_client) != 0) {
        snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                 "unable to restart Remote UDP session after reconnect");
    }
}
static void fleditor_tunnel_on_message(void *context, const FlatTunnelMessage *message) {
    int rc = 0;
    (void)context;
    g_fleditor_tunnel_messages++;
    if (g_fleditor_run_udp_client && g_fleditor_tunnel_authenticated &&
        (message->type == FLAT_TUNNEL_UDP_BOUND || message->type == FLAT_TUNNEL_UDP_DATAGRAM)) {
        rc = flat_tunnel_runtime_udp_client_message(g_fleditor_run_udp_client, message);
        if (rc < 0) {
            snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                     "Remote UDP channel protocol or receive queue error");
            g_fleditor_tunnel_close_requested = 1;
            g_fleditor_tunnel_authenticated = 0;
        }
    }
    if (g_fleditor_run_tcp_client && g_fleditor_tunnel_authenticated) {
        rc = flat_tunnel_runtime_tcp_client_message(g_fleditor_run_tcp_client, message);
        if (rc < 0) {
            snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                     rc == -2 ? "Remote TCP receive queue limit reached" :
                                "Remote TCP FLT1 channel protocol error");
            /* The adapter callback cannot defer a borrowed frame. Fail closed
             * rather than silently dropping a frame that the bridge rejected. */
            g_fleditor_tunnel_close_requested = 1;
            g_fleditor_tunnel_authenticated = 0;
        }
    }
}
static void fleditor_tunnel_on_error(void *context, int code, const char *message) {
    (void)context;
    g_fleditor_tunnel_authenticated = 0;
    flat_tunnel_runtime_tcp_client_transport_failed(g_fleditor_run_tcp_client,
        message ? message : "Remote Tunnel transport error");
    flat_tunnel_runtime_udp_client_transport_failed(g_fleditor_run_udp_client);
    snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
             "%s (code %d)", message ? message : "Remote Tunnel error", code);
}
static void fleditor_tunnel_on_closed(void *context) {
    (void)context;
    g_fleditor_tunnel_authenticated = 0;
    flat_tunnel_runtime_tcp_client_transport_failed(g_fleditor_run_tcp_client,
        "Remote Tunnel connection closed");
    flat_tunnel_runtime_udp_client_transport_failed(g_fleditor_run_udp_client);
}
static void fleditor_tunnel_on_pong(void *context, uint64_t nonce) {
    (void)context;
    (void)nonce;
    g_fleditor_tunnel_pongs++;
}

static void fleditor_tunnel_cleanup(void) {
    if (g_fleditor_tunnel_client) {
        flat_tunnel_ws_browser_client_destroy(g_fleditor_tunnel_client);
        g_fleditor_tunnel_client = NULL;
    }
    if (g_fleditor_tunnel_runtime) {
        (void)flat_runtime_destroy(g_fleditor_tunnel_runtime);
        g_fleditor_tunnel_runtime = NULL;
    }
    g_fleditor_tunnel_socket_id = 0;
    g_fleditor_tunnel_authenticated = 0;
}

int flat_wasm_tunnel_connect(const char *url, const unsigned char *token,
                             size_t token_length, long connect_timeout_ms,
                             size_t max_frame_bytes) {
    FlatTunnelWsAdapterCallbacks callbacks;
    char error[512];
    error[0] = '\0';
    if (g_fleditor_tunnel_runtime || g_fleditor_tunnel_client) return -2;
    if (!url || !token || token_length < 16 ||
        token_length > FLAT_TUNNEL_AUTH_TOKEN_MAX || connect_timeout_ms <= 0 ||
        max_frame_bytes < 64 || max_frame_bytes > (FLAT_TUNNEL_HEADER_SIZE + FLAT_TUNNEL_MAX_PAYLOAD)) return -1;
    memset(&callbacks, 0, sizeof callbacks);
    (void)flat_runtime_wasm_set_tcp_remote_hooks(fleditor_tunnel_run_tcp_attach,
        fleditor_tunnel_run_tcp_detach, NULL);
    (void)flat_runtime_wasm_set_udp_remote_hooks(fleditor_tunnel_run_udp_attach,
        fleditor_tunnel_run_udp_detach, NULL);
    callbacks.on_ready = fleditor_tunnel_on_ready;
    callbacks.on_message = fleditor_tunnel_on_message;
    callbacks.on_error = fleditor_tunnel_on_error;
    callbacks.on_closed = fleditor_tunnel_on_closed;
    callbacks.on_pong = fleditor_tunnel_on_pong;
    g_fleditor_tunnel_error[0] = '\0';
    g_fleditor_tunnel_authenticated = 0;
    g_fleditor_tunnel_messages = 0;
    g_fleditor_tunnel_pongs = 0;
    g_fleditor_tunnel_runtime = flat_runtime_create(NULL);
    if (!g_fleditor_tunnel_runtime) {
        snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                 "unable to create persistent tunnel runtime");
        return -1;
    }
    if (flat_runtime_allocate_socket_source_id(g_fleditor_tunnel_runtime,
                                               &g_fleditor_tunnel_socket_id) != 0 ||
        flat_tunnel_ws_browser_client_connect(g_fleditor_tunnel_runtime,
            g_fleditor_tunnel_socket_id, url, token, token_length,
            connect_timeout_ms, max_frame_bytes, &callbacks, NULL,
            &g_fleditor_tunnel_client, error, sizeof error) != 0) {
        snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error, "%s",
                 error[0] ? error : "unable to start browser Remote Tunnel client");
        fleditor_tunnel_cleanup();
        return -1;
    }
    return 0;
}

int flat_wasm_tunnel_poll(unsigned max_events) {
    int rc;
    if (!g_fleditor_tunnel_client) return -1;
    rc = flat_tunnel_ws_browser_client_poll(g_fleditor_tunnel_client,
                                            max_events ? max_events : 16u);
    if (g_fleditor_run_udp_client && g_fleditor_tunnel_authenticated)
        (void)flat_tunnel_runtime_udp_client_poll(g_fleditor_run_udp_client, 64u);
    if (g_fleditor_tunnel_close_requested && g_fleditor_tunnel_client) {
        g_fleditor_tunnel_close_requested = 0;
        (void)flat_tunnel_ws_browser_client_close(g_fleditor_tunnel_client);
    }
    if (rc < 0 && !g_fleditor_tunnel_error[0])
        snprintf(g_fleditor_tunnel_error, sizeof g_fleditor_tunnel_error,
                 "Remote Tunnel transport or FLT1 protocol failed");
    return rc;
}

int flat_wasm_tunnel_disconnect(void) {
    if (!g_fleditor_tunnel_runtime && !g_fleditor_tunnel_client) return 0;
    g_fleditor_tunnel_authenticated = 0;
    g_fleditor_tunnel_close_requested = 0;
    flat_tunnel_runtime_tcp_client_transport_failed(g_fleditor_run_tcp_client,
        "Remote Tunnel disconnected by user");
    flat_tunnel_runtime_udp_client_transport_failed(g_fleditor_run_udp_client);
    fleditor_tunnel_cleanup();
    g_fleditor_tunnel_error[0] = '\0';
    return 0;
}

int flat_wasm_tunnel_tcp_routing_configure(int remote_enabled, int remote_tcp_enabled,
        int local_enabled, int local_tcp_enabled, int default_remote, int fallback) {
    if ((fallback < 0 || fallback > 2)) return -1;
    g_fleditor_remote_enabled = remote_enabled ? 1 : 0;
    g_fleditor_remote_tcp_enabled = remote_tcp_enabled ? 1 : 0;
    g_fleditor_local_enabled = local_enabled ? 1 : 0;
    g_fleditor_local_tcp_enabled = local_tcp_enabled ? 1 : 0;
    g_fleditor_default_remote = default_remote ? 1 : 0;
    g_fleditor_fallback = fallback;
    return 0;
}
int flat_wasm_tunnel_tcp_routing_clear(void) {
    memset(g_fleditor_tcp_routes, 0, sizeof g_fleditor_tcp_routes);
    g_fleditor_tcp_route_count = 0;
    return 0;
}
int flat_wasm_tunnel_tcp_routing_add(const char *host, unsigned port_start,
        unsigned port_end, int remote_transport) {
    size_t i, n;
    FleditorTcpRouteRule *r;
    if (!host || !(n = strlen(host)) || n > FLAT_TUNNEL_HOST_MAX ||
        port_start < 1 || port_end > 65535 || port_end < port_start ||
        g_fleditor_tcp_route_count >= 64) return -1;
    if (host[0] == '[' && n >= 2 && host[n - 1] == ']') { host++; n -= 2; }
    if (!n || n > FLAT_TUNNEL_HOST_MAX) return -1;
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)host[i];
        if (c <= 0x20 || c == '/' || c == '@' || c == '?' || c == '#' || c == '*') return -1;
    }
    r = &g_fleditor_tcp_routes[g_fleditor_tcp_route_count];
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)host[i];
        r->host[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    r->host[n] = '\0';
    if (n && r->host[n - 1] == '.') r->host[n - 1] = '\0';
    r->port_start = (uint16_t)port_start;
    r->port_end = (uint16_t)port_end;
    r->remote = remote_transport ? 1 : 0;
    for (i = 0; i < g_fleditor_tcp_route_count; ++i) {
        const FleditorTcpRouteRule *old = &g_fleditor_tcp_routes[i];
        if (strcmp(old->host, r->host) == 0 &&
            !(r->port_end < old->port_start || r->port_start > old->port_end)) return -1;
    }
    g_fleditor_tcp_route_count++;
    return 0;
}

int flat_wasm_tunnel_udp_routing_configure(int remote_enabled, int remote_udp_enabled,
        int local_enabled, int local_udp_enabled, int default_remote, int fallback) {
    if (fallback < 0 || fallback > 2) return -1;
    g_fleditor_remote_enabled = remote_enabled ? 1 : 0;
    g_fleditor_remote_udp_enabled = remote_udp_enabled ? 1 : 0;
    g_fleditor_local_enabled = local_enabled ? 1 : 0;
    g_fleditor_local_udp_enabled = local_udp_enabled ? 1 : 0;
    g_fleditor_default_remote = default_remote ? 1 : 0;
    g_fleditor_fallback = fallback;
    return 0;
}
int flat_wasm_tunnel_udp_routing_clear(void) {
    memset(g_fleditor_udp_routes, 0, sizeof g_fleditor_udp_routes);
    g_fleditor_udp_route_count = 0;
    return 0;
}
int flat_wasm_tunnel_udp_routing_add(const char *host, unsigned port_start,
        unsigned port_end, int remote_transport) {
    size_t i, n; FleditorUdpRouteRule *r;
    if (!host || !(n = strlen(host)) || n > FLAT_TUNNEL_HOST_MAX ||
        port_start < 1 || port_end > 65535 || port_end < port_start ||
        g_fleditor_udp_route_count >= 64) return -1;
    if (host[0] == '[' && n >= 2 && host[n - 1] == ']') { host++; n -= 2; }
    if (!n || n > FLAT_TUNNEL_HOST_MAX) return -1;
    r = &g_fleditor_udp_routes[g_fleditor_udp_route_count];
    for (i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)host[i];
        if (c <= 0x20 || c == '/' || c == '@' || c == '?' || c == '#' || c == '*') return -1;
        r->host[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    r->host[n] = '\0'; if (n && r->host[n - 1] == '.') r->host[n - 1] = '\0';
    r->port_start=(uint16_t)port_start;r->port_end=(uint16_t)port_end;r->remote=remote_transport?1:0;
    for(i=0;i<g_fleditor_udp_route_count;++i){const FleditorUdpRouteRule*o=&g_fleditor_udp_routes[i];
        if(strcmp(o->host,r->host)==0 && !(r->port_end<o->port_start||r->port_start>o->port_end))return -1;}
    ++g_fleditor_udp_route_count;return 0;
}

static void fleditor_tunnel_json_string(char *dst, size_t capacity, const char *src) {
    size_t used = 0;
    const unsigned char *p = (const unsigned char *)(src ? src : "");
    if (!capacity) return;
    while (*p && used + 2 < capacity) {
        unsigned char c = *p++;
        if (c == '"' || c == '\\') {
            dst[used++] = '\\';
            dst[used++] = (char)c;
        } else if (c >= 0x20) {
            dst[used++] = (char)c;
        }
    }
    dst[used] = '\0';
}

const char *flat_wasm_tunnel_status_json(void) {
    static char json[1024];
    char safe_error[600];
    char safe_tcp_debug[256];
    const char *tcp_debug = flat_tunnel_runtime_tcp_client_send_debug(g_fleditor_run_tcp_client);
    int state = g_fleditor_tunnel_client ?
        (int)flat_tunnel_ws_browser_client_state(g_fleditor_tunnel_client) : 0;
    const char *label = g_fleditor_tunnel_client ? "connecting" : "disconnected";
    switch (state) {
        case FLAT_TUNNEL_WS_ADAPTER_HELLO_SENT: label = "handshaking"; break;
        case FLAT_TUNNEL_WS_ADAPTER_AUTH_SENT: label = "authenticating"; break;
        case FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED: label = "connected"; break;
        case FLAT_TUNNEL_WS_ADAPTER_CLOSING: label = "disconnecting"; break;
        case FLAT_TUNNEL_WS_ADAPTER_CLOSED: label = "disconnected"; break;
        case FLAT_TUNNEL_WS_ADAPTER_FAILED: label = "error"; break;
        default: break;
    }
    fleditor_tunnel_json_string(safe_error, sizeof safe_error, g_fleditor_tunnel_error);
    fleditor_tunnel_json_string(safe_tcp_debug, sizeof safe_tcp_debug, tcp_debug);
    (void)snprintf(json, sizeof json,
        "{\"state\":%d,\"status\":\"%s\",\"active\":%s,\"authenticated\":%s,"
        "\"messages\":%llu,\"pongs\":%llu,\"error\":\"%s\",\"tcp_debug\":\"%s\"}",
        state, label, g_fleditor_tunnel_client ? "true" : "false",
        state == FLAT_TUNNEL_WS_ADAPTER_AUTHENTICATED ? "true" : "false",
        g_fleditor_tunnel_messages, g_fleditor_tunnel_pongs, safe_error, safe_tcp_debug);
    return json;
}
static char g_last_panic_msg[256];
/* Browser Stop is observed by the cooperative scheduler between quanta. */
static volatile int g_run_cancel_requested;
static volatile int g_run_active;

int flat_wasm_request_cancel(void) {
    if (!g_run_active) return -1;
    g_run_cancel_requested = 1;
    return 0;
}

int flat_wasm_request_shutdown(int mode) {
    if (!g_run_active || (mode != FLAT_RUNTIME_SHUTDOWN_DRAIN &&
                          mode != FLAT_RUNTIME_SHUTDOWN_CANCEL)) return -1;
    if (mode == FLAT_RUNTIME_SHUTDOWN_CANCEL) {
        g_run_cancel_requested = 1;
        /* Fetch is awaiting in JavaScript, so abort active requests before the
         * cooperative scheduler processes task-owned cancellation cleanup. */
        flat_http_wasm_cancel_all();
    }
    return flat_runtime_wasm_shutdown_request((FlatRuntimeShutdownMode)mode);
}

int flat_wasm_cancel_requested(void) {
    return g_run_cancel_requested ? 1 : 0;
}

static struct {
    unsigned max_jumps;
    unsigned max_steps;
    int no_jump_limit;
} g_wasm_run_limits;

void flat_wasm_set_run_limits(unsigned max_jumps, unsigned max_steps, int no_jump_limit) {
    g_wasm_run_limits.max_jumps = max_jumps;
    g_wasm_run_limits.max_steps = max_steps;
    g_wasm_run_limits.no_jump_limit = no_jump_limit ? 1 : 0;
}

int flat_wasm_virtual_net_configure(int enabled, int tcp_enabled, int udp_enabled,
                                    unsigned max_endpoints, unsigned udp_max_datagrams,
                                    unsigned udp_max_bytes, unsigned tcp_max_peer_bytes,
                                    unsigned tcp_max_total_bytes, unsigned tcp_max_backlog,
                                    unsigned ephemeral_port_first, unsigned ephemeral_port_last) {
    FlatVirtualNetConfig config;
    int rc;
    memset(&config, 0, sizeof config);
    config.max_endpoints = (size_t)max_endpoints;
    config.max_queued_datagrams_per_endpoint = (size_t)udp_max_datagrams;
    config.max_queued_bytes_per_endpoint = (size_t)udp_max_bytes;
    config.max_tcp_queued_bytes_per_peer = (size_t)tcp_max_peer_bytes;
    config.max_tcp_queued_bytes_total = (size_t)tcp_max_total_bytes;
    config.max_tcp_backlog = (size_t)tcp_max_backlog;
    config.ephemeral_port_first = (uint16_t)ephemeral_port_first;
    config.ephemeral_port_last = (uint16_t)ephemeral_port_last;
    rc = flat_runtime_wasm_virtual_net_configure(enabled, tcp_enabled, udp_enabled, &config);
    if (rc == 0) {
        /* Install the per-execution bridge even when the local simulator is
         * disabled: the remote-only adapter still needs a route decision. */
        (void)flat_runtime_wasm_set_tcp_remote_hooks(fleditor_tunnel_run_tcp_attach,
            fleditor_tunnel_run_tcp_detach, NULL);
        (void)flat_runtime_wasm_set_udp_remote_hooks(fleditor_tunnel_run_udp_attach,
            fleditor_tunnel_run_udp_detach, NULL);
    }
    return rc;
}

const char *flat_wasm_mq_stats_json(void) {
    static char json[65536];
    FlatRuntimeMqTelemetry items[64];
    size_t count = 0, i, used = 0;
    int rc = flat_runtime_wasm_mq_telemetry(items, 64, &count);
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":%s,\"truncated\":%s,\"queues\":[",
        rc == 0 ? "true" : (rc == -2 ? "true" : "false"), rc == -2 ? "true" : "false");
    if (count > 64) count = 64;
    for (i = 0; i < count && used < sizeof json; ++i) {
        const FlatRuntimeMqTelemetry *q = &items[i];
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"id\":%llu,\"capacity\":%llu,\"ready\":%llu,\"inFlight\":%llu,\"delayed\":%llu,\"noReply\":%llu,\"total\":%llu,\"available\":%llu,\"delivered\":%llu,\"acked\":%llu,\"nacked\":%llu,\"failed\":%llu,\"panicked\":%llu,\"cancelled\":%llu,\"retried\":%llu,\"retryScheduled\":%llu,\"retryPromoted\":%llu,\"retryExhausted\":%llu,\"dlqReceived\":%llu,\"dlqPending\":%llu,\"dlqRequeued\":%llu,\"dlqDiscarded\":%llu,\"isDlq\":%s}",
            i ? "," : "", (unsigned long long)q->id,
            (unsigned long long)q->capacity, (unsigned long long)q->ready,
            (unsigned long long)q->in_flight, (unsigned long long)q->delayed,
            (unsigned long long)q->no_reply, (unsigned long long)q->total,
            (unsigned long long)q->available, (unsigned long long)q->delivered,
            (unsigned long long)q->acked, (unsigned long long)q->nacked,
            (unsigned long long)q->failed, (unsigned long long)q->panicked,
            (unsigned long long)q->cancelled, (unsigned long long)q->retried,
            (unsigned long long)q->retry_scheduled, (unsigned long long)q->retry_promoted,
            (unsigned long long)q->retry_exhausted, (unsigned long long)q->dlq_received,
            (unsigned long long)q->dlq_pending, (unsigned long long)q->dlq_requeued,
            (unsigned long long)q->dlq_discarded, q->is_dead_letter_queue ? "true" : "false");
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

const char *flat_wasm_channel_stats_json(void) {
    static char json[32768];
    FlatRuntimeChannelTelemetry items[64];
    size_t count = 0, i, used = 0;
    int rc = flat_runtime_wasm_channel_telemetry(items, 64, &count);
    if (rc != 0 && rc != -2) return "{\"ok\":false}";
    if (count > 64) count = 64;
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":true,\"truncated\":%s,\"channels\":[", rc == -2 ? "true" : "false");
    for (i = 0; i < count && used < sizeof json - 256; ++i) {
        const FlatRuntimeChannelTelemetry *c = &items[i];
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"id\":%llu,\"variables\":%llu,\"participants\":%llu,\"waitingTasks\":%llu,\"transactionLocked\":%s,\"transactionOwner\":%llu}",
            i ? "," : "", (unsigned long long)c->id,
            (unsigned long long)c->variables, (unsigned long long)c->participants,
            (unsigned long long)c->waiting_tasks, c->transaction_locked ? "true" : "false",
            (unsigned long long)c->transaction_owner);
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

const char *flat_wasm_runtime_stats_json(void) {
    static char json[32768];
    FlatRuntimeTelemetry stats;
    FlatRuntimeTaskTelemetry tasks[128];
    size_t count = 0, i, used = 0;
    int rc = flat_runtime_wasm_runtime_telemetry(&stats, tasks, 128, &count);
    if (rc != 0 && rc != -2) return "{\"ok\":false}";
    if (count > 128) count = 128;
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":true,\"truncated\":%s,\"lifecycle\":%d,\"activeRuns\":%llu,\"scheduleActive\":%llu,"
        "\"tasks\":{\"total\":%llu,\"created\":%llu,\"runnable\":%llu,\"running\":%llu,\"waiting\":%llu,\"completed\":%llu,\"failed\":%llu,\"cancelled\":%llu},"
        "\"channels\":%llu,\"queues\":%llu,\"subscriptions\":%llu,\"taskList\":[",
        rc == -2 ? "true" : "false", stats.lifecycle,
        (unsigned long long)stats.active_runs, (unsigned long long)stats.schedule_active,
        (unsigned long long)stats.task_count, (unsigned long long)stats.task_created,
        (unsigned long long)stats.task_runnable, (unsigned long long)stats.task_running,
        (unsigned long long)stats.task_waiting, (unsigned long long)stats.task_completed,
        (unsigned long long)stats.task_failed, (unsigned long long)stats.task_cancelled,
        (unsigned long long)stats.channel_count, (unsigned long long)stats.queue_count,
        (unsigned long long)stats.subscription_count);
    for (i = 0; i < count && used < sizeof json - 512; ++i) {
        const FlatRuntimeTaskTelemetry *t = &tasks[i];
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"id\":%llu,\"state\":%d,\"waitingOn\":%llu,\"cancelRequested\":%s,\"timerWaiting\":%s,\"mqDelivery\":%s,\"eventHandler\":%s,\"sourceSubscriptionId\":%llu,\"waitReason\":%d}",
            i ? "," : "", (unsigned long long)t->id, t->state,
            (unsigned long long)t->waiting_on, t->cancel_requested ? "true" : "false",
            t->timer_waiting ? "true" : "false", t->mq_delivery ? "true" : "false",
            t->event_handler ? "true" : "false",
            (unsigned long long)t->source_subscription_id, t->wait_reason);
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

const char *flat_wasm_task_history_json(void) {
    static char json[524288];
    FlatRuntimeTaskHistoryTelemetry items[500];
    size_t count = 0, i, used = 0;
    uint64_t dropped = 0;
    int rc = flat_runtime_wasm_task_history(items, 500, &count, &dropped);
    if (rc != 0 && rc != -2) return "{\"ok\":false}";
    if (count > 500) count = 500;
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":true,\"truncated\":%s,\"dropped\":%llu,\"tasks\":[",
        rc == -2 ? "true" : "false", (unsigned long long)dropped);
    for (i = 0; i < count && used < sizeof json - 256; ++i) {
        const FlatRuntimeTaskHistoryTelemetry *t = &items[i];
        size_t event_index;
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"id\":%llu,\"state\":%d,\"termination\":%d,\"diagnostic\":\"",
            i ? "," : "", (unsigned long long)t->id, t->state, t->termination);
        {
            const unsigned char *ch = (const unsigned char *)t->diagnostic;
            while (*ch && used < sizeof json - 1024) {
                if (*ch == '\\' || *ch == '\"') {
                    json[used++] = '\\'; json[used++] = (char)*ch;
                } else if (*ch == '\n') { json[used++] = '\\'; json[used++] = 'n';
                } else if (*ch == '\r') { json[used++] = '\\'; json[used++] = 'r';
                } else if (*ch == '\t') { json[used++] = '\\'; json[used++] = 't';
                } else if (*ch < 0x20) {
                    used += (size_t)snprintf(json + used, sizeof json - used, "\\u%04x", (unsigned)*ch);
                } else { json[used++] = (char)*ch; }
                ++ch;
            }
            json[used] = '\0';
        }
        used += (size_t)snprintf(json + used, sizeof json - used,
            "\",\"durationMs\":%llu,\"sourceSubscriptionId\":%llu,\"waitingOn\":%llu,\"waitReason\":%d,\"eventsDropped\":%u,\"timeline\":[",
            (unsigned long long)t->duration_ms,
            (unsigned long long)t->source_subscription_id,
            (unsigned long long)t->waiting_on, t->wait_reason, t->events_dropped);
        for (event_index = 0; event_index < t->event_count && used < sizeof json - 192; ++event_index) {
            const FlatRuntimeTaskLifecycleEvent *event = &t->events[event_index];
            used += (size_t)snprintf(json + used, sizeof json - used,
                "%s{\"atMs\":%llu,\"state\":%d,\"waitReason\":%d}",
                event_index ? "," : "", (unsigned long long)event->elapsed_ms,
                event->state, event->wait_reason);
        }
        used += (size_t)snprintf(json + used, sizeof json - used, "]}");
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

void flat_wasm_monitoring_set_enabled(int enabled) {
    flat_runtime_wasm_monitoring_set_enabled(enabled);
    flat_mem_allocator_stats_set_enabled(&g_memory_stats, enabled);
    flat_http_wasm_stats_set_enabled(enabled);
    flat_ws_event_client_wasm_stats_set_enabled(enabled);
}

void flat_wasm_task_history_reset(void) {
    flat_runtime_wasm_task_history_reset();
}

void flat_wasm_task_history_set_enabled(int enabled) {
    flat_runtime_wasm_task_history_set_enabled(enabled);
}

static size_t flat_wasm_json_append_quoted(char *json, size_t cap, size_t used, const char *text) {
    if (used >= cap) return used;
    if (used + 1 < cap) json[used++] = '"';
    for (size_t i = 0; text && text[i] && used + 2 < cap; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '"' || c == '\\') {
            if (used + 2 >= cap) break;
            json[used++] = '\\';
            json[used++] = (char)c;
        } else if (c < 0x20u) {
            int n = snprintf(json + used, cap - used, "\\u%04x", c);
            if (n < 0 || (size_t)n >= cap - used) break;
            used += (size_t)n;
        } else {
            json[used++] = (char)c;
        }
    }
    if (used + 1 < cap) json[used++] = '"';
    if (used < cap) json[used] = '\0';
    return used;
}

const char *flat_wasm_topic_stats_json(void) {
    static char json[24576];
    FlatRuntimeTopicTelemetry topics[64];
    FlatRuntimeTopicEventTelemetry events[128];
    size_t topic_count = 0, event_count = 0, i, used = 0;
    int topic_rc = flat_runtime_wasm_topic_telemetry(topics, 64, &topic_count);
    int event_rc = flat_runtime_wasm_topic_event_telemetry(events, 128, &event_count);
    if (topic_rc != 0 && topic_rc != -2) return "{\"ok\":false}";
    if (event_rc != 0 && event_rc != -2) return "{\"ok\":false}";
    if (topic_count > 64) topic_count = 64;
    if (event_count > 128) event_count = 128;
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":true,\"truncatedTopics\":%s,\"truncatedEvents\":%s,\"topics\":[",
        topic_rc == -2 ? "true" : "false", event_rc == -2 ? "true" : "false");
    for (i = 0; i < topic_count && used < sizeof json - 512; ++i) {
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"topicId\":%llu,\"closed\":%s,\"eventCount\":%llu}",
            i ? "," : "", (unsigned long long)topics[i].topic_id,
            topics[i].closed ? "true" : "false", (unsigned long long)topics[i].event_count);
    }
    used += (size_t)snprintf(json + used, sizeof json - used, "],\"events\":[");
    for (i = 0; i < event_count && used < sizeof json - 512; ++i) {
        const FlatRuntimeTopicEventTelemetry *ev = &events[i];
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"topicId\":%llu,\"closed\":%s,\"eventName\":",
            i ? "," : "", (unsigned long long)ev->topic_id, ev->closed ? "true" : "false");
        used = flat_wasm_json_append_quoted(json, sizeof json, used, ev->event_name);
        if (used < sizeof json - 2) json[used++] = '}';
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

const char *flat_wasm_subscription_stats_json(void) {
    static char json[16384];
    FlatRuntimeSubscriptionTelemetry items[64];
    size_t count = 0, i, used = 0;
    int rc = flat_runtime_wasm_subscription_telemetry(items, 64, &count);
    if (rc != 0 && rc != -2) return "{\"ok\":false}";
    if (count > 64) count = 64;
    used += (size_t)snprintf(json + used, sizeof json - used,
        "{\"ok\":true,\"truncated\":%s,\"subscriptions\":[", rc == -2 ? "true" : "false");
    for (i = 0; i < count && used < sizeof json - 512; ++i) {
        const FlatRuntimeSubscriptionTelemetry *v = &items[i];
        used += (size_t)snprintf(json + used, sizeof json - used,
            "%s{\"id\":%llu,\"sourceId\":%llu,\"queued\":%llu,\"activeHandlers\":%llu,\"maxActive\":%llu,\"queueCapacity\":%llu,\"cancelRequested\":%s,\"sourceClosed\":%s,\"sourceKind\":\"%s\",\"eventName\":\"%s\"}",
            i ? "," : "", (unsigned long long)v->id, (unsigned long long)v->source_id,
            (unsigned long long)v->queued, (unsigned long long)v->active_handlers,
            (unsigned long long)v->max_active, (unsigned long long)v->queue_capacity,
            v->cancel_requested ? "true" : "false", v->source_closed ? "true" : "false",
            v->source_kind, v->event_name);
    }
    (void)snprintf(json + used, sizeof json - used, "]}");
    return json;
}

const char *flat_wasm_virtual_net_stats_json(void) {
    static char json[768];
    FlatVirtualNetStats stats;
    int enabled = 0, tcp_enabled = 0, udp_enabled = 0;
    if (flat_runtime_wasm_virtual_net_get_stats(&stats, &enabled,
            &tcp_enabled, &udp_enabled) != 0) {
        return "{\"ok\":false}";
    }
    (void)snprintf(json, sizeof json,
        "{\"ok\":true,\"enabled\":%s,\"tcpEnabled\":%s,\"udpEnabled\":%s,"
        "\"udpEndpoints\":%llu,\"udpQueuedDatagrams\":%llu,\"udpQueuedBytes\":%llu,"
        "\"tcpListeners\":%llu,\"tcpPeers\":%llu,\"tcpPendingAccepts\":%llu,"
        "\"tcpQueuedBytes\":%llu,\"udpBackpressure\":%llu,\"tcpBackpressure\":%llu}",
        enabled ? "true" : "false", tcp_enabled ? "true" : "false",
        udp_enabled ? "true" : "false",
        (unsigned long long)stats.udp_endpoints,
        (unsigned long long)stats.udp_queued_datagrams,
        (unsigned long long)stats.udp_queued_bytes,
        (unsigned long long)stats.tcp_listeners,
        (unsigned long long)stats.tcp_peers,
        (unsigned long long)stats.tcp_pending_accepts,
        (unsigned long long)stats.tcp_queued_bytes,
        (unsigned long long)stats.udp_backpressure_events,
        (unsigned long long)stats.tcp_backpressure_events);
    return json;
}

const char *flat_wasm_http_stats_json(void) {
    static char json[1024];
    FlatHttpWasmStats s;
    flat_http_wasm_get_stats(&s);
    (void)snprintf(json, sizeof json,
        "{\"ok\":true,\"requests\":%llu,\"succeeded\":%llu,\"failed\":%llu,\"active\":%llu,\"status2xx\":%llu,\"status3xx\":%llu,\"status4xx\":%llu,\"status5xx\":%llu,\"requestBytes\":%llu,\"responseBytes\":%llu,\"lastStatus\":%lld,\"lastErrorCode\":%d}",
        (unsigned long long)s.requests, (unsigned long long)s.succeeded,
        (unsigned long long)s.failed, (unsigned long long)s.active,
        (unsigned long long)s.status_2xx, (unsigned long long)s.status_3xx,
        (unsigned long long)s.status_4xx, (unsigned long long)s.status_5xx,
        (unsigned long long)s.request_bytes, (unsigned long long)s.response_bytes,
        (long long)s.last_status, s.last_error_code);
    return json;
}

const char *flat_wasm_websocket_stats_json(void) {
    static char json[1024];
    FlatWsWasmStats s;
    flat_ws_event_client_wasm_get_stats(&s);
    (void)snprintf(json, sizeof json,
        "{\"ok\":true,\"connectionAttempts\":%llu,\"opened\":%llu,\"active\":%llu,\"closed\":%llu,\"errors\":%llu,\"messagesSent\":%llu,\"messagesReceived\":%llu,\"bytesSent\":%llu,\"bytesReceived\":%llu}",
        (unsigned long long)s.connection_attempts, (unsigned long long)s.opened,
        (unsigned long long)s.active, (unsigned long long)s.closed,
        (unsigned long long)s.errors, (unsigned long long)s.messages_sent,
        (unsigned long long)s.messages_received, (unsigned long long)s.bytes_sent,
        (unsigned long long)s.bytes_received);
    return json;
}

void flat_wasm_env_clear(void) {
    flat_env_reset();
    flat_env_set_use_process(0);
}

int flat_wasm_env_set(const char *key, const char *val) {
    flat_env_set_use_process(0);
    return flat_env_override_set(key, val);
}

void flat_wasm_env_args_clear(void) {
    (void)flat_env_args_clear();
}

int flat_wasm_env_args_push(const char *arg) {
    return flat_env_args_push(arg);
}

void flat_wasm_path_sep_reset(void) {
    flat_path_sep_reset();
}

int flat_wasm_path_sep_set(const char *sep) {
    if (!sep || !sep[0] || strcmp(sep, "auto") == 0) {
        flat_path_sep_reset();
        return 0;
    }
    return flat_path_sep_set_str(sep);
}

static void flat_wasm_fill_vm_opts(FlatVmOptions *opts) {
    memset(opts, 0, sizeof *opts);
    opts->max_jumps = g_wasm_run_limits.max_jumps;
    opts->max_steps = g_wasm_run_limits.max_steps;
    opts->no_jump_limit = g_wasm_run_limits.no_jump_limit;
}

static int read_file_bytes(const char *path, uint8_t **out, size_t *out_len, char *err,
                           size_t err_sz) {
    FILE *f;
    long fsize;
    uint8_t *buf;

    f = fopen(path, "rb");
    if (!f) {
        snprintf(err, err_sz, "cannot read %s", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        snprintf(err, err_sz, "seek failed");
        return -1;
    }
    fsize = ftell(f);
    if (fsize < 0) {
        fclose(f);
        snprintf(err, err_sz, "tell failed");
        return -1;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        snprintf(err, err_sz, "seek failed");
        return -1;
    }
    buf = malloc((size_t)fsize);
    if (!buf) {
        fclose(f);
        snprintf(err, err_sz, "out of memory");
        return -1;
    }
    if (fread(buf, 1, (size_t)fsize, f) != (size_t)fsize) {
        free(buf);
        fclose(f);
        snprintf(err, err_sz, "read failed");
        return -1;
    }
    fclose(f);
    *out = buf;
    *out_len = (size_t)fsize;
    return 0;
}

static int write_source_file(const char *source, char *err, size_t err_sz) {
    FILE *f;

    f = fopen(FLAT_WASM_SRC_PATH, "w");
    if (!f) {
        snprintf(err, err_sz, "cannot write temp source");
        return -1;
    }
    if (fputs(source, f) == EOF) {
        fclose(f);
        snprintf(err, err_sz, "write temp source failed");
        return -1;
    }
    fclose(f);
    return 0;
}

static int compile_linked_entry(const char *entry_path, uint8_t **out_fb, size_t *out_len,
                                char *err, size_t err_sz) {
    FgirProgram *prog;
    FlatLinkOptions link_opts = {0};
    int rc = -1;

    if (!entry_path || !out_fb || !out_len) {
        if (err && err_sz) {
            snprintf(err, err_sz, "invalid arguments");
        }
        return -1;
    }
    *out_fb = NULL;
    *out_len = 0;

    prog = calloc(1, sizeof(FgirProgram));
    if (!prog) {
        snprintf(err, err_sz, "out of memory");
        return -1;
    }

    if (flat_link_program(entry_path, &link_opts, prog, NULL, err, err_sz) != 0) {
        goto done;
    }
    if (flat_compile_fgir(prog, FLAT_WASM_FB_PATH, err, err_sz) != 0) {
        goto done;
    }
    if (read_file_bytes(FLAT_WASM_FB_PATH, out_fb, out_len, err, err_sz) != 0) {
        goto done;
    }
    rc = 0;

done:
    flat_fgir_free(prog);
    free(prog);
    return rc;
}

int flat_wasm_compile(const char *source, uint8_t **out_fb, size_t *out_len, char *err,
                      size_t err_sz) {
    if (!source) {
        if (err && err_sz) {
            snprintf(err, err_sz, "invalid arguments");
        }
        return -1;
    }
    if (write_source_file(source, err, err_sz) != 0) {
        return -1;
    }
    return compile_linked_entry(FLAT_WASM_SRC_PATH, out_fb, out_len, err, err_sz);
}

int flat_wasm_compile_entry(const char *entry_path, uint8_t **out_fb, size_t *out_len, char *err,
                            size_t err_sz) {
    return compile_linked_entry(entry_path, out_fb, out_len, err, err_sz);
}

int flat_wasm_disassemble_entry(const char *entry_path, char **out_text, size_t *out_len,
                                char *err, size_t err_sz) {
    uint8_t *fb = NULL;
    size_t fb_len = 0;
    FlatBytecode bc;
    FlatDisasmOpts opts;
    FILE *stream = NULL;
    char *text = NULL;
    size_t text_len = 0;
    int rc = -1;

    if (!entry_path || !out_text || !out_len) {
        if (err && err_sz) snprintf(err, err_sz, "invalid arguments");
        return -1;
    }
    *out_text = NULL;
    *out_len = 0;
    memset(&bc, 0, sizeof bc);

    if (compile_linked_entry(entry_path, &fb, &fb_len, err, err_sz) != 0) {
        goto done;
    }
    if (flat_fb_load_buffer(fb, fb_len, &bc) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "cannot load compiled bytecode");
        goto done;
    }
    flat_disasm_opts_init(&opts);
    stream = open_memstream(&text, &text_len);
    if (!stream) {
        if (err && err_sz) snprintf(err, err_sz, "cannot create disassembly output");
        goto done;
    }
    if (flat_disasm_print(&bc, stream, &opts) != 0) {
        if (err && err_sz) snprintf(err, err_sz, "bytecode disassembly failed");
        goto done;
    }
    if (fclose(stream) != 0) {
        stream = NULL;
        if (err && err_sz) snprintf(err, err_sz, "cannot finalize disassembly output");
        goto done;
    }
    stream = NULL;
    *out_text = text;
    *out_len = text_len;
    text = NULL;
    rc = 0;

done:
    if (stream) fclose(stream);
    free(text);
    free(fb);
    flat_fb_free(&bc);
    return rc;
}

static int compile_run_fb(int (*compile_fn)(const char *, uint8_t **, size_t *, char *, size_t),
                          const char *arg, char *err, size_t err_sz) {
    uint8_t *fb = NULL;
    size_t len = 0;
    int rc;

    if (compile_fn(arg, &fb, &len, err, err_sz) != 0) {
        return 1;
    }
    rc = flat_wasm_run(fb, len, err, err_sz);
    flat_wasm_free(fb);
    return rc;
}

int flat_wasm_run_source(const char *source, char *err, size_t err_sz) {
    return compile_run_fb(flat_wasm_compile, source, err, err_sz);
}

int flat_wasm_uiweb_event(double window_id, const char *event_name,
                          const char *payload_json) {
    uint64_t id;
    if (!(window_id >= 1.0) || window_id > 9007199254740991.0 ||
        window_id != (double)(uint64_t)window_id || !event_name || !payload_json)
        return -2;
    id = (uint64_t)window_id;
    return flat_runtime_wasm_uiweb_event_enqueue(id, event_name, payload_json);
}

int flat_wasm_run_entry(const char *entry_path, char *err, size_t err_sz) {
    return compile_run_fb(flat_wasm_compile_entry, entry_path, err, err_sz);
}

int flat_wasm_run(const uint8_t *fb, size_t len, char *err, size_t err_sz) {
    FlatBytecode bc;
    FlatVmResult run_result;
    int rc;

    if (!fb || len == 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "empty bytecode");
        }
        return 1;
    }
    /* Each program run owns a fresh UIWeb host session. This closes any
     * windows left by a previous run and resets runtime-local window IDs. */
#ifdef FLAT_WASM_BUILD
    if (flat_wasm_uiweb_host_reset() != 0 && err && err_sz)
        snprintf(err, err_sz, "UIWeb host is unavailable");
#endif
    /* Belt-and-suspenders: even if JS skipped applyEnvToWasm, never getenv. */
    flat_env_set_use_process(0);
#ifdef FLAT_WASM_BUILD
    /* So file.readCtx('out.txt') matches project files under /fleditor/out.txt */
    (void)chdir("/fleditor");
#endif
    memset(&bc, 0, sizeof bc);
    if (flat_fb_load_buffer(fb, len, &bc) != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "invalid .fb bytecode");
        }
        return 1;
    }
    FlatVmOptions opts;
    memset(&run_result, 0, sizeof run_result);
    flat_wasm_fill_vm_opts(&opts);
    flat_mem_allocator_stats_reset(&g_memory_stats);
    flat_mem_allocator_stats_set_enabled(&g_memory_stats, g_wasm_monitoring_enabled);
    opts.memory_stats = &g_memory_stats;
    g_last_panic_msg[0] = '\0';
    g_run_cancel_requested = 0;
    g_run_active = 1;
    rc = flat_runtime_run_scheduled(&bc, &opts, &run_result);
#ifdef FLAT_WASM_BUILD
    /* UIWeb windows are runtime-owned. If the program did not explicitly stop
     * them, close them silently after the scheduler has completed. */
    (void)flat_wasm_uiweb_host_shutdown();
#endif
    g_run_active = 0;
    g_last_termination = (int)run_result.termination;
    if (run_result.diagnostic[0] != '\0') {
        snprintf(g_last_panic_msg, sizeof g_last_panic_msg, "%s",
                 run_result.diagnostic);
    }
    flat_fb_free(&bc);
    /* Logical FAIL (exit 2) is normal program outcome — not a runner error. */
    if (rc != 0 && err && err_sz && g_last_termination != (int)FLAT_TERM_FAIL) {
        if (g_last_panic_msg[0] != '\0') {
            snprintf(err, err_sz, "%s", g_last_panic_msg);
        } else {
            snprintf(err, err_sz, "program exited with code %d", rc);
        }
    }
    return rc;
}

int flat_wasm_get_last_termination(void) {
    return g_last_termination;
}

const char *flat_wasm_get_last_panic(void) {
    return g_last_panic_msg;
}

const char *flat_wasm_toolchain_version(void) {
    return FLAT_TOOLCHAIN_VERSION;
}

/* Snapshot of FlatL value-storage allocations observed by the string and collection pools.
 * This is intentionally not advertised as total WASM/native heap usage. */
const char *flat_wasm_memory_stats_json(void) {
    static _Thread_local char buf[768];
    if (!g_memory_stats.enabled) {
        snprintf(buf, sizeof buf, "{\"enabled\":false,\"scope\":\"value_storage_only\"}");
        return buf;
    }
    snprintf(buf, sizeof buf,
        "{\"scope\":\"value_storage_only\",\"currentBytes\":%llu,"
        "\"peakBytes\":%llu,\"totalAllocatedBytes\":%llu,"
        "\"totalFreedBytes\":%llu,\"activeAllocations\":%llu,"
        "\"peakAllocations\":%llu,\"allocationCount\":%llu,"
        "\"freeCount\":%llu,\"allocationFailures\":%llu,"
        "\"stringBytes\":%llu,\"collectionBytes\":%llu}",
        (unsigned long long)g_memory_stats.current_bytes,
        (unsigned long long)g_memory_stats.peak_bytes,
        (unsigned long long)g_memory_stats.total_allocated_bytes,
        (unsigned long long)g_memory_stats.total_freed_bytes,
        (unsigned long long)g_memory_stats.active_allocations,
        (unsigned long long)g_memory_stats.peak_allocations,
        (unsigned long long)g_memory_stats.allocation_count,
        (unsigned long long)g_memory_stats.free_count,
        (unsigned long long)g_memory_stats.allocation_failures,
        (unsigned long long)g_memory_stats.string_bytes,
        (unsigned long long)g_memory_stats.collection_bytes);
    return buf;
}

const char *flat_wasm_mods(void) {
    static _Thread_local char buf[512];
    if (flat_native_mods_format(buf, sizeof buf) < 0) {
        buf[0] = '\0';
    }
    return buf;
}

void flat_wasm_free(void *p) {
    free(p);
}
