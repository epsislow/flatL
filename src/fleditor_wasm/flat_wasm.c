#include "flat_wasm.h"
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef FLAT_WASM_BUILD
#include <unistd.h>
#endif

#define FLAT_WASM_SRC_PATH "/fleditor_src.fl"
#define FLAT_WASM_FB_PATH "/fleditor_out.fb"

static int g_last_termination;
static char g_last_panic_msg[256];
/* Browser Stop is observed by the cooperative scheduler between quanta. */
static volatile int g_run_cancel_requested;
static volatile int g_run_active;

int flat_wasm_request_cancel(void) {
    if (!g_run_active) return -1;
    g_run_cancel_requested = 1;
    return 0;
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
    memset(&config, 0, sizeof config);
    config.max_endpoints = (size_t)max_endpoints;
    config.max_queued_datagrams_per_endpoint = (size_t)udp_max_datagrams;
    config.max_queued_bytes_per_endpoint = (size_t)udp_max_bytes;
    config.max_tcp_queued_bytes_per_peer = (size_t)tcp_max_peer_bytes;
    config.max_tcp_queued_bytes_total = (size_t)tcp_max_total_bytes;
    config.max_tcp_backlog = (size_t)tcp_max_backlog;
    config.ephemeral_port_first = (uint16_t)ephemeral_port_first;
    config.ephemeral_port_last = (uint16_t)ephemeral_port_last;
    return flat_runtime_wasm_virtual_net_configure(enabled, tcp_enabled, udp_enabled, &config);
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
    g_last_panic_msg[0] = '\0';
    g_run_cancel_requested = 0;
    g_run_active = 1;
    rc = flat_runtime_run_scheduled(&bc, &opts, &run_result);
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
