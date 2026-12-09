#ifndef FLAT_WASM_H
#define FLAT_WASM_H

#include <stddef.h>
#include <stdint.h>

/* compile single buffer → writes /fleditor_src.fl then links (legacy). */
int flat_wasm_compile(const char *source, uint8_t **out_fb, size_t *out_len, char *err,
                      size_t err_sz);

/* compile+link from entry path on MEMFS (multi-file project). */
int flat_wasm_compile_entry(const char *entry_path, uint8_t **out_fb, size_t *out_len, char *err,
                            size_t err_sz);

/* compile+disassemble an entry point; caller releases out_text with flat_wasm_free(). */
int flat_wasm_disassemble_entry(const char *entry_path, char **out_text, size_t *out_len,
                                char *err, size_t err_sz);

/* run bytecode; exit code like flvm (0 ok). err optional diagnostic. */
int flat_wasm_run(const uint8_t *fb, size_t len, char *err, size_t err_sz);

/* compile + run in-process (preferred for browser glue). */
int flat_wasm_run_source(const char *source, char *err, size_t err_sz);

int flat_wasm_run_entry(const char *entry_path, char *err, size_t err_sz);

/* Request cooperative cancellation of the active browser run. Returns 0 when
 * accepted, -1 when no run is active. */
int flat_wasm_request_cancel(void);
/* Request graceful drain (1) or force cancellation (2) of the active run. */
int flat_wasm_request_shutdown(int mode);

void flat_wasm_free(void *p);

/* Last browser-facing run termination (FlatTermination); 0 if no run yet. */
int flat_wasm_get_last_termination(void);

/* Last run diagnostic (empty if none); valid until next flat_wasm_run*. */
const char *flat_wasm_get_last_panic(void);

/* flatL toolchain version string (same as flc/flvm). */
const char *flat_wasm_toolchain_version(void);

/* Space-separated built module ids (same set as flc/flvm/flatl --mods). */
const char *flat_wasm_mods(void);
/* FlatL value-storage allocator snapshot; excludes unrelated native/WASM heap allocations. */
const char *flat_wasm_memory_stats_json(void);

/* Applied to the next flat_wasm_run / flat_wasm_run_entry (same semantics as flvm). */
void flat_wasm_set_run_limits(unsigned max_jumps, unsigned max_steps, int no_jump_limit);
/* FLEditor networking preferences, applied before the next run. Sizes are bytes. */
int flat_wasm_virtual_net_configure(int enabled, int tcp_enabled, int udp_enabled,
                                    unsigned max_endpoints, unsigned udp_max_datagrams,
                                    unsigned udp_max_bytes, unsigned tcp_max_peer_bytes,
                                    unsigned tcp_max_total_bytes, unsigned tcp_max_backlog,
                                    unsigned ephemeral_port_first, unsigned ephemeral_port_last);
const char *flat_wasm_virtual_net_stats_json(void);
const char *flat_wasm_http_stats_json(void);
const char *flat_wasm_websocket_stats_json(void);
const char *flat_wasm_mq_stats_json(void);
const char *flat_wasm_runtime_stats_json(void);
const char *flat_wasm_subscription_stats_json(void);
const char *flat_wasm_topic_stats_json(void);
/* Enables bounded task terminal history independently of the Monitoring preference. */
void flat_wasm_task_history_set_enabled(int enabled);
/* FLEditor Remote Tunnel owns a persistent runtime separate from program runs. */
int flat_wasm_tunnel_connect(const char *url, const unsigned char *token,
                             size_t token_length, long connect_timeout_ms,
                             size_t max_frame_bytes);
int flat_wasm_tunnel_poll(unsigned max_events);
int flat_wasm_tunnel_disconnect(void);
/* TCP routing policy is copied into bounded WASM-owned storage before a run. */
int flat_wasm_tunnel_tcp_routing_configure(int remote_enabled, int remote_tcp_enabled,
        int local_enabled, int local_tcp_enabled, int default_remote, int fallback);
int flat_wasm_tunnel_tcp_routing_clear(void);
int flat_wasm_tunnel_tcp_routing_add(const char *host, unsigned port_start,
        unsigned port_end, int remote_transport);
/* UDP route policy mirrors TCP but uses independent UDP preferences/rules. */
int flat_wasm_tunnel_udp_routing_configure(int remote_enabled, int remote_udp_enabled,
        int local_enabled, int local_udp_enabled, int default_remote, int fallback);
int flat_wasm_tunnel_udp_routing_clear(void);
int flat_wasm_tunnel_udp_routing_add(const char *host, unsigned port_start,
        unsigned port_end, int remote_transport);
const char *flat_wasm_tunnel_status_json(void);

/* Env/argv for native env.* — overrides only (no host process env in WASM). Call before run. */
void flat_wasm_env_clear(void);
int flat_wasm_env_set(const char *key, const char *val);
void flat_wasm_env_args_clear(void);
int flat_wasm_env_args_push(const char *arg);

/* Path separator override for file.sep / path.* (NULL or "" = host default /). */
void flat_wasm_path_sep_reset(void);
int flat_wasm_path_sep_set(const char *sep); /* "/" or "\\" */

#endif
