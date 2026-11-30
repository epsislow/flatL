#include "flat_tunnel_ws_browser.h"
#include "flat_tunnel_session.h"
#include "flat_runtime_socket_event.h"
#include "flat_value.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlatTunnelWsBrowserClient {
    FlatRuntime *runtime;
    uint64_t socket_id;
    FlatWsEventClient *transport;
    FlatTunnelWsAdapter *adapter;
    FlatTunnelWsAdapterCallbacks user_callbacks;
    void *user_context;
    FlatEventSubscriptionId subscriptions[4]; /* open, receive, close, error */
    FlatCollectionPool *coll;
    FlatStringPool *pool;
    unsigned char token[FLAT_TUNNEL_AUTH_TOKEN_MAX];
    size_t token_length;
    int started;
    int terminal;
};

static void browser_error(char *dst, size_t cap, const char *message) {
    if (dst && cap) snprintf(dst, cap, "%s", message ? message : "browser tunnel error");
}
static void browser_zero(void *memory, size_t length) {
    volatile unsigned char *p = (volatile unsigned char *)memory;
    while (length--) *p++ = 0;
}
static int browser_send_binary(void *context, const unsigned char *data, size_t length) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    char error[192];
    if (!client || !client->transport || client->terminal) return -1;
    return flat_ws_event_client_send(client->transport, FLAT_WS_BINARY,
                                     data, length, 0, error, sizeof error);
}
static void browser_close_transport(void *context) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (!client || !client->transport) return;
    flat_ws_event_client_stop(client->transport);
    client->transport = NULL;
}
static void browser_on_ready(void *context) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (client && client->user_callbacks.on_ready)
        client->user_callbacks.on_ready(client->user_context);
}
static void browser_on_message(void *context, const FlatTunnelMessage *message) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (client && client->user_callbacks.on_message)
        client->user_callbacks.on_message(client->user_context, message);
}
static void browser_on_error(void *context, int code, const char *message) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (!client) return;
    client->terminal = 1;
    browser_zero(client->token, sizeof client->token);
    client->token_length = 0;
    if (client->user_callbacks.on_error)
        client->user_callbacks.on_error(client->user_context, code, message);
}
static void browser_on_closed(void *context) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (!client) return;
    client->terminal = 1;
    browser_zero(client->token, sizeof client->token);
    client->token_length = 0;
    if (client->user_callbacks.on_closed)
        client->user_callbacks.on_closed(client->user_context);
}
static void browser_on_pong(void *context, uint64_t nonce) {
    FlatTunnelWsBrowserClient *client = (FlatTunnelWsBrowserClient *)context;
    if (client && client->user_callbacks.on_pong)
        client->user_callbacks.on_pong(client->user_context, nonce);
}

static void unsubscribe_all(FlatTunnelWsBrowserClient *client) {
    size_t i;
    if (!client || !client->runtime) return;
    for (i = 0; i < 4; ++i) {
        if (client->subscriptions[i]) {
            (void)flat_runtime_event_unsubscribe(client->runtime, client->subscriptions[i]);
            client->subscriptions[i] = 0;
        }
    }
}
static int subscribe_all(FlatTunnelWsBrowserClient *client) {
    static const char *const names[4] = {"open", "receive", "close", "error"};
    size_t i;
    for (i = 0; i < 4; ++i) {
        if (flat_runtime_event_subscribe(client->runtime, client->socket_id,
                                         "socket", names[i],
                                         &client->subscriptions[i]) != 0)
            return -1;
    }
    return 0;
}

int flat_tunnel_ws_browser_client_connect(
    FlatRuntime *runtime, uint64_t socket_id, const char *url,
    const unsigned char *token, size_t token_length,
    long connect_timeout_ms, size_t max_frame_bytes,
    const FlatTunnelWsAdapterCallbacks *callbacks, void *callback_context,
    FlatTunnelWsBrowserClient **out_client, char *error, size_t error_capacity) {
    FlatTunnelWsBrowserClient *client;
    FlatTunnelWsAdapterCallbacks adapter_callbacks;
    if (out_client) *out_client = NULL;
    if (!runtime || !socket_id || !url || !token || token_length == 0 ||
        token_length > FLAT_TUNNEL_AUTH_TOKEN_MAX || connect_timeout_ms <= 0 ||
        max_frame_bytes == 0 || !callbacks || !out_client) {
        browser_error(error, error_capacity, "invalid browser tunnel client arguments");
        return -1;
    }
    client = (FlatTunnelWsBrowserClient *)calloc(1, sizeof *client);
    if (!client) { browser_error(error, error_capacity, "out of memory"); return -1; }
    client->runtime = runtime;
    client->socket_id = socket_id;
    client->user_callbacks = *callbacks;
    client->user_context = callback_context;
    memcpy(client->token, token, token_length);
    client->token_length = token_length;
    client->coll = flat_coll_create();
    client->pool = flat_pool_create();
    if (!client->coll || !client->pool) {
        browser_error(error, error_capacity, "unable to allocate browser tunnel event pools");
        flat_tunnel_ws_browser_client_destroy(client);
        return -1;
    }
    memset(&adapter_callbacks, 0, sizeof adapter_callbacks);
    adapter_callbacks.send_binary = browser_send_binary;
    adapter_callbacks.close_transport = browser_close_transport;
    adapter_callbacks.on_ready = browser_on_ready;
    adapter_callbacks.on_message = browser_on_message;
    adapter_callbacks.on_error = browser_on_error;
    adapter_callbacks.on_closed = browser_on_closed;
    adapter_callbacks.on_pong = browser_on_pong;
    client->adapter = flat_tunnel_ws_adapter_create(&adapter_callbacks, client,
                                                    max_frame_bytes);
    if (!client->adapter) {
        browser_error(error, error_capacity, "unable to create browser FLT1 adapter");
        flat_tunnel_ws_browser_client_destroy(client);
        return -1;
    }
    if (flat_ws_event_client_start(runtime, socket_id, url, connect_timeout_ms,
                                   max_frame_bytes, &client->transport,
                                   error, error_capacity) != 0) {
        flat_tunnel_ws_browser_client_destroy(client);
        return -1;
    }
    if (subscribe_all(client) != 0) {
        browser_error(error, error_capacity, "unable to subscribe to browser WebSocket events");
        flat_tunnel_ws_browser_client_destroy(client);
        return -1;
    }
    *out_client = client;
    if (error && error_capacity) error[0] = '\0';
    return 0;
}

