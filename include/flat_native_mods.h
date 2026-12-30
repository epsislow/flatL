#ifndef FLAT_NATIVE_MODS_H
#define FLAT_NATIVE_MODS_H

#include <stddef.h>
#include <stdio.h>

/* Build-time feature switches (Makefile: http=0 / env=0 / enc=0). */
#ifndef FLAT_WITH_HTTP
#define FLAT_WITH_HTTP 1
#endif
/* Native builds use libcurl/pthreads; browser WASM supplies a JavaScript WebSocket backend. */
#ifndef FLAT_WITH_WEBSOCKET
#if defined(FLAT_WASM_BUILD) && !defined(FLAT_WASM_BROWSER_WEBSOCKET)
#define FLAT_WITH_WEBSOCKET 0
#else
#define FLAT_WITH_WEBSOCKET FLAT_WITH_HTTP
#endif
#endif
#ifndef FLAT_WITH_WS_SERVER
/* The native WebSocket server requires OS listening sockets and the native
 * reactor/registry. Browser WASM keeps the WebSocket client but not server. */
#if FLAT_WITH_WEBSOCKET && !defined(FLAT_WASM_BUILD)
#define FLAT_WITH_WS_SERVER 1
#else
#define FLAT_WITH_WS_SERVER 0
#endif
#endif
#ifndef FLAT_WITH_ENV
#define FLAT_WITH_ENV 1
#endif
#ifndef FLAT_WITH_PATH
#define FLAT_WITH_PATH 1
#endif
#ifndef FLAT_WITH_FS
#define FLAT_WITH_FS 1
#endif
#ifndef FLAT_WITH_ENC
#define FLAT_WITH_ENC 1
#endif
#ifndef FLAT_WITH_RE
#define FLAT_WITH_RE 1
#endif
#ifndef FLAT_WITH_HASH
#define FLAT_WITH_HASH 1
#endif
#ifndef FLAT_WITH_BYTES
#define FLAT_WITH_BYTES 1
#endif
#ifndef FLAT_WITH_UIBASH
#define FLAT_WITH_UIBASH 1
#endif
#ifndef FLAT_WITH_DBSL
#define FLAT_WITH_DBSL 0
#endif
#ifndef FLAT_WITH_DBLM
#define FLAT_WITH_DBLM 0
#endif
/* Optional native Vulkan compute module (Makefile: math_gpu=0/1). */
#ifndef FLAT_WITH_MATH_GPU
#define FLAT_WITH_MATH_GPU 0
#endif
#ifndef FLAT_WITH_JWT
#define FLAT_WITH_JWT (FLAT_WITH_HASH && FLAT_WITH_ENC)
#endif

/* 1 if this toolchain binary was built with the named module. */
int flat_native_mod_is_built(const char *mod);

/* Write built module ids, one per line, to out. Returns count written. */
int flat_native_mods_print(FILE *out);

/* Space-separated module list into buf. Returns bytes written (excl. NUL), or -1. */
int flat_native_mods_format(char *buf, size_t buf_sz);

#endif
