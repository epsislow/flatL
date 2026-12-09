#ifndef FLAT_SOCKETS_NATIVE_H
#define FLAT_SOCKETS_NATIVE_H
#include "flat_native.h"
int flat_native_sockets_ws_supported(FlatNativeCtx *ctx);
int flat_native_sockets_ws_connect(FlatNativeCtx *ctx);
int flat_native_wss_connect(FlatNativeCtx *ctx);
int flat_native_wss_listen(FlatNativeCtx *ctx);
int flat_native_sockets_ws_send(FlatNativeCtx *ctx);
int flat_native_sockets_ws_send_binary(FlatNativeCtx *ctx);
int flat_native_sockets_ws_close(FlatNativeCtx *ctx);
int flat_native_sockets_ws_listen(FlatNativeCtx *ctx);
int flat_native_sockets_ws_stop(FlatNativeCtx *ctx);
int flat_native_sockets_ws_source(FlatNativeCtx *ctx);
int flat_native_sockets_ws_server_send(FlatNativeCtx *ctx);
int flat_native_sockets_ws_server_send_binary(FlatNativeCtx *ctx);
int flat_native_sockets_ws_server_close(FlatNativeCtx *ctx);
int flat_native_sockets_ws_server_close_all(FlatNativeCtx *ctx);
int flat_native_sockets_ws_peer_state(FlatNativeCtx *ctx);
int flat_native_sockets_ws_listener_state(FlatNativeCtx *ctx);
int flat_native_sockets_ws_listener_peers(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_connect(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_peer_source(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_listen(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_source(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_bound_port(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_stop(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_send(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_shutdown_write(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_close(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_peer_state(FlatNativeCtx *ctx);
int flat_native_sockets_tcp_listener_state(FlatNativeCtx *ctx);
int flat_native_sockets_udp_bind(FlatNativeCtx *ctx);
int flat_native_sockets_udp_source(FlatNativeCtx *ctx);
int flat_native_sockets_udp_bound_port(FlatNativeCtx *ctx);
int flat_native_sockets_udp_send_to(FlatNativeCtx *ctx);
int flat_native_sockets_udp_close(FlatNativeCtx *ctx);
int flat_native_sockets_udp_state(FlatNativeCtx *ctx);
#endif