static int event_next(FlatTunnelWsBrowserClient *client, size_t index, FlatValue *value) {
    return flat_runtime_event_next(client->runtime, client->subscriptions[index],
                                   client->coll, client->pool, NULL, value);
}
static int handle_event(FlatTunnelWsBrowserClient *client, size_t index,
                        FlatValue *value) {
    int rc = 0;
    if (index == 0) {
        if (!client->started) {
            client->started = 1;
            rc = flat_tunnel_ws_adapter_start(client->adapter, client->token,
                                              client->token_length);
            browser_zero(client->token, sizeof client->token);
            client->token_length = 0;
            if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) return -1;
        }
    } else if (index == 1) {
        FlatValue opcode, data;
        size_t length = 0;
        const unsigned char *bytes;
        memset(&opcode, 0, sizeof opcode);
        memset(&data, 0, sizeof data);
        if (value->tag != VAL_OBJECT ||
            flat_obj_get(client->coll, value->u.coll_id, "opcode", &opcode) != 0 ||
            opcode.tag != VAL_NUMBER ||
            flat_obj_get(client->coll, value->u.coll_id, "data", &data) != 0 ||
            data.tag != VAL_STR_REF) {
            flat_value_release(client->coll, client->pool, &opcode);
            flat_value_release(client->coll, client->pool, &data);
            return -1;
        }
        bytes = flat_pool_read(client->pool, data.u.ref_id, &length);
        if (!bytes || !client->started) rc = -1;
        else rc = flat_tunnel_ws_adapter_receive(client->adapter,
                    (int)opcode.u.number.payload.f64, bytes, length);
        flat_value_release(client->coll, client->pool, &opcode);
        flat_value_release(client->coll, client->pool, &data);
        if (rc != FLAT_TUNNEL_WS_ADAPTER_OK) return -1;
    } else if (index == 2) {
        flat_tunnel_ws_adapter_transport_closed(client->adapter);
        client->terminal = 1;
    } else {
        char message[256];
        if (flat_value_get_cstr(value, client->pool, message, sizeof message) != 0)
            snprintf(message, sizeof message, "%s", "browser WebSocket transport error");
        flat_tunnel_ws_adapter_transport_error(client->adapter, message);
        client->terminal = 1;
        return -1;
    }
    return 0;
}

int flat_tunnel_ws_browser_client_poll(FlatTunnelWsBrowserClient *client,
                                       size_t max_events) {
    size_t processed = 0;
    if (!client || !client->adapter || client->terminal || max_events == 0) return -1;
    while (processed < max_events) {
        size_t i;
        int found = 0;
        for (i = 0; i < 4 && processed < max_events; ++i) {
            FlatValue value;
            int rc;
            memset(&value, 0, sizeof value);
            rc = event_next(client, i, &value);
            if (rc < 0) return -1;
            if (rc == 0) continue;
            found = 1;
            processed++;
            rc = handle_event(client, i, &value);
            flat_value_release(client->coll, client->pool, &value);
            if (rc != 0) return -1;
            if (client->terminal) return (int)processed;
        }
        if (!found) break;
    }
    return (int)processed;
}

int flat_tunnel_ws_browser_client_send(FlatTunnelWsBrowserClient *client,
                                        const FlatTunnelMessage *message) {
    if (!client || !client->adapter || client->terminal) return -1;
    return flat_tunnel_ws_adapter_send(client->adapter, message);
}
int flat_tunnel_ws_browser_client_ping(FlatTunnelWsBrowserClient *client,
                                        uint64_t nonce) {
    if (!client || !client->adapter || client->terminal) return -1;
    return flat_tunnel_ws_adapter_ping(client->adapter, nonce);
}
int flat_tunnel_ws_browser_client_close(FlatTunnelWsBrowserClient *client) {
    if (!client || !client->adapter || client->terminal) return -1;
    return flat_tunnel_ws_adapter_close(client->adapter);
}
FlatTunnelWsAdapterState flat_tunnel_ws_browser_client_state(
    const FlatTunnelWsBrowserClient *client) {
    return client && client->adapter ? flat_tunnel_ws_adapter_state(client->adapter) :
                                      FLAT_TUNNEL_WS_ADAPTER_CLOSED;
}
void flat_tunnel_ws_browser_client_destroy(FlatTunnelWsBrowserClient *client) {
    if (!client) return;
    unsubscribe_all(client);
    if (client->adapter) flat_tunnel_ws_adapter_destroy(client->adapter);
    client->adapter = NULL;
    if (client->transport) flat_ws_event_client_stop(client->transport);
    client->transport = NULL;
    browser_zero(client->token, sizeof client->token);
    if (client->coll) flat_coll_destroy(client->coll);
    if (client->pool) flat_pool_destroy(client->pool);
    memset(client, 0, sizeof *client);
    free(client);
}
