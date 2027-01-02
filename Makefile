ifeq ($(origin CC),default)
CC      = gcc
endif
CFLAGS  ?= -Wall -Wextra -std=c11 -Iinclude -D_GNU_SOURCE
LDFLAGS ?=

# Optional Foreign Function Interface (native libffi dependency).
ffi ?= 0
ifeq ($(ffi),1)
FFI_CFLAGS ?= $(shell pkg-config --cflags libffi 2>/dev/null)
FFI_LIBS ?= $(shell pkg-config --libs libffi 2>/dev/null)
ifeq ($(strip $(FFI_LIBS)),)
$(error ffi=1 requires libffi development files. Install libffi (Termux), libffi-dev (Debian/Ubuntu/WSL), or mingw-w64-ucrt-x86_64-libffi (MSYS2 UCRT64), or provide FFI_CFLAGS and FFI_LIBS)
endif
CFLAGS += $(FFI_CFLAGS) -DFLAT_WITH_FFI=1
FFI_SRC = src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c src/ffi/flat_ffi_callback.c src/ffi/flat_ffi_runtime.c
FFI_MOD_SRC = src/lib/mod_ffi.c
FFI_LINK_LIBS = $(FFI_LIBS)
else ifeq ($(ffi),0)
CFLAGS += -DFLAT_WITH_FFI=0
FFI_SRC =
FFI_MOD_SRC =
FFI_LINK_LIBS =
else
$(error ffi must be 0 or 1)
endif

# Optional native Vulkan compute module. Disabled builds do not include Vulkan headers
# or link the Vulkan loader. Override VULKAN_CFLAGS / VULKAN_LIBS for nonstandard SDKs.
math_gpu ?= 0
ifeq ($(math_gpu),1)
ifneq ($(findstring emcc,$(notdir $(CC))),)
$(error math_gpu=1 is native-only; Vulkan compute is not available in the Emscripten build)
endif
VULKAN_CFLAGS ?=
VULKAN_LIBS ?= -lvulkan
MATH_GPU_HEADER_CHECK := $(shell printf '%s\n' '#include <vulkan/vulkan.h>' 'int main(void) { VkInstance instance = VK_NULL_HANDLE; return instance != VK_NULL_HANDLE; }' | $(CC) $(CPPFLAGS) $(CFLAGS) $(VULKAN_CFLAGS) -x c -fsyntax-only - >/dev/null 2>&1 && echo yes)
ifneq ($(MATH_GPU_HEADER_CHECK),yes)
$(error math_gpu=1 requires Vulkan headers (vulkan/vulkan.h); install the Vulkan development headers or set VULKAN_CFLAGS)
endif
CFLAGS += $(VULKAN_CFLAGS) -DFLAT_WITH_MATH_GPU=1
MATH_GPU_SRC = src/lib/flat_math_gpu_runtime.c src/lib/flat_math_gpu_calc.c src/lib/flat_math_gpu_ir.c
MATH_GPU_NATIVE_SRC = src/lib/mod_math_gpu.c
MATH_GPU_LIBS = $(VULKAN_LIBS)
else ifeq ($(math_gpu),0)
CFLAGS += -DFLAT_WITH_MATH_GPU=0
MATH_GPU_SRC =
MATH_GPU_NATIVE_SRC =
MATH_GPU_LIBS =
else
$(error math_gpu must be 0 or 1)
endif

# Optional modules (lowercase). Examples: make rebuild http=0 | dom_compile=0 | dom=0 | uibash=0
# Prefer `make rebuild http=0` (clean+build) when toggling — do not mix object caches.
http ?= 1
# Default: bundle Lexbor from external/lexbor (already in repo).
# dom_compile=0 → no DOM unless you also pass dom=1 (system Lexbor).
# Explicit dom=0 wins even when dom_compile stays at its default 1.
dom_compile ?= 1
ifeq ($(dom_compile),1)
dom ?= 1
else
dom ?= 0
endif
ifeq ($(dom),0)
CFLAGS += -DFLAT_WITH_DOM=0
else
CFLAGS += -DFLAT_WITH_DOM=1
ifeq ($(dom_compile),1)
DOM_SRC = src/lib/mod_dom.c
DOM_CFLAGS = -DFLAT_DOM_BUNDLED
DOM_LIBS =
else
DOM_SRC = src/lib/mod_dom.c
DOM_CFLAGS ?= $(shell pkg-config --cflags lexbor 2>/dev/null)
DOM_LIBS ?= $(shell pkg-config --libs lexbor 2>/dev/null || echo -llexbor)
endif
endif
ifeq ($(http),0)
CFLAGS += -DFLAT_WITH_HTTP=0
endif
env ?= 1
ifeq ($(env),0)
CFLAGS += -DFLAT_WITH_ENV=0
endif
path ?= 1
ifeq ($(path),0)
CFLAGS += -DFLAT_WITH_PATH=0
endif
fs ?= 1
ifeq ($(fs),0)
CFLAGS += -DFLAT_WITH_FS=0
endif
enc ?= 1
ifeq ($(enc),0)
CFLAGS += -DFLAT_WITH_ENC=0
endif
# Default: bundle PCRE2 from external/pcre2 (like dom/dom_compile).
# re_compile=0 → no re unless re=1 (system libpcre2-8).
# Explicit re=0 wins even when re_compile stays at its default 1.
re_compile ?= 1
ifeq ($(re_compile),1)
re ?= 1
else
re ?= 0
endif
ifeq ($(re),0)
CFLAGS += -DFLAT_WITH_RE=0
RE_SRC =
RE_CFLAGS =
RE_LIBS =
else
CFLAGS += -DFLAT_WITH_RE=1
ifeq ($(re_compile),1)
RE_SRC = src/lib/mod_re.c src/lib/flat_re_pcre2.c
# PCRE2_STATIC: required on Windows so pcre2.h does not use __declspec(dllimport)
# (__imp_pcre2_* undefined when the library is compiled into the binary).
RE_CFLAGS = -DFLAT_RE_BUNDLED -DPCRE2_STATIC
RE_LIBS =
else
RE_SRC = src/lib/mod_re.c
RE_CFLAGS ?= $(shell pkg-config --cflags libpcre2-8 2>/dev/null)
RE_LIBS ?= $(shell pkg-config --libs libpcre2-8 2>/dev/null || echo -lpcre2-8)
endif
endif
hash ?= 1
ifeq ($(hash),0)
CFLAGS += -DFLAT_WITH_HASH=0
HASH_SRC =
HASH_CFLAGS =
else
HASH_SRC = src/lib/mod_hash.c src/common/flat_hash.c \
	external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c \
	external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c
HASH_CFLAGS = -Iexternal/hash
endif
jwt ?= 1
ifeq ($(jwt),0)
CFLAGS += -DFLAT_WITH_JWT=0
JWT_SRC =
JWT_CRYPTO_SRC =
else
ifeq ($(hash),0)
$(error jwt=1 requires hash=1)
endif
ifeq ($(enc),0)
$(error jwt=1 requires enc=1)
endif
JWT_SRC = src/lib/mod_jwt.c
JWT_CRYPTO_SRC = src/common/flat_jwt_crypto.c src/common/flat_jwt_crypto_entropy.c
TF_PSA_CRYPTO_ROOT = external/tf-psa-crypto
TF_PSA_CRYPTO_CONFIG = $(abspath $(TF_PSA_CRYPTO_ROOT)/configs/flatl-jwt-config.h)
TF_PSA_CRYPTO_BUILD_DIR = $(BINDIR)/tf-psa-crypto-native
# Keep the vendored crypto build memory-bounded on devices such as Android/Termux.
# Override when more parallelism is available: make CMAKE_BUILD_JOBS=2
CMAKE_BUILD_JOBS ?= 1
TF_PSA_CRYPTO_LIB = $(TF_PSA_CRYPTO_BUILD_DIR)/core/libtfpsacrypto.a
TF_PSA_CRYPTO_SOURCE_FILES = $(shell find $(TF_PSA_CRYPTO_ROOT) -type f 2>/dev/null)
JWT_CRYPTO_CFLAGS = -I$(TF_PSA_CRYPTO_ROOT)/include \
	-I$(TF_PSA_CRYPTO_ROOT)/drivers/builtin/include \
	-DTF_PSA_CRYPTO_CONFIG_FILE='"$(TF_PSA_CRYPTO_CONFIG)"'
JWT_CRYPTO_LIBS = $(TF_PSA_CRYPTO_LIB)
CPPFLAGS += $(JWT_CRYPTO_CFLAGS)
endif
uibash ?= 1
ifeq ($(uibash),0)
CFLAGS += -DFLAT_WITH_UIBASH=0
UIBASH_SRC =
else ifeq ($(uibash),1)
CFLAGS += -DFLAT_WITH_UIBASH=1
UIBASH_SRC = src/lib/uibash_core.c src/lib/uibash_terminal.c src/lib/uibash_input.c src/lib/uibash_event.c src/lib/uibash_output.c src/lib/uibash_redraw.c src/lib/uibash_render.c src/lib/mod_uibash.c
else
$(error uibash must be 0 or 1)
endif
bytes ?= 1
ifeq ($(bytes),0)
CFLAGS += -DFLAT_WITH_BYTES=0
else
BYTES_SRC = src/lib/mod_bytes.c
endif
# Optional native SQLite driver dependency. The dbsl language module is added
# in a following implementation stage; this stage wires the native dependency
# and keeps SQLite out of the Emscripten/WASM build.
dbsl ?= 1
dbsl_compile ?= 1
ifeq ($(dbsl),0)
CFLAGS += -DFLAT_WITH_DBSL=0
DBSL_SRC =
DBSL_CFLAGS =
DBSL_LIBS =
else
CFLAGS += -DFLAT_WITH_DBSL=1
ifeq ($(dbsl_compile),1)
DBSL_SRC = external/sqlite/sqlite3.c src/lib/flat_dbsl_runtime.c src/lib/mod_dbsl.c
DBSL_CFLAGS = -Iexternal/sqlite -DSQLITE_THREADSAFE=1 -DSQLITE_OMIT_LOAD_EXTENSION
DBSL_LIBS =
else ifeq ($(dbsl_compile),0)
DBSL_SRC = src/lib/flat_dbsl_runtime.c src/lib/mod_dbsl.c
DBSL_CFLAGS = $(shell pkg-config --cflags sqlite3 2>/dev/null)
DBSL_LIBS = $(shell pkg-config --libs sqlite3 2>/dev/null)
ifeq ($(strip $(DBSL_LIBS)),)
$(error dbsl_compile=0 requires the system SQLite development package with pkg-config metadata for sqlite3)
endif
else
$(error dbsl_compile must be 0 or 1)
endif
endif

# Optional native MariaDB/MySQL client (MariaDB Connector/C). Native-only; default off.
dbmar ?= 0
dbmar_compile ?= 1
DBMAR_VENDOR_DIR := external/mariadb-connector-c
DBMAR_BUILD_DIR := $(DBMAR_VENDOR_DIR)/build-flatl
DBMAR_CLIENT_A := $(DBMAR_BUILD_DIR)/libmariadb/libmariadbclient.a
ifeq ($(dbmar),0)
CFLAGS += -DFLAT_WITH_DBMAR=0
DBMAR_SRC =
DBMAR_CFLAGS =
DBMAR_LIBS =
else
CFLAGS += -DFLAT_WITH_DBMAR=1
ifeq ($(dbmar_compile),1)
DBMAR_SRC = src/lib/flat_dbmar_backend.c src/lib/flat_dbmar_backend_native.c src/lib/flat_dbmar_runtime.c src/lib/flat_dbmar_manager.c src/lib/mod_dbmar.c
DBMAR_CFLAGS = -I$(DBMAR_VENDOR_DIR)/include -I$(DBMAR_BUILD_DIR)/include
DBMAR_LIBS = $(DBMAR_CLIENT_A) $(TLS_LIBS) -ldl
else ifeq ($(dbmar_compile),0)
DBMAR_SRC = src/lib/flat_dbmar_backend.c src/lib/flat_dbmar_backend_native.c src/lib/flat_dbmar_runtime.c src/lib/flat_dbmar_manager.c src/lib/mod_dbmar.c
DBMAR_CFLAGS = $(shell pkg-config --cflags libmariadb 2>/dev/null)
DBMAR_LIBS = $(shell pkg-config --libs libmariadb 2>/dev/null)
ifeq ($(strip $(DBMAR_LIBS)),)
DBMAR_CFLAGS := $(shell pkg-config --cflags mariadb 2>/dev/null)
DBMAR_LIBS := $(shell pkg-config --libs mariadb 2>/dev/null)
endif
ifeq ($(strip $(DBMAR_LIBS)),)
$(error dbmar_compile=0 requires MariaDB Connector/C development package (pkg-config libmariadb or mariadb))
endif
else
$(error dbmar_compile must be 0 or 1)
endif
endif

# Optional LMDB ordered key/value store. The vendored upstream source is
# compiled directly; dbsl (SQLite) remains a separate module and dependency.
dblm ?= 1
# Optional diagnostic counters for multi-index JSON_QUERY intersections.
# Use make rebuild dblm_trace=1; this emits one DBLM-INTERSECTION line per query.
dblm_trace ?= 0
ifeq ($(dblm_trace),1)
CFLAGS += -DFLAT_DBLM_INTERSECTION_TELEMETRY=1
else ifneq ($(dblm_trace),0)
$(error dblm_trace must be 0 or 1)
endif
ifeq ($(dblm),0)
CFLAGS += -DFLAT_WITH_DBLM=0
DBLM_SRC =
DBLM_CFLAGS =
else ifeq ($(dblm),1)
CFLAGS += -DFLAT_WITH_DBLM=1
DBLM_SRC = external/lmdb/liblmdb/mdb.c external/lmdb/liblmdb/midl.c \
           src/lib/flat_dblm_runtime.c src/lib/flat_dblm_wasm_paths.c src/lib/flat_dblm_catalog_cache.c src/lib/flat_dblm_binary_json.c src/lib/flat_dblm_key_query.c \
           src/lib/flat_dblm_key_segments.c src/lib/flat_dblm_key_match.c \
           src/lib/mod_dblm.c
DBLM_CFLAGS = -Iexternal/lmdb/liblmdb
else
$(error dblm must be 0 or 1)
endif

# Quiet progress (default). V=1 → classic Make command echo + no step labels.
V ?= 0
ifneq ($(V),1)
MAKEFLAGS += -s --no-print-directory
endif

# Recipe marks: name+ = bundled / in-tree sources; name* = system library link;
# bare name = optional with no third-party link mode. Disabled modules are omitted.
empty :=
space := $(empty) $(empty)
comma := ,
_mod_http := $(if $(filter 1,$(http)),http*)
_mod_dom := $(if $(filter 1,$(dom)),$(if $(filter 1,$(dom_compile)),dom+,dom*))
_mod_env := $(if $(filter 1,$(env)),env)
_mod_path := $(if $(filter 1,$(path)),path)
_mod_fs := $(if $(filter 1,$(fs)),fs)
_mod_enc := $(if $(filter 1,$(enc)),enc+)
_mod_re := $(if $(filter 1,$(re)),$(if $(filter 1,$(re_compile)),re+,re*))
_mod_hash := $(if $(filter 1,$(hash)),hash+)
_mod_bytes := $(if $(filter 1,$(bytes)),bytes)
_mod_uibash := $(if $(filter 1,$(uibash)),uibash)
_mod_dbsl := $(if $(filter 1,$(dbsl)),$(if $(filter 1,$(dbsl_compile)),dbsl+,dbsl*))
_mod_dbmar := $(if $(filter 1,$(dbmar)),$(if $(filter 1,$(dbmar_compile)),dbmar+,dbmar*))
_mod_dblm := $(if $(filter 1,$(dblm)),dblm+)
_mod_math_gpu := $(if $(filter 1,$(math_gpu)),math_gpu*)
RECIPE_TOKENS := $(strip $(_mod_http) $(_mod_dom) $(_mod_env) $(_mod_path) $(_mod_fs) $(_mod_enc) $(_mod_re) $(_mod_hash) $(_mod_bytes) $(_mod_uibash) $(_mod_dbsl) $(_mod_dbmar) $(_mod_dblm) $(_mod_math_gpu))
RECIPE := $(if $(RECIPE_TOKENS),$(subst $(space),$(comma),$(RECIPE_TOKENS)),(none))

# Recurse with the same feature flags + verbosity.
MAKE_REC = $(MAKE) V=$(V) UIWEB=$(UIWEB) tls=$(tls) WEBVIEW_ROOT=$(WEBVIEW_ROOT) WEBVIEW2_INCLUDE=$(WEBVIEW2_INCLUDE) \
	http=$(http) dom=$(dom) dom_compile=$(dom_compile) \
	env=$(env) path=$(path) fs=$(fs) enc=$(enc) re=$(re) re_compile=$(re_compile) hash=$(hash) bytes=$(bytes) uibash=$(uibash) dbsl=$(dbsl) dbsl_compile=$(dbsl_compile) dbmar=$(dbmar) dbmar_compile=$(dbmar_compile) dblm=$(dblm) math_gpu=$(math_gpu) VULKAN_CFLAGS=$(VULKAN_CFLAGS) VULKAN_LIBS=$(VULKAN_LIBS)

ifeq ($(V),1)
step_begin = :
step_end = :
step_skip = :
announce = :
done_msg = :
else
step_begin = printf '  %-20s\n' "$(1)"
step_end = echo OK
step_skip = printf '  %-20s\n' "$(1)"; echo SKIP
announce = echo "$(1)"
done_msg = echo "done: $(1)"
endif
ifneq ($(TEST_MJS_ORCHESTRATE),)
step_begin = :
step_end = :
endif

# MinGW default stack (~1MB) is too small for current flvm/flatl on Windows:
# STATUS_STACK_OVERFLOW (0xC00000FD) is reported by MSYS2 as exit 127.
# --export-dynamic is ELF-only; PE ld warns and ignores it.
ifeq ($(OS),Windows_NT)
FLC_LDFLAGS ?= -Wl,--stack,8388608
EXPORT_DYNAMIC =
else
FLC_LDFLAGS ?=
EXPORT_DYNAMIC = -Wl,--export-dynamic
endif

BINDIR  = bin
ifeq ($(OS),Windows_NT)
    EXEEXT = .exe
PORT_SRC = src/port/flat_port_win.c
else
EXEEXT =
PORT_SRC = src/port/flat_port_posix.c
LDFLAGS += -lutil
endif

# Optional native UIWeb backend. The default build remains C-only and links
# the disabled stub. The native WebView2 adapter is currently implemented
# only for Windows/MSYS2; other platforms fail at Makefile evaluation when
# UIWEB=1 is requested. Both configurations produce the same bin/flvm[.exe]
# paths; the config stamp below forces relinking when UIWEB changes.
UIWEB ?= 0
WEBVIEW_ROOT ?= external/webview
WEBVIEW2_INCLUDE ?= external/webview2/build/native/include
WEBVIEW_TAG ?= 0.12.0
WEBVIEW2_NUGET_VERSION ?= 1.0.3650.58
WEBVIEW_HEADER = $(WEBVIEW_ROOT)/core/include/webview/webview.h
WEBVIEW2_HEADER = $(WEBVIEW2_INCLUDE)/WebView2.h
UIWEB_STUB_SRC = src/platform/flat_uiweb_native_stub.c
UIWEB_NATIVE_OBJ =
UIWEB_NATIVE_LIBS =
ifeq ($(OS),Windows_NT)
  UIWEB_PLATFORM = windows
else
  UIWEB_PLATFORM = $(shell uname -s 2>/dev/null | tr '[:upper:]' '[:lower:]')
  ifeq ($(strip $(UIWEB_PLATFORM)),)
    UIWEB_PLATFORM = unknown
  endif
endif
ifeq ($(UIWEB),1)
  ifneq ($(OS),Windows_NT)
    $(error uiweb not yet implemented on platform=$(UIWEB_PLATFORM))
  endif
  UIWEB_STUB_SRC =
  UIWEB_NATIVE_OBJ = $(BINDIR)/flat_uiweb_native_windows.o
  UIWEB_NATIVE_LIBS = -lstdc++ -ladvapi32 -lole32 -lshell32 -lshlwapi -luser32 -lversion
  # So flc/flatl register `use native uiweb` (same as FLAT_WASM_BUILD on WASM).
  CFLAGS += -DFLAT_UIWEB_WINDOWS_BACKEND
  # Fetch header-only deps before compiling the C++ adapter (needs curl + unzip on PATH).
  $(BINDIR)/flat_uiweb_native_windows.o: | fetch-uiweb-deps
else ifneq ($(UIWEB),0)
  $(error UIWEB must be 0 or 1)
endif
STR_SRC = src/common/flat_str.c
PORT_LIB = $(STR_SRC) $(PORT_SRC)
FB_SRC  = src/common/fb_format.c src/common/fb_v7_writer.c src/common/fb_v7_loader.c src/common/fb_v7_code.c src/common/fb_v7_values.c
FB_TOOL_SRC = $(FB_SRC) src/common/flat_locale.c src/common/flat_assign.c src/common/flat_schema.c \
              src/common/flat_runtime_limits.c \
              src/common/flat_slot_type.c src/common/flat_list_typed.c src/common/flat_list_shape.c \
              src/common/flat_number.c \
              src/common/value_pool.c \
              src/common/value_collection.c src/common/value_live.c
DISASM_SRC = src/common/flat_disasm.c
FBDUMP_SRCS = src/fbdump/main.c $(DISASM_SRC) $(FB_TOOL_SRC) $(NATIVE_FLC_SRC)
NATIVE_VM_PLUGIN = src/lib/native_plugin_host.c
ifeq ($(OS),Windows_NT)
NATIVE_VM_MATH = src/lib/mod_math_trig.c src/lib/mod_math_stats.c src/lib/mod_math_mdim.c \
                 src/lib/mod_math.c src/lib/flat_math_calc.c src/lib/flat_math_units.c \
                 src/lib/mod_list.c \
                 src/lib/mod_list_values_to.c src/lib/mod_obj.c \
                 src/lib/mod_csv.c
VM_EXTRA_LIBS = -lws2_32 $(FFI_LINK_LIBS)
PLUGIN_TARGET =
else
CFLAGS += -pthread
NATIVE_VM_MATH =
VM_EXTRA_LIBS = -ldl -pthread $(FFI_LINK_LIBS)
PLUGIN_TARGET = $(BINDIR)/libflat_math_trig.so $(BINDIR)/libflat_math_stats.so \
                $(BINDIR)/libflat_math_mdim.so $(BINDIR)/libflat_math.so $(BINDIR)/libflat_list.so \
                $(BINDIR)/libflat_obj.so $(BINDIR)/libflat_csv.so
PLUGIN_COMMON_SRCS = src/common/flat_locale.c src/lib/native_util.c src/lib/native_parse_rhs.c src/common/flat_native_tag_common.c \
               src/common/flat_native_tag_runtime.c src/common/value_parse.c src/common/value_ops.c \
               src/common/flat_lit.c \
               src/common/value_json.c src/common/flat_number.c src/common/flat_runtime_limits.c src/common/value_pool.c \
               src/common/value_collection.c src/common/value_live.c src/common/flat_assign.c \
               src/common/flat_obj_path.c src/common/flat_schema.c src/common/flat_slot_type.c \
               src/common/flat_list_typed.c src/common/flat_list_shape.c src/common/flat_str.c
PLUGIN_TRIG_SRCS = src/lib/plugin_math_trig_entry.c src/lib/mod_math_trig.c $(PLUGIN_COMMON_SRCS)
PLUGIN_STATS_SRCS = src/lib/plugin_math_stats_entry.c src/lib/mod_math_stats.c $(PLUGIN_COMMON_SRCS)
PLUGIN_MDIM_SRCS = src/lib/plugin_math_mdim_entry.c src/lib/mod_math_mdim.c $(PLUGIN_COMMON_SRCS)
# flat_rng lives in flvm/flatl (shared process RNG for math.random + hash.randomBytes).
# Do not link a second copy into the math plugin.
PLUGIN_MATH_SRCS = src/lib/plugin_math_entry.c src/lib/mod_math.c src/lib/flat_math_calc.c \
               src/lib/flat_math_units.c \
               $(PLUGIN_COMMON_SRCS)
PLUGIN_LIST_SRCS = src/lib/plugin_list_entry.c src/lib/mod_list.c src/lib/mod_list_values_to.c \
               $(PLUGIN_COMMON_SRCS)
PLUGIN_OBJ_SRCS = src/lib/plugin_obj_entry.c src/lib/mod_obj.c $(PLUGIN_COMMON_SRCS)
PLUGIN_CSV_SRCS = src/lib/plugin_csv_entry.c src/lib/mod_csv.c src/common/flat_csv.c \
               src/common/flat_csv_runtime.c src/common/flat_file.c $(PLUGIN_COMMON_SRCS)
PLUGIN_MATH_GPU_SRCS = src/lib/plugin_math_gpu_entry.c src/lib/mod_math_gpu.c \
               src/lib/flat_math_gpu_runtime.c src/lib/flat_math_gpu_calc.c \
               src/lib/flat_math_gpu_ir.c $(PLUGIN_COMMON_SRCS)
ifeq ($(math_gpu),1)
PLUGIN_TARGET += $(BINDIR)/libflat_math_gpu.so
endif
endif
VM_EXTRA_LIBS += $(MATH_GPU_LIBS)
ifeq ($(http),0)
HTTP_SRC =
HTTP_CFLAGS =
HTTP_LIBS =
ENSURE_LIBZ_1 =
else
HTTP_SRC = src/lib/mod_http.c src/common/flat_http_boundary.c src/http/flat_http_curl.c src/http/flat_ws_transport.c src/http/flat_wss_transport.c src/http/flat_ws_event_client.c src/http/flat_ws_server_transport.c src/http/flat_ws_peer_transport.c src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c src/http/flat_ws_server_registry.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_session.c src/tunnel/flat_tunnel_ws_adapter.c src/tunnel/flat_tunnel_ws_gateway.c src/tunnel/flat_tunnel_ws_native.c src/tunnel/flat_tunnel_ws_relay.c src/tunnel/flat_tunnel_destination_policy.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_connector.c src/tunnel/flat_tunnel_tcp_open.c src/tunnel/flat_tunnel_tcp_forward.c src/tunnel/flat_tunnel_tcp_listener.c src/tunnel/flat_tunnel_udp_bridge.c src/tunnel/flat_tunnel_tcp_bridge.c src/tunnel/flat_tunnel_runtime_tcp_client.c src/tunnel/flat_tunnel_runtime_udp_client.c
HTTP_CFLAGS ?= $(shell pkg-config --cflags libcurl 2>/dev/null)
HTTP_LIBS ?= $(shell pkg-config --libs libcurl 2>/dev/null || echo -lcurl)
# MSYS2 UCRT64: libcurl PE imports libz-1.dll; mingw zlib package ships zlib1.dll.
ENSURE_LIBZ_1 =
ifeq ($(MSYSTEM),UCRT64)
ENSURE_LIBZ_1 = ensure-libz-1
endif
ifneq ($(findstring ucrt64,$(MINGW_PREFIX)),)
ENSURE_LIBZ_1 = ensure-libz-1
endif
endif
# flat_env.c is core VM/runtime infrastructure; only the language module is optional.
ifeq ($(env),0)
ENV_SRC = src/common/flat_env.c
else
ENV_SRC = src/lib/mod_env.c src/common/flat_env.c
endif
ifeq ($(path),0)
PATH_SRC =
else
PATH_SRC = src/lib/mod_path.c
endif
ifeq ($(fs),0)
FS_SRC =
else
FS_SRC = src/lib/mod_fs.c src/common/flat_fs.c
endif
ifeq ($(enc),0)
ENC_SRC =
else
ENC_SRC = src/lib/mod_enc.c
endif
# flat_path always linked (file.sep + path/fs); mod_path optional
FLAT_PATH_SRC = src/common/flat_path.c
# flat_enc always linked (http.basic/form + optional enc); mod_enc optional
FLAT_ENC_SRC = src/common/flat_enc.c
ifneq ($(OS),Windows_NT)
ifneq ($(wasm),1)
PROC_SRC = src/lib/mod_proc.c
else
PROC_SRC =
endif
else
PROC_SRC =
endif
NATIVE_MODS_SRC = src/lib/native_mods.c
NATIVE_VM_SRC = src/lib/native_registry.c src/lib/native_capability.c src/lib/native_util.c src/lib/native_parse_rhs.c \
                src/lib/native_dispatch.c src/lib/mod_panic_ext.c src/lib/mod_guard.c \
                src/lib/flat_date.c src/lib/mod_io.c src/lib/mod_str.c src/lib/mod_json.c src/lib/mod_json_query.c \
                src/lib/mod_date.c src/lib/mod_mem.c src/lib/mod_file.c src/lib/mod_vcx.c \
                src/lib/mod_vcx_dschema.c src/lib/mod_executor.c src/lib/mod_task.c src/lib/mod_channel.c src/lib/mod_mq.c src/lib/mod_sync.c src/lib/mod_uiweb.c src/lib/mod_sockets.c src/lib/mod_tls.c $(PROC_SRC) $(HTTP_SRC) $(DOM_SRC) $(ENV_SRC) $(PATH_SRC) $(FS_SRC) $(ENC_SRC) $(RE_SRC) $(HASH_SRC) $(JWT_SRC) $(JWT_CRYPTO_SRC) $(BYTES_SRC) $(DBSL_SRC) $(DBMAR_SRC) $(DBLM_SRC) $(MATH_GPU_SRC) $(MATH_GPU_NATIVE_SRC) $(UIBASH_SRC) $(FLAT_PATH_SRC) $(FLAT_ENC_SRC) $(NATIVE_MODS_SRC) $(FFI_MOD_SRC) $(NATIVE_VM_MATH) $(NATIVE_VM_PLUGIN)
NATIVE_FLC_SRC = src/lib/native_registry.c src/lib/native_util.c $(NATIVE_MODS_SRC) src/common/flat_native_tag_common.c
VM_SRC  = src/common/flat_locale.c src/common/flat_time.c src/common/flat_runtime_log.c src/common/flat_host_config.c src/common/flat_channel.c src/common/flat_mq.c src/common/flat_scheduler_sync.c src/common/flat_wait_graph.c src/common/flat_runtime_barrier.c src/common/flat_shutdown_coordinator.c src/common/flat_runtime.c src/common/flat_runtime_topic.c $(UIWEB_STUB_SRC) src/common/flat_runtime_socket_event.c src/common/flat_runtime_tcp.c src/common/flat_runtime_udp.c src/common/flat_runtime_virtual_udp.c src/common/flat_runtime_virtual_tcp.c src/net/flat_virtual_net.c src/common/flat_io_reactor.c src/common/flat_io_service.c src/net/flat_tcp_transport.c src/net/flat_udp_transport.c src/common/flat_vm_handle.c src/common/vm.c src/common/flat_func_tag.c $(FFI_SRC) \
          src/common/doc_lookup.c src/common/flat_number.c \
          src/common/flat_runtime_limits.c \
          src/common/value_pool.c \
          src/common/value_collection.c src/common/value_live.c src/common/flat_assign.c \
          src/common/flat_slot_type.c src/common/flat_list_typed.c src/common/flat_list_shape.c \
          src/common/flat_schema.c \
          src/common/flat_dynamic_bind.c \
          src/common/value_ops.c src/common/flat_lit.c src/common/flat_rng.c src/common/flat_obj_path.c \
          src/common/flat_vcx.c src/common/flat_executor.c \
          src/common/value_parse.c src/common/value_format.c src/common/value_io.c \
          src/common/flat_native_tag_common.c src/common/flat_native_tag_runtime.c \
          src/common/value_json.c src/common/flat_json_binary.c src/common/flat_file.c src/common/flat_csv.c src/common/flat_csv_runtime.c \
          src/common/flat_io_ctx.c src/common/flat_memstream.c \
          $(STR_SRC) $(NATIVE_VM_SRC)

# Native TLS transport is backed by OpenSSL. Set tls=0 to build without the
# TLS transport (the WASM build always uses tls=0 and its browser WebSocket path).
tls ?= 1
ifeq ($(tls),1)
TLS_CFLAGS := $(shell pkg-config --cflags openssl 2>/dev/null)
TLS_LIBS := $(shell pkg-config --libs openssl 2>/dev/null)
ifeq ($(strip $(TLS_LIBS)),)
$(error TLS is enabled (tls=1) but OpenSSL was not found by pkg-config; install OpenSSL development files or build with tls=0)
endif
CPPFLAGS += -DFLAT_WITH_TLS=1 $(TLS_CFLAGS)
VM_SRC += src/tls/flat_tls.c src/tls/flat_tls_stream.c src/tls/flat_runtime_tls_listener.c
VM_EXTRA_LIBS += $(TLS_LIBS)
else
CPPFLAGS += -DFLAT_WITH_TLS=0
endif

ifeq ($(jwt),1)
ifeq ($(OS),Windows_NT)
JWT_CRYPTO_PLATFORM_LIBS = -lbcrypt
endif
VM_EXTRA_LIBS += $(JWT_CRYPTO_LIBS) $(JWT_CRYPTO_PLATFORM_LIBS)
endif

ifeq ($(dbsl),1)
CPPFLAGS += $(DBSL_CFLAGS)
VM_EXTRA_LIBS += $(DBSL_LIBS)
endif
ifeq ($(dbmar),1)
CPPFLAGS += $(DBMAR_CFLAGS)
VM_EXTRA_LIBS += $(DBMAR_LIBS)
endif
ifeq ($(dblm),1)
CPPFLAGS += $(DBLM_CFLAGS)
endif

# Reuse the native VM/runtime objects across the many C integration harnesses.
# Each harness still compiles and links its own test source; only the identical
# FB/VM/platform translation units are shared. The config stamp invalidates the
# cache when compiler or feature flags change (including sanitizer builds).
FLVM_TEST_EXTRA_CPPFLAGS = $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(JWT_CRYPTO_CFLAGS) $(DBSL_CFLAGS) $(DBMAR_CFLAGS) $(DBLM_CFLAGS)
# A flag-specific object directory avoids stale sanitizer/feature builds without
# touching a stamp on every recursive `make test-*` invocation.
FLVM_TEST_CONFIG_KEY := $(shell { printf '%s\n' '$(CC)|$(CPPFLAGS)|$(CFLAGS)|$(LDFLAGS)|$(FLVM_TEST_EXTRA_CPPFLAGS)|$(VM_EXTRA_LIBS)|UIWEB=$(UIWEB)|tls=$(tls)|$(http),$(dom),$(dom_compile),$(env),$(path),$(fs),$(enc),$(re),$(re_compile),$(hash),$(bytes),$(dbsl),$(dbsl_compile),$(dbmar),$(dbmar_compile),$(dblm),$(math_gpu)'; cksum Makefile; } | cksum | awk '{print $$1 "_" $$2}')
FLVM_TEST_OBJDIR = $(BINDIR)/test-obj/$(FLVM_TEST_CONFIG_KEY)
TEST_FB_DIR = $(BINDIR)/test-fb
FLVM_TEST_COMMON_SRC = $(FB_SRC) $(VM_SRC) $(PORT_SRC)
# Host-compiler tests of the Emscripten single-thread shim do not exercise JWT.
# Exclude its platform entropy adapter and TF-PSA archive: __EMSCRIPTEN__ here is
# only selecting the synchronization branch, not compiling an actual WASM target.
WASM_SYNC_TEST_VM_SRC = $(filter-out $(JWT_SRC) $(JWT_CRYPTO_SRC),$(VM_SRC))
WASM_SYNC_TEST_LIBS = $(filter-out -pthread $(JWT_CRYPTO_LIBS) $(JWT_CRYPTO_PLATFORM_LIBS),$(VM_EXTRA_LIBS))
FLVM_TEST_COMMON_OBJ = $(patsubst %.c,$(FLVM_TEST_OBJDIR)/%.o,$(FLVM_TEST_COMMON_SRC)) $(UIWEB_NATIVE_OBJ)
ifneq ($(filter 1,$(jwt)),)
FLVM_TEST_COMMON_PREREQS = $(FLVM_TEST_COMMON_OBJ) $(TF_PSA_CRYPTO_LIB)
else
FLVM_TEST_COMMON_PREREQS = $(FLVM_TEST_COMMON_OBJ)
endif
FLVM_TEST_COMMON_OBJ_TESTING = $(filter-out $(FLVM_TEST_OBJDIR)/src/common/flat_runtime.o $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_tcp.o $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_udp.o $(FLVM_TEST_OBJDIR)/src/tls/flat_runtime_tls_listener.o,$(FLVM_TEST_COMMON_OBJ)) $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_testing.o $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_tcp_testing.o $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_udp_testing.o $(FLVM_TEST_OBJDIR)/src/tls/flat_runtime_tls_listener_testing.o

$(FLVM_TEST_OBJDIR):
	@mkdir -p "$@"

$(FLVM_TEST_OBJDIR)/%.o: %.c | $(FLVM_TEST_OBJDIR)
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

$(FLVM_TEST_OBJDIR)/src/common/flat_runtime_testing.o: src/common/flat_runtime.c | $(FLVM_TEST_OBJDIR)
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -DFLAT_RUNTIME_TESTING -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

$(FLVM_TEST_OBJDIR)/src/common/flat_runtime_tcp_testing.o: src/common/flat_runtime_tcp.c | $(FLVM_TEST_OBJDIR)
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -DFLAT_RUNTIME_TESTING -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

$(FLVM_TEST_OBJDIR)/src/common/flat_runtime_udp_testing.o: src/common/flat_runtime_udp.c | $(FLVM_TEST_OBJDIR)
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -DFLAT_RUNTIME_TESTING -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

$(FLVM_TEST_OBJDIR)/src/tls/flat_runtime_tls_listener_testing.o: src/tls/flat_runtime_tls_listener.c | $(FLVM_TEST_OBJDIR)
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -DFLAT_RUNTIME_TESTING -MMD -MP -MF "$(@:.o=.d)" -c "$<" -o "$@"

# Persist compiled test bytecode under bin/ so repeated run_tests executions
# do not recompile unchanged .fl programs. The source-relative layout is kept.
$(TEST_FB_DIR)/%.fb: test/cases/%.fl | $(BINDIR)/flc$(EXEEXT)
	@mkdir -p "$(@D)"
	@$(BINDIR)/flc$(EXEEXT) -o "$@" "$<"

# The standalone WSS native-client harness links only these shared transport
# objects (not the full VM/runtime object set). Keep them in the same
# flag-specific cache so repeated executions do not recompile the transports.
WSS_NATIVE_CLIENT_OBJ = $(addprefix $(FLVM_TEST_OBJDIR)/,src/http/flat_ws_transport.o src/http/flat_wss_transport.o)
WSS_NATIVE_CLIENT_TEST_OBJ = $(FLVM_TEST_OBJDIR)/test/cases/flvm/228_wss_native_client/wss_native_client_test.o
WSS_NATIVE_CLIENT_BIN = $(BINDIR)/test-cc/$(FLVM_TEST_CONFIG_KEY)/flvm/229_wss_public_client_e2e/wss_native_client_server
TEST_BIN ?= $(WSS_NATIVE_CLIENT_BIN)

-include $(FLVM_TEST_COMMON_OBJ:.o=.d) $(WSS_NATIVE_CLIENT_OBJ:.o=.d) $(WSS_NATIVE_CLIENT_TEST_OBJ:.o=.d) $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_testing.d $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_tcp_testing.d $(FLVM_TEST_OBJDIR)/src/common/flat_runtime_udp_testing.d $(FLVM_TEST_OBJDIR)/src/tls/flat_runtime_tls_listener_testing.d

FLAT_TIME_SRC = src/common/flat_time.c
FGIR_SRC = src/common/fgir.c src/common/flat_locale.c src/common/parse.c src/common/link.c src/common/compile.c src/common/fb_version.c src/common/flat_func.c \
               src/common/flat_fb_dense.c src/common/flat_func_tag.c src/common/flat_assign.c src/common/flat_slot_type.c \
               src/common/flat_list_typed.c src/common/flat_list_shape.c src/common/flat_schema.c \
               src/common/flat_number.c src/common/flat_lit.c \
               src/common/value_pool.c \
               src/common/value_collection.c src/common/value_live.c \
               src/common/line_label.c src/common/flat_jump_block.c src/common/flat_block_attr.c \
               src/common/flat_runtime_limits.c \
           src/common/native_use.c src/common/flat_native_tag_validate.c \
           $(FLAT_TIME_SRC) \
           $(STR_SRC) $(NATIVE_FLC_SRC)
FLATL_SRC = src/flatl/main.c src/common/fgir.c src/common/parse.c src/common/link.c src/common/compile.c src/common/fb_version.c \
           src/common/flat_func.c src/common/flat_fb_dense.c src/common/line_label.c src/common/flat_jump_block.c \
           src/common/flat_block_attr.c \
           src/common/native_use.c src/common/flat_native_tag_validate.c $(FB_SRC) $(VM_SRC) $(PORT_SRC)

MIN_OK_FB = test/cases/flvm/001_min_ok/min_ok.fb examples/min_ok.fb

# Default: compile only (does not run tests)
.DEFAULT_GOAL := all

.PHONY: all help clean clean-fb test test-mjs test-all test-bench test-perf test-dblm-perf-cross-platform test-flatl fixtures tools flvm flvm-minimal flc flatl mkfb fbdump test-fb7-writer test-fb7-loader test-fb7-code test-fb7-values test-fb7-container run_tests gen_doc_site docs io_generate_tests json_generate_tests date_generate_tests rebuild rebuild-native fleditor-wasm fleditor-node-check fleditor-serve fleditor-stop fleditor-serve-forced fleditor-smoke fleditor-dbmar-sql-smoke fleditor-layout-smoke fleditor-monitoring-smoke fleditor-monitoring-performance-smoke fleditor-monitoring-perf fleditor-shutdown-smoke fleditor-shutdown-diagnostics-smoke fleditor-task-lifecycle-diagnostics-smoke fleditor-theme-smoke fleditor-networking-smoke fleditor-project-smoke fleditor-project-archive-smoke fleditor-hex-smoke fleditor-csv-smoke fleditor-jsonl-smoke fleditor-jsonl-adv-filter-smoke fleditor-wasm-csv-smoke fleditor-wasm-api-smoke fleditor-wasm-test fleditor-wasm-dblm-smoke fleditor-examples-smoke fleditor-dbsl-docs-smoke fleditor-dblm-docs-smoke fleditor-block-map-smoke fleditor-wasm-smoke fleditor-wasm-jwt-smoke fleditor-wasm-jwt-interop fleditor-wasm-env-smoke fleditor-wasm-multifile-smoke fleditor-wasm-websocket-smoke fleditor-wasm-websocket-e2e fleditor-remote-tunnel-setup-smoke fleditor-uiweb-smoke test-remote-tunnel test-remote-tunnel-wasm raw-tcp-echo-demo raw-udp-request-reply-demo test-websocket-server-listener test-tcp-transport test-udp-transport test-runtime-tcp-event-bridge test-runtime-udp-event-bridge test-virtual-network-stats fleditor-rebuild ensure-libz-1 tf-psa-crypto-native fleditor-wasm-dbmar-e2e

help:
	@echo "flatL Makefile — run from repo root"
	@echo ""
	@echo "Build (compile only, no tests executed):"
	@echo "  make              same as make all"
	@echo "  make all          bin/flc, bin/flvm, bin/flatl, bin/run_tests, bin/port_check, … + fixtures"
	@echo "  make flvm-minimal fast native flvm build with optional modules/transports disabled"
	@echo "  make tools        bin/flc, bin/flvm, bin/flatl, bin/mkfb, bin/fbdump"
	@echo "  make fbdump       bytecode disassembler only"
	@echo "  dbsl=1            enable bundled native SQLite dependency (default)"
	@echo "  dbsl_compile=0    link system SQLite via pkg-config instead of bundled source"
	@echo "  dbsl=0            disable SQLite dependency"
	@echo "  dbmar=0           disable MariaDB/MySQL native client (default)"
	@echo "  dbmar=1           enable dbmar; dbmar_compile=1 bundles Connector/C (needs cmake)"
	@echo "  dbmar_compile=0   link system libmariadb via pkg-config"
	@echo "  make flvm         rebuild VM only (same bin/flvm[.exe] in both modes)"
	@echo "  make UIWEB=1 flvm enable native Windows WebView2 in that same flvm executable"
	@echo "  make UIWEB=0 flvm build the standard C-only flvm executable (default)"
	@echo "  UIWEB=0|1 selects the backend; both modes use the same bin/flvm[.exe] path"
	@echo "  make flc          rebuild compiler only"
	@echo "  make flat-tunnel-relay  build standalone native FLT1 WebSocket relay service (POSIX)"
	@echo "  make raw-tcp-echo-demo  build POSIX two-process TCP echo demonstration host"
	@echo "  make flatl        rebuild driver (compile/run/crun) only"
	@echo "  make mkfb         rebuild fixture helper only"
	@echo "  make run_tests    rebuild test runner only"
	@echo "  make fixtures     regenerate min_ok.fb examples"
	@echo "  make rebuild      clean + all; fleditor-wasm if emcc on PATH"
	@echo "  make rebuild-native  clean + all only (never runs emcc)"
	@echo "  make tf-psa-crypto-native  build vendored TF-PSA-Crypto 1.3.0 for JWT"
	@echo ""
	@echo "Verbosity:"
	@echo "  make / make rebuild     quiet progress (recipe + OK/SKIP steps)"
	@echo "  make V=1 …              show full compiler / tool command lines"
	@echo "  recipe marks: name+ bundled/in-tree, name* system lib, bare=no link mode"
	@echo ""
	@echo "Optional modules (pass on the same make line; lowercase):"
	@echo "  http=0            build without native http / libcurl"
	@echo "  env=0 path=0 fs=0 enc=0 re=0 hash=0 bytes=0 dbsl=0  omit optional modules"
	@echo "  make rebuild http=0"
	@echo "  make flvm http=0   (prefer rebuild when toggling http)"
	@echo "  dom_compile=1     default: bundle Lexbor from external/lexbor"
	@echo "  dom_compile=0     build without DOM (or dom=1 for system Lexbor)"
	@echo "  re_compile=1      default: bundle PCRE2 from external/pcre2"
	@echo "  re_compile=0      build without re (or re=1 for system libpcre2-8)"
	@echo "  dbsl=1 dbsl_compile=1  default: bundle SQLite 3.55.0 for native builds"
	@echo "  dbsl_compile=0    link system SQLite via pkg-config sqlite3"
	@echo "  dbsl=0            omit SQLite dependency"
	@echo "  dblm=1            bundle LMDB ordered key/value module (default; shown as dblm+)"
	@echo "  dblm=0            omit LMDB dependency and module"
	@echo "  make rebuild | make rebuild dom_compile=0 | make rebuild dom=0"
	@echo "  flc|flvm|flatl --mods   list modules built into the binary"
	@echo ""
	@echo "Test generators (rewrite committed cases under test/cases/):"
	@echo "  make io_generate_tests    bin/io_generate_tests → test/cases/io/*"
	@echo "  make json_generate_tests  bin/json_generate_tests → test/cases/json/*"
	@echo "  make date_generate_tests  scripts/gen_date_tests.py → test/cases/date/*"
	@echo ""
	@echo "Docs site (doc_src/index.json → docs/doc_site/, incl. fleditor Docs link):"
	@echo "  make docs | make gen_doc_site   run bin/gen_doc_site"
	@echo ""
	@echo "Fleditor (browser playground under docs/fleditor_site/):"
	@echo "  make fleditor-wasm                 Emscripten → docs/fleditor_site/wasm/ (needs emcc)"
	@echo "  make fleditor-rebuild              same as make rebuild (+ refresh browser tip)"
	@echo "  make fleditor-node-check           diagnose Node (WSL1 / Windows node.exe fallback)"
	@echo "  make fleditor-serve                static server (FLEDITOR_HOST=127.0.0.1 FLEDITOR_PORT=8765)"
	@echo "  make fleditor-stop                 stop serve.js on FLEDITOR_PORT"
	@echo "  make fleditor-serve-forced         stop, then serve (override FLEDITOR_HOST / FLEDITOR_PORT)"
	@echo "  make fleditor-smoke                HTTP smoke (serve)"
	@echo "  make fleditor-dbmar-sql-smoke      DBMAR SQL Console request contract (Node)"
	@echo "  make fleditor-layout-smoke         layout smoke (Node)"
	@echo "  make fleditor-uiweb-smoke          UIWeb popup/iframe host smoke (Node)"
	@echo "  make fleditor-monitoring-smoke     Monitoring panel contract smoke (Node)"
	@echo "  make fleditor-theme-smoke          theme smoke (Node)"
	@echo "  make fleditor-project-smoke        project UI smoke (Node)"
	@echo "  make fleditor-hex-smoke            hex editor smokes (Node)"
	@echo "  make fleditor-csv-smoke            CSV table editor smokes (Node)"
	@echo "  make fleditor-jsonl-smoke          JSONL records editor smokes (Node)"
	@echo "  make fleditor-jsonl-adv-filter-smoke  JSONL Adv.Filter query engine (Node)"
	@echo "  make fleditor-wasm-csv-smoke       CSV bytes on MEMFS via WASM (needs fleditor-wasm)"
	@echo "  make fleditor-examples-smoke       examples picker smoke (Node)"
	@echo "  make fleditor-block-map-smoke      Code Map analyzer smoke (Node)"
	@echo "  make fleditor-wasm-smoke           WASM smoke (needs fleditor-wasm)"
	@echo "  make fleditor-wasm-jwt-smoke       focused WASM JWT RSA smoke (needs emcc + Node)"
	@echo "  make fleditor-wasm-jwt-interop     Native <-> WASM JWT RSA roundtrip (needs emcc + Node)"
	@echo "  make fleditor-wasm-env-smoke       WASM env/args contract smoke (needs fleditor-wasm)"
	@echo "  make fleditor-wasm-multifile-smoke WASM multifile smoke (needs fleditor-wasm)"
	@echo "  make fleditor-wasm-order-flow-smoke   WASM user def (order_flow; needs fleditor-wasm)"
	@echo "  make fleditor-wasm-websocket-smoke    browser WebSocket capability smoke (WASM + Node 22+)"
	@echo "  make fleditor-wasm-websocket-e2e      FlatL program WebSocket E2E (WASM + Node 22+)"
	@echo "  make fleditor-remote-tunnel-setup-smoke local relay/echo fixture validation (Node)"
	@echo "  make test-remote-tunnel             run_tests remote_tunnel integ_nat suite (native relay + Node 22+)"
	@echo "  make test-remote-tunnel-wasm       run_tests remote_tunnel_wasm integ_nat suite (WASM + Node 22+, relay binary)"
	@echo "  make test-dbmar-mariadb            Docker MariaDB 3307 + run_tests dbmar_mariadb (needs flvm dbmar=1)"
	@echo "  make test-dbmar-mysql              Docker MySQL 3308 + run_tests dbmar_mysql (needs flvm dbmar=1)"
	@echo "    DBMAR_SKIP_BUILD=1 / DBMAR_SKIP_COMPOSE=1 — skip rebuild or docker compose step"
	@echo ""
	@echo "Note: if sources unchanged, make skips that compile step (no line)."
	@echo "      Failed steps print FAIL (or the compiler error) — use V=1 for full cmds."
	@echo ""
	@echo "Test:"
	@echo "  make test         all + run_tests -v -s --categ=default (excludes bench/slow)"
	@echo "  make test-mjs     all standalone FLEditor .mjs tests (Node + WASM; requires Emscripten)"
	@echo "  make test-all     all + run_tests --categ=all"
	@echo "  make test-bench   all + run_tests --categ=bench"
	@echo "  make test-perf    all + run_tests --each --categ=perf (informational performance baselines)"
	@echo "  make test-dblm-perf-cross-platform  DBLM strategy suite on Native + FLEditor WASM (emcc + Node)"
	@echo "  make test-flatl     all + run_tests --flatl --categ=default"
	@echo "  bin/run_tests -h  filters, -v, -e, -t, -b, -c, -o/--outlive, --list, -w, --flatl (see doc_src/TOOLCHAIN.md)"
	@echo "  bin/run_tests remote_tunnel --categ=integ_nat -v -e"
	@echo "  bin/run_tests remote_tunnel_wasm --categ=integ_nat -v -e"
	@echo ""
	@echo "Clean:"
	@echo "  make clean        remove bin/ and generated min_ok.fb"
	@echo "  make clean-fb     remove *.fb files recursively under bin/test-fb/"
	@echo ""
	@echo "Docs: doc_src/TOOLCHAIN.md  doc_src/FMOD_MODULES.md  |  Pages: docs/"

# POSIX-only two-process demonstration host for the paired raw TCP examples.
ifneq ($(OS),Windows_NT)
RAW_TCP_DEMO_TARGET = $(BINDIR)/raw_tcp_echo_demo$(EXEEXT)
raw-tcp-echo-demo: $(RAW_TCP_DEMO_TARGET)
$(BINDIR)/raw_tcp_echo_demo$(EXEEXT): examples/native_host/raw_tcp_echo_demo_host.c $(FLVM_TEST_COMMON_OBJ) | $(BINDIR)
	@$(call step_begin,raw-tcp-echo-demo)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $@ $< $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	@$(call step_end)
else
RAW_TCP_DEMO_TARGET =
raw-tcp-echo-demo:
	@echo "raw-tcp-echo-demo is currently supported on POSIX hosts only"
endif

# POSIX-only two-process demonstration host for the paired raw UDP examples.
ifneq ($(OS),Windows_NT)
RAW_UDP_DEMO_TARGET = $(BINDIR)/raw_udp_request_reply_demo$(EXEEXT)
raw-udp-request-reply-demo: $(RAW_UDP_DEMO_TARGET)
$(BINDIR)/raw_udp_request_reply_demo$(EXEEXT): examples/native_host/raw_udp_request_reply_demo_host.c $(FLVM_TEST_COMMON_OBJ) | $(BINDIR)
	@$(call step_begin,raw-udp-request-reply-demo)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $@ $< $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	@$(call step_end)
else
RAW_UDP_DEMO_TARGET =
raw-udp-request-reply-demo:
	@echo "raw-udp-request-reply-demo is currently supported on POSIX hosts only"
endif

# Full toolchain binaries + bytecode fixtures (still does not run tests)
all: $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flatl$(EXEEXT) $(BINDIR)/run_tests$(EXEEXT) $(BINDIR)/port_check$(EXEEXT) $(BINDIR)/mkfb$(EXEEXT) $(BINDIR)/fbdump$(EXEEXT) $(BINDIR)/gen_doc_site$(EXEEXT) $(PLUGIN_TARGET) fixtures
ifeq ($(PLUGIN_TARGET),)
	@$(call step_skip,plugins)
endif
	@$(call done_msg,all)

tools: $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flatl$(EXEEXT) $(BINDIR)/mkfb$(EXEEXT) $(BINDIR)/fbdump$(EXEEXT) $(PLUGIN_TARGET)
	@$(call done_msg,tools)

flvm: $(BINDIR)/flvm$(EXEEXT)

# Fast native VM build for compiler/VM work: apply minimal defaults to optional
# modules and transports. Explicit command-line feature arguments to
# `make flvm-minimal` are forwarded unchanged and override those defaults.
# Core VM infrastructure (including flat_env.c) remains.
minimal_feature_arg = $(if $(filter command line,$(origin $(1))),$(1)=$($(1)),$(1)=$(2))
flvm-minimal:
	$(MAKE) flvm \
		$(call minimal_feature_arg,ffi,0) \
		$(call minimal_feature_arg,http,0) \
		$(call minimal_feature_arg,dom,0) \
		$(call minimal_feature_arg,dom_compile,0) \
		$(call minimal_feature_arg,env,0) \
		$(call minimal_feature_arg,path,0) \
		$(call minimal_feature_arg,fs,0) \
		$(call minimal_feature_arg,enc,0) \
		$(call minimal_feature_arg,re,0) \
		$(call minimal_feature_arg,re_compile,0) \
		$(call minimal_feature_arg,hash,0) \
		$(call minimal_feature_arg,jwt,0) \
		$(call minimal_feature_arg,uibash,$(uibash)) \
		$(call minimal_feature_arg,bytes,0) \
		$(call minimal_feature_arg,dbsl,0) \
		$(call minimal_feature_arg,dbsl_compile,0) \
		$(call minimal_feature_arg,dbmar,0) \
		$(call minimal_feature_arg,dbmar_compile,0) \
		$(call minimal_feature_arg,dblm,0) \
		$(call minimal_feature_arg,dblm_trace,0) \
		$(call minimal_feature_arg,tls,0) \
		$(call minimal_feature_arg,UIWEB,0)

flc: $(BINDIR)/flc$(EXEEXT)

flatl: $(BINDIR)/flatl$(EXEEXT)

mkfb: $(BINDIR)/mkfb$(EXEEXT)

.PHONY: test-fb7-writer test-fb7-loader test-fb7-code test-fb7-values test-fb7-code-v2 test-fb7-version test-fb7-container test-fb7-exec test-fb7-exec-minimal test-fb7-guard-semantics test-fb7-native test-fb7-native-calls test-fb7-native-calls-minimal test-fb7-block-calls test-fb7-block-calls-minimal test-fb7-foreach-free test-fb7-foreach-free-minimal test-fb7-for-minimal
test-fb7-writer: $(BINDIR)/test_fb7_writer$(EXEEXT)
	@$(call step_begin,test-fb7-writer)
	@./$(BINDIR)/test_fb7_writer$(EXEEXT)
	@$(call step_end)

test-fb7-loader: $(BINDIR)/test_fb7_loader$(EXEEXT)
	@$(call step_begin,test-fb7-loader)
	@./$(BINDIR)/test_fb7_loader$(EXEEXT)
	@$(call step_end)

test-fb7-code: $(BINDIR)/test_fb7_code$(EXEEXT)
	@$(call step_begin,test-fb7-code)
	@./$(BINDIR)/test_fb7_code$(EXEEXT)
	@$(call step_end)

test-fb7-values: $(BINDIR)/test_fb7_values$(EXEEXT)
	@$(call step_begin,test-fb7-values)
	@./$(BINDIR)/test_fb7_values$(EXEEXT)
	@$(call step_end)

test-fb7-code-v2: $(BINDIR)/test_fb7_code_v2$(EXEEXT)
	@$(call step_begin,test-fb7-code-v2)
	@./$(BINDIR)/test_fb7_code_v2$(EXEEXT)
	@$(call step_end)

test-fb7-version: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/test_fb_version$(EXEEXT)
	@$(call step_begin,test-fb7-version)
	@./$(BINDIR)/test_fb_version$(EXEEXT)
	@sh test/fb7/version_selector.sh ./$(BINDIR)/flc$(EXEEXT)
	@$(call step_end)

test-fb7-container: test-fb7-writer test-fb7-loader test-fb7-code test-fb7-values test-fb7-code-v2 test-fb7-version

test-fb7-exec: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT)
	@$(call step_begin,test-fb7-exec)
	@sh test/fb7/executable_terminal_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@sh test/fb7/guard_semantics_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

# Run the executable FB7 smoke suite with optional native modules/transports disabled.
test-fb7-exec-minimal:
	$(MAKE) test-fb7-exec http=0 dom=0 dom_compile=0 env=0 path=0 fs=0 enc=0 \
		re=0 re_compile=0 hash=0 jwt=0 bytes=0 dbsl=0 dbsl_compile=0 \
		dbmar=0 dbmar_compile=0 dblm=0 tls=0 UIWEB=0

test-fb7-guard-semantics: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT)
	@$(call step_begin,test-fb7-guard-semantics)
	@sh test/fb7/guard_semantics_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-native: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-native)
	@sh test/fb7/native_assign_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-native-calls: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-native-calls)
	@sh test/fb7/native_call_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-block-calls: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-block-calls)
	@sh test/fb7/block_call_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

$(BINDIR)/test_fb7_writer$(EXEEXT): test/fb7/container_writer_smoke.c src/common/fb_v7_writer.c | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/container_writer_smoke.c src/common/fb_v7_writer.c $(LDFLAGS)

$(BINDIR)/test_fb7_loader$(EXEEXT): test/fb7/container_loader_smoke.c src/common/fb_v7_writer.c src/common/fb_v7_loader.c | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/container_loader_smoke.c src/common/fb_v7_writer.c src/common/fb_v7_loader.c $(LDFLAGS)

$(BINDIR)/test_fb7_code$(EXEEXT): test/fb7/code_codec_smoke.c src/common/fb_v7_code.c | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/code_codec_smoke.c src/common/fb_v7_code.c $(LDFLAGS)

$(BINDIR)/test_fb7_values$(EXEEXT): test/fb7/value_bindings_smoke.c src/common/fb_v7_values.c | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/value_bindings_smoke.c src/common/fb_v7_values.c $(LDFLAGS)

$(BINDIR)/test_fb7_code_v2$(EXEEXT): test/fb7/code_values_v2_smoke.c src/common/fb_v7_code.c | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/code_values_v2_smoke.c src/common/fb_v7_code.c $(LDFLAGS)

$(BINDIR)/test_fb_version$(EXEEXT): test/fb7/version_parse_smoke.c src/common/fb_version.c include/fb_version.h | $(BINDIR)
	$(CC) $(CFLAGS) -Iinclude -o $@ test/fb7/version_parse_smoke.c src/common/fb_version.c $(LDFLAGS)

fbdump: $(BINDIR)/fbdump$(EXEEXT)

run_tests: $(BINDIR)/run_tests$(EXEEXT)

io_generate_tests: $(BINDIR)/io_generate_tests$(EXEEXT)
	@$(call step_begin,io_generate_tests)
	$(BINDIR)/io_generate_tests$(EXEEXT)
	@$(call step_end)

json_generate_tests: $(BINDIR)/json_generate_tests$(EXEEXT)
	@$(call step_begin,json_generate_tests)
	find test/cases/json -mindepth 1 -maxdepth 1 -type d -exec rm -rf {} +
	$(BINDIR)/json_generate_tests$(EXEEXT)
	@$(call step_end)

date_generate_tests:
	@$(call step_begin,date_generate_tests)
	python3 scripts/gen_date_tests.py
	@$(call step_end)

# Sequential clean→build so `make -j` cannot delete bin/ while compiling.
rebuild:
	@$(call announce,recipe: $(RECIPE))
	$(MAKE_REC) clean
	$(MAKE_REC) all
	$(MAKE_REC) fleditor-wasm-optional
	@$(call done_msg,rebuild)

rebuild-native:
	@$(call announce,recipe: $(RECIPE))
	$(MAKE_REC) clean
	$(MAKE_REC) all
	@$(call done_msg,rebuild-native)

.PHONY: fleditor-wasm-optional
fleditor-wasm-optional:
	@if command -v emcc >/dev/null 2>&1; then \
		$(MAKE) -f Makefile.wasm V=$(V) http=$(http) dom=$(dom) dom_compile=$(dom_compile) \
			env=$(env) path=$(path) fs=$(fs) enc=$(enc) re=$(re) re_compile=$(re_compile) hash=$(hash) jwt=$(jwt) bytes=$(bytes) dbsl=$(dbsl) dblm=$(dblm) dblm_trace=$(dblm_trace) dbmar=$(dbmar) uibash=$(uibash) fleditor-wasm-clean; \
		$(MAKE) -f Makefile.wasm V=$(V) http=$(http) dom=$(dom) dom_compile=$(dom_compile) \
			env=$(env) path=$(path) fs=$(fs) enc=$(enc) re=$(re) re_compile=$(re_compile) hash=$(hash) jwt=$(jwt) bytes=$(bytes) dbsl=$(dbsl) dblm=$(dblm) dblm_trace=$(dblm_trace) dbmar=$(dbmar) uibash=$(uibash) fleditor-wasm; \
	else \
		if [ "$(V)" = "1" ]; then echo "skipped fleditor-wasm — no emcc on PATH"; \
		else printf '  %-20s ' "fleditor-wasm"; echo SKIP; fi; \
	fi


fixtures: $(MIN_OK_FB)

# Shim for MSYS2 UCRT64 curl↔zlib DLL name mismatch (safe no-op if already present).
ensure-libz-1:
	@zdir="$(or $(MINGW_PREFIX),/ucrt64)/bin"; \
	if [ -f "$$zdir/zlib1.dll" ] && [ ! -e "$$zdir/libz-1.dll" ]; then \
		printf '  %-20s ' "libz-1 shim"; \
		(ln -sf zlib1.dll "$$zdir/libz-1.dll" 2>/dev/null) || cp -f "$$zdir/zlib1.dll" "$$zdir/libz-1.dll"; \
		echo OK; \
	fi

CMAKE ?= $(shell command -v cmake 2>/dev/null || \
	(test -x "$(MINGW_PREFIX)/bin/cmake.exe" && echo "$(MINGW_PREFIX)/bin/cmake.exe") || \
	(test -x /ucrt64/bin/cmake.exe && echo /ucrt64/bin/cmake.exe) || \
	(test -x /mingw64/bin/cmake.exe && echo /mingw64/bin/cmake.exe) || true)

ifeq ($(dbmar),1)
ifeq ($(dbmar_compile),1)
$(DBMAR_CLIENT_A):
	@test -f "$(DBMAR_VENDOR_DIR)/CMakeLists.txt" || { echo "missing $(DBMAR_VENDOR_DIR); see README.md there" >&2; exit 1; }
	@if [ -z "$(CMAKE)" ] || ! command -v "$(CMAKE)" >/dev/null 2>&1 && [ ! -x "$(CMAKE)" ]; then \
		echo "cmake is required to build vendored MariaDB Connector/C (dbmar_compile=1)" >&2; exit 1; fi
	@$(CMAKE) -S "$(DBMAR_VENDOR_DIR)" -B "$(DBMAR_BUILD_DIR)" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=OFF \
		-DWITH_SSL=OPENSSL -DWITH_CURL=OFF -DWITH_UNIT_TESTS=OFF \
		-DCLIENT_PLUGIN_CACHING_SHA2_PASSWORD=STATIC \
		-DCLIENT_PLUGIN_SHA256_PASSWORD=STATIC
	@$(CMAKE) --build "$(DBMAR_BUILD_DIR)" --target mariadbclient -j $$(nproc 2>/dev/null || echo 4)
endif
endif

# Keep one output path for both modes. Update the stamp at Makefile-parse time
# only when the selected backend changes, so switching UIWEB relinks the same
# executable without forcing a relink on every ordinary `make flvm` invocation.
UIWEB_BUILD_CONFIG_STAMP = $(BINDIR)/.uiweb-build-config
$(shell mkdir -p "$(BINDIR)"; printf '%s\n' 'UIWEB=$(UIWEB)' 'OS=$(OS)' 'WEBVIEW_ROOT=$(WEBVIEW_ROOT)' 'WEBVIEW2_INCLUDE=$(WEBVIEW2_INCLUDE)' > "$(UIWEB_BUILD_CONFIG_STAMP).tmp"; _new=$$(cat "$(UIWEB_BUILD_CONFIG_STAMP).tmp" 2>/dev/null); _old=$$(cat "$(UIWEB_BUILD_CONFIG_STAMP)" 2>/dev/null); if [ "$$_new" != "$$_old" ]; then mv -f "$(UIWEB_BUILD_CONFIG_STAMP).tmp" "$(UIWEB_BUILD_CONFIG_STAMP)"; else rm -f "$(UIWEB_BUILD_CONFIG_STAMP).tmp"; fi)

# Optional native modules (dbmar, dbsl, …) change CPPFLAGS/LDFLAGS; stamp forces flvm/flc relink
# when toggling dbmar=0/1 without touching sources (same idea as UIWEB_BUILD_CONFIG_STAMP).
NATIVE_MODULE_CONFIG_STAMP = $(BINDIR)/.native-module-config
$(shell mkdir -p "$(BINDIR)"; printf '%s\n' \
	'dbmar=$(dbmar)' 'dbmar_compile=$(dbmar_compile)' \
	'dbsl=$(dbsl)' 'dbsl_compile=$(dbsl_compile)' 'dblm=$(dblm)' 'math_gpu=$(math_gpu)' \
	'http=$(http)' 'dom=$(dom)' 'dom_compile=$(dom_compile)' \
	'env=$(env)' 'path=$(path)' 'fs=$(fs)' 'enc=$(enc)' \
	're=$(re)' 're_compile=$(re_compile)' 'hash=$(hash)' 'jwt=$(jwt)' \
	'bytes=$(bytes)' 'tls=$(tls)' 'uibash=$(uibash)' \
	> "$(NATIVE_MODULE_CONFIG_STAMP).tmp"; \
	_new=$$(cat "$(NATIVE_MODULE_CONFIG_STAMP).tmp" 2>/dev/null); \
	_old=$$(cat "$(NATIVE_MODULE_CONFIG_STAMP)" 2>/dev/null); \
	if [ "$$_new" != "$$_old" ]; then mv -f "$(NATIVE_MODULE_CONFIG_STAMP).tmp" "$(NATIVE_MODULE_CONFIG_STAMP)"; else rm -f "$(NATIVE_MODULE_CONFIG_STAMP).tmp"; fi)

ifeq ($(jwt),1)
# Prefer explicit CMAKE=, then PATH, then MSYS2 UCRT64/MINGW prefix.
CMAKE ?= $(shell command -v cmake 2>/dev/null || \
	(test -x "$(MINGW_PREFIX)/bin/cmake.exe" && echo "$(MINGW_PREFIX)/bin/cmake.exe") || \
	(test -x /ucrt64/bin/cmake.exe && echo /ucrt64/bin/cmake.exe) || \
	(test -x /mingw64/bin/cmake.exe && echo /mingw64/bin/cmake.exe) || true)
.PHONY: tf-psa-crypto-native
$(TF_PSA_CRYPTO_LIB): $(TF_PSA_CRYPTO_SOURCE_FILES) $(TF_PSA_CRYPTO_ROOT)/configs/flatl-jwt-config.h
	@test -f "$(TF_PSA_CRYPTO_ROOT)/CMakeLists.txt" || { echo "missing vendored TF-PSA-Crypto 1.3.0 at $(TF_PSA_CRYPTO_ROOT)" >&2; exit 1; }
	@if [ -z "$(CMAKE)" ] || ! command -v "$(CMAKE)" >/dev/null 2>&1 && [ ! -x "$(CMAKE)" ]; then \
		echo "jwt=1 needs cmake to build vendored TF-PSA-Crypto." >&2; \
		echo "  MSYS2 UCRT64: pacman -S mingw-w64-ucrt-x86_64-cmake" >&2; \
		echo "  or: make jwt=0 rebuild" >&2; \
		exit 127; \
	fi
	@"$(CMAKE)" -S "$(TF_PSA_CRYPTO_ROOT)" -B "$(TF_PSA_CRYPTO_BUILD_DIR)" \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER="$(CC)" \
		-DCMAKE_RULE_MESSAGES=OFF -DCMAKE_TARGET_MESSAGES=OFF \
		-DGEN_FILES=OFF -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF \
		-DUSE_STATIC_TF_PSA_CRYPTO_LIBRARY=ON -DUSE_SHARED_TF_PSA_CRYPTO_LIBRARY=OFF \
		-DDISABLE_PACKAGE_CONFIG_AND_INSTALL=ON -DTF_PSA_CRYPTO_FATAL_WARNINGS=OFF \
		-DTF_PSA_CRYPTO_CONFIG_FILE="$(TF_PSA_CRYPTO_CONFIG)" -Wno-deprecated >/dev/null
	@$(call step_begin,tf-psa-crypto-native)
	@"$(CMAKE)" --build "$(TF_PSA_CRYPTO_BUILD_DIR)" --parallel $(CMAKE_BUILD_JOBS)
	@test -f "$@"
	@$(call step_end)

tf-psa-crypto-native: $(TF_PSA_CRYPTO_LIB)
endif

$(BINDIR)/flvm$(EXEEXT): src/flvm/main.c $(FB_SRC) $(VM_SRC) $(PORT_SRC) $(UIWEB_NATIVE_OBJ) $(UIWEB_BUILD_CONFIG_STAMP) $(NATIVE_MODULE_CONFIG_STAMP) $(if $(filter 1,$(jwt)),$(TF_PSA_CRYPTO_LIB),) $(if $(and $(filter 1,$(dbmar)),$(filter 1,$(dbmar_compile))),$(DBMAR_CLIENT_A),) | $(BINDIR) $(ENSURE_LIBZ_1)
	@$(call step_begin,flvm)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ src/flvm/main.c $(FB_SRC) $(VM_SRC) $(PORT_SRC) $(UIWEB_NATIVE_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	@$(call step_end)

$(BINDIR)/libflat_math_trig.so: $(PLUGIN_TRIG_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-math-trig)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_TRIG_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_math_stats.so: $(PLUGIN_STATS_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-math-stats)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_STATS_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_math_mdim.so: $(PLUGIN_MDIM_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-math-mdim)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_MDIM_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_math_gpu.so: $(PLUGIN_MATH_GPU_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-math-gpu)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_MATH_GPU_SRCS) $(LDFLAGS) $(MATH_GPU_LIBS) -lm
	@$(call step_end)

$(BINDIR)/libflat_math.so: $(PLUGIN_MATH_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-math)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_MATH_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_list.so: $(PLUGIN_LIST_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-list)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_LIST_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_obj.so: $(PLUGIN_OBJ_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-obj)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_OBJ_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/libflat_csv.so: $(PLUGIN_CSV_SRCS) | $(BINDIR)
	@$(call step_begin,plugin-csv)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(PLUGIN_CSV_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/flc$(EXEEXT): src/flc/main.c $(FGIR_SRC) $(FB_SRC) $(DISASM_SRC) $(PORT_SRC) $(NATIVE_MODULE_CONFIG_STAMP) | $(BINDIR)
	@$(call step_begin,flc)
	$(CC) $(CFLAGS) -o $@ src/flc/main.c $(FGIR_SRC) $(FB_SRC) $(DISASM_SRC) $(PORT_SRC) $(LDFLAGS) $(FLC_LDFLAGS) -lm
	@if [ -d "$(TEST_FB_DIR)" ]; then find "$(TEST_FB_DIR)" -type f -name '*.fb' -exec rm -f {} +; fi
	@$(call step_end)

$(BINDIR)/fbdump$(EXEEXT): $(FBDUMP_SRCS) | $(BINDIR)
	@$(call step_begin,fbdump)
	$(CC) $(CFLAGS) -o $@ $(FBDUMP_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/flatl$(EXEEXT): $(FLATL_SRC) $(UIWEB_NATIVE_OBJ) $(UIWEB_BUILD_CONFIG_STAMP) $(if $(filter 1,$(jwt)),$(TF_PSA_CRYPTO_LIB),) | $(BINDIR) $(ENSURE_LIBZ_1)
	@$(call step_begin,flatl)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(FLATL_SRC) $(UIWEB_NATIVE_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	@$(call step_end)

$(BINDIR)/mkfb$(EXEEXT): src/mkfb/main.c $(FB_TOOL_SRC) $(NATIVE_FLC_SRC) | $(BINDIR)
	@$(call step_begin,mkfb)
	$(CC) $(CFLAGS) -o $@ src/mkfb/main.c $(FB_TOOL_SRC) $(NATIVE_FLC_SRC) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/gen_doc_site$(EXEEXT): $(GEN_DOC_SITE_SRCS) include/gen_doc_index.h | $(BINDIR)
	@$(call step_begin,gen_doc_site)
	$(CC) $(CFLAGS) -o $@ $(GEN_DOC_SITE_SRCS) $(LDFLAGS)
	chmod +x $@
	@$(call step_end)

docs gen_doc_site: $(BINDIR)/gen_doc_site$(EXEEXT)
	@$(call step_begin,docs)
	$(FLEDITOR_TEST_NODE) tools/doc_enrich_index.mjs
	chmod +x $(BINDIR)/gen_doc_site$(EXEEXT)
	$(BINDIR)/gen_doc_site$(EXEEXT)
	@$(call step_end)

RUN_TESTS_SRCS = \
	src/run_tests/main.c \
	src/run_tests/discover.c \
	src/run_tests/case.c \
	src/run_tests/shared.c \
	src/run_tests/parallel.c \
	src/common/repo.c \
	$(FLAT_TIME_SRC) \
	$(PORT_LIB)

$(BINDIR)/run_tests$(EXEEXT): $(RUN_TESTS_SRCS) | $(BINDIR)
	@$(call step_begin,run_tests)
	$(CC) $(CFLAGS) -o $@ $(RUN_TESTS_SRCS) $(LDFLAGS) -lm
	@$(call step_end)

$(BINDIR)/port_check$(EXEEXT): src/port_check/main.c $(STR_SRC) | $(BINDIR)
	@$(call step_begin,port_check)
	$(CC) $(CFLAGS) -o $@ src/port_check/main.c $(STR_SRC) $(LDFLAGS)
	@$(call step_end)

GEN_REPO_SRCS = src/common/repo.c $(PORT_LIB)

GEN_DOC_SITE_SRCS = src/gen_doc_site/main.c src/gen_doc_site/index_json.c src/gen_doc_site/emit.c \
                      src/gen_doc_site/fs_util.c $(GEN_REPO_SRCS)

$(BINDIR)/io_generate_tests$(EXEEXT): src/io_generate_tests/main.c $(GEN_REPO_SRCS) | $(BINDIR)
	@$(call step_begin,io_generate_tests.bin)
	$(CC) $(CFLAGS) -o $@ src/io_generate_tests/main.c $(GEN_REPO_SRCS) $(LDFLAGS)
	@$(call step_end)

$(BINDIR)/json_generate_tests$(EXEEXT): src/json_generate_tests/main.c $(GEN_REPO_SRCS) | $(BINDIR)
	@$(call step_begin,json_generate_tests.bin)
	$(CC) $(CFLAGS) -o $@ src/json_generate_tests/main.c $(GEN_REPO_SRCS) $(LDFLAGS)
	@$(call step_end)

$(BINDIR):
	@mkdir -p $(BINDIR)

test/cases/flvm/001_min_ok/min_ok.fb: $(BINDIR)/mkfb$(EXEEXT)
	@$(call step_begin,fixture-min_ok)
	$(BINDIR)/mkfb$(EXEEXT) --min-ok -o $@
	@$(call step_end)

examples/min_ok.fb: $(BINDIR)/mkfb$(EXEEXT)
	@$(call step_begin,fixture-examples)
	$(BINDIR)/mkfb$(EXEEXT) --min-ok -o $@
	@$(call step_end)

test-remote-tunnel: all
	@$(call announce,test-remote-tunnel: suite=remote_tunnel categ=integ_nat)
	./$(BINDIR)/run_tests$(EXEEXT) remote_tunnel --categ=integ_nat -v -e
	@$(call done_msg,test-remote-tunnel)

test-remote-tunnel-wasm: all fleditor-wasm
	@$(call announce,test-remote-tunnel-wasm: suite=remote_tunnel_wasm categ=integ_nat)
	./$(BINDIR)/run_tests$(EXEEXT) remote_tunnel_wasm --categ=integ_nat -v -e
	@$(call done_msg,test-remote-tunnel-wasm)

.PHONY: test-dbmar-manager-lifecycle test-dbmar-manager-live test-dbmar-mariadb test-dbmar-mysql

# Standalone manager synchronization/lifecycle smoke test.  Function-section
# garbage collection keeps this small test independent of the FlatL VM while
# still linking the real DBMAR manager/runtime implementation.
$(BINDIR)/dbmar_manager_lifecycle$(EXEEXT): test/dbmar/manager_lifecycle.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c | $(BINDIR)
	@if [ "$(dbmar)" != "1" ]; then echo 'dbmar manager test requires dbmar=1' >&2; exit 2; fi
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DBMAR_CFLAGS) -Iinclude -O0 -ffunction-sections -fdata-sections \
		test/dbmar/manager_lifecycle.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c \
		-Wl,--gc-sections $(LDFLAGS) -pthread $(DBMAR_LIBS) -o $@

test-dbmar-manager-lifecycle: $(BINDIR)/dbmar_manager_lifecycle$(EXEEXT)
	@$(call announce,test-dbmar-manager-lifecycle: standalone manager lifecycle/concurrency smoke)
	./$(BINDIR)/dbmar_manager_lifecycle$(EXEEXT)
	@$(call done_msg,test-dbmar-manager-lifecycle)

# Live integration test for two persistent connections and statement lifetimes.
$(BINDIR)/dbmar_manager_live$(EXEEXT): test/dbmar/manager_live.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c | $(BINDIR)
	@if [ "$(dbmar)" != "1" ]; then echo 'dbmar manager test requires dbmar=1' >&2; exit 2; fi
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DBMAR_CFLAGS) -Iinclude -O0 -ffunction-sections -fdata-sections \
		test/dbmar/manager_live.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c \
		-Wl,--gc-sections $(LDFLAGS) -pthread $(DBMAR_LIBS) -o $@

test-dbmar-manager-live: $(BINDIR)/dbmar_manager_live$(EXEEXT)
	@if [ -z "$(FLAT_DBMAR_DSN)" ]; then echo 'set FLAT_DBMAR_DSN to a test database DSN' >&2; exit 2; fi
	@$(call announce,test-dbmar-manager-live: two live connections + statement lifecycle)
	FLAT_DBMAR_DSN='$(FLAT_DBMAR_DSN)' ./$(BINDIR)/dbmar_manager_live$(EXEEXT)
	@$(call done_msg,test-dbmar-manager-live)

DBMAR_MARIADB_DSN ?= mariadb://flatl:flatl@127.0.0.1:3307/flatl_test?charset=utf8mb4
DBMAR_MYSQL_DSN ?= mysql://flatl:flatl@127.0.0.1:3308/flatl_test?charset=utf8mb4
# DBMAR_SKIP_COMPOSE=1 — fixtures already running (e.g. compose started via sudo).
# DBMAR_SKIP_BUILD=1 — flvm/flc already built with dbmar=1 (faster re-runs).
DBMAR_SKIP_COMPOSE ?= 0
DBMAR_SKIP_BUILD ?= 0

test-dbmar-mariadb: $(BINDIR)/run_tests$(EXEEXT)
	@if [ "$(DBMAR_SKIP_BUILD)" != "1" ]; then $(MAKE) flvm dbmar=1 flc dbmar=1; fi
	@$(call announce,test-dbmar-mariadb: compose up + suite=dbmar_mariadb)
	@if [ "$(DBMAR_SKIP_COMPOSE)" != "1" ]; then \
		command -v docker >/dev/null 2>&1 || { echo 'dbmar tests: docker not found in PATH' >&2; exit 127; }; \
		docker info >/dev/null 2>&1 || { \
			echo 'dbmar tests: cannot access Docker (often Permission denied on /var/run/docker.sock).' >&2; \
			echo '  Fix: sudo usermod -aG docker $$USER  then log out/in (or: newgrp docker)' >&2; \
			echo '  Or start fixtures yourself, then: make test-dbmar-mariadb DBMAR_SKIP_COMPOSE=1' >&2; \
			echo '  See test/dbmar/README.md' >&2; \
			exit 1; \
		}; \
		docker compose -f test/dbmar/docker-compose-mariadb.yml up -d; \
	fi
	FLAT_DBMAR_DSN='$(DBMAR_MARIADB_DSN)' ./$(BINDIR)/run_tests$(EXEEXT) dbmar_mariadb -e -v
	@$(call done_msg,test-dbmar-mariadb)

test-dbmar-mysql: $(BINDIR)/run_tests$(EXEEXT)
	@if [ "$(DBMAR_SKIP_BUILD)" != "1" ]; then $(MAKE) flvm dbmar=1 flc dbmar=1; fi
	@$(call announce,test-dbmar-mysql: compose up + suite=dbmar_mysql)
	@if [ "$(DBMAR_SKIP_COMPOSE)" != "1" ]; then \
		command -v docker >/dev/null 2>&1 || { echo 'dbmar tests: docker not found in PATH' >&2; exit 127; }; \
		docker info >/dev/null 2>&1 || { \
			echo 'dbmar tests: cannot access Docker (often Permission denied on /var/run/docker.sock).' >&2; \
			echo '  Fix: sudo usermod -aG docker $$USER  then log out/in (or: newgrp docker)' >&2; \
			echo '  Or start fixtures yourself, then: make test-dbmar-mysql DBMAR_SKIP_COMPOSE=1' >&2; \
			echo '  See test/dbmar/README.md' >&2; \
			exit 1; \
		}; \
		docker compose -f test/dbmar/docker-compose-mysql.yml up -d; \
		echo 'Waiting for MySQL on 127.0.0.1:3308 (up to ~60s)...'; \
		i=0; while [ $$i -lt 30 ]; do \
		  docker compose -f test/dbmar/docker-compose-mysql.yml exec -T mysql \
		    mysqladmin ping -h 127.0.0.1 -uflatl -pflatl --silent 2>/dev/null && break; \
		  i=$$((i + 1)); sleep 2; \
		done; \
	fi
	FLAT_DBMAR_DSN='$(DBMAR_MYSQL_DSN)' ./$(BINDIR)/run_tests$(EXEEXT) dbmar_mysql -e -v
	@$(call done_msg,test-dbmar-mysql)

# Run every standalone FLEditor .mjs regression test in one command.
# Helper runners under remote_tunnel*/ are invoked by the C integration harness,
# not standalone tests. WASM suites build the Emscripten module as prerequisites.
TEST_MJS_TARGETS := \
	fleditor-layout-smoke \
	fleditor-monitoring-smoke fleditor-monitoring-settings-smoke \
	fleditor-monitoring-performance-smoke fleditor-telemetry-audit-smoke \
	fleditor-task-inspector-smoke fleditor-task-dependency-graph-smoke \
	fleditor-task-monitoring-smoke fleditor-task-lifecycle-diagnostics-smoke \
	fleditor-shutdown-smoke fleditor-shutdown-diagnostics-smoke fleditor-theme-smoke \
	fleditor-networking-smoke fleditor-remote-tunnel-setup-smoke \
	fleditor-project-smoke fleditor-project-archive-smoke fleditor-hex-smoke \
	fleditor-csv-smoke fleditor-jsonl-smoke fleditor-jsonl-adv-filter-smoke \
	fleditor-examples-smoke fleditor-dbsl-docs-smoke fleditor-dblm-docs-smoke \
	fleditor-block-map-smoke fleditor-uiweb-smoke fleditor-wasm-test \
	fleditor-wasm-websocket-smoke fleditor-wasm-websocket-e2e \
	fleditor-wasm-dbmar-config-smoke
ifeq ($(dbmar),1)
ifneq ($(strip $(FLAT_DBMAR_DSN)),)
TEST_MJS_TARGETS += fleditor-wasm-dbmar-e2e
endif
endif

test-mjs: all
	@$(call announce,test-mjs)
	@sh "$(CURDIR)/scripts/run_test_mjs.sh" $(TEST_MJS_TARGETS)
	@$(call announce,test-mjs: all standalone FLEditor .mjs tests passed)
	@$(call done_msg,test-mjs)

test: all
	@$(call announce,test: categ=default -v -s)
	./$(BINDIR)/run_tests$(EXEEXT) --categ=default -v -s
	@$(call done_msg,test)

test-all: all
	@$(call announce,test: categ=all)
	./$(BINDIR)/run_tests$(EXEEXT) --categ=all
	@$(call done_msg,test-all)

test-bench: all
	@$(call announce,test: categ=bench)
	./$(BINDIR)/run_tests$(EXEEXT) --categ=bench
	@$(call done_msg,test-bench)

test-perf: all
	@$(call announce,test: categ=perf)
	FLAT_DBLM_PERF_NODE="$(FLEDITOR_TEST_NODE)" ./$(BINDIR)/run_tests$(EXEEXT) --each --categ=perf
	@$(call done_msg,test-perf)

test-dblm-perf-cross-platform: all fleditor-wasm
	@$(call announce,DBLM perf: Native + FLEditor WASM)
	FLAT_DBLM_PERF_WASM=1 FLAT_DBLM_PERF_NODE="$(FLEDITOR_TEST_NODE)" \
		FLAT_DBLM_PERF_ROWS="$(if $(FLAT_DBLM_PERF_ROWS),$(FLAT_DBLM_PERF_ROWS),2000)" \
		FLAT_DBLM_PERF_ROUNDS="$(if $(FLAT_DBLM_PERF_ROUNDS),$(FLAT_DBLM_PERF_ROUNDS),3)" \
		sh test/bench/dblm_strategy_suite.sh "$(CURDIR)"
	@$(call done_msg,test-dblm-perf-cross-platform)

test-flatl: all
	@$(call announce,test: flatl categ=default)
	./$(BINDIR)/run_tests$(EXEEXT) --flatl --categ=default
	@$(call done_msg,test-flatl)

# FLEditor serving needs a Linux Node (not a WSL shim to Windows node.exe — breaks on UNC paths).
# Standalone regression tests use FLEDITOR_TEST_NODE (default: node).
# Override: make fleditor-serve NODE=/path/to/linux/node
_FLEDITOR_LINUX_NODE := $(shell sh scripts/fleditor_linux_node.sh 2>/dev/null || true)
ifeq ($(origin NODE),command line)
# keep NODE from: make NODE=/usr/bin/node fleditor-serve
else
override NODE := $(_FLEDITOR_LINUX_NODE)
endif
# Bare `node` in recipes breaks GNU make “direct exec” when EMSDK is on PATH:
# $EMSDK/node/ is a directory, so execve hits EACCES (Permission denied) before /usr/bin/node.
ifeq ($(origin FLEDITOR_TEST_NODE),undefined)
ifeq ($(strip $(_FLEDITOR_LINUX_NODE)),)
FLEDITOR_TEST_NODE := node
else
FLEDITOR_TEST_NODE := $(_FLEDITOR_LINUX_NODE)
endif
endif
ifeq ($(origin WASM_NODE),undefined)
ifeq ($(strip $(_FLEDITOR_LINUX_NODE)),)
WASM_NODE := node
else
WASM_NODE := $(_FLEDITOR_LINUX_NODE)
endif
endif
FLEDITOR_HOST ?= 127.0.0.1
FLEDITOR_PORT ?= 8765

define FLEDITOR_NODE_HINT
No Linux Node for fleditor-serve. On WSL, ~/.local/bin/node often wraps Windows node.exe
and fails with ERR_INVALID_PACKAGE_CONFIG / UNC wsl$$ paths.

  make fleditor-node-check
  # apt nodejs 12.x is old; for smokes prefer: nvm install --lts
  make fleditor-serve-forced NODE=/usr/bin/node

endef
export FLEDITOR_NODE_HINT

fleditor-wasm:
	$(MAKE) -f Makefile.wasm V=$(V) http=$(http) dom=$(dom) dom_compile=$(dom_compile) \
		env=$(env) path=$(path) fs=$(fs) enc=$(enc) re=$(re) re_compile=$(re_compile) hash=$(hash) jwt=$(jwt) bytes=$(bytes) dbsl=$(dbsl) dblm=$(dblm) dbmar=$(dbmar) fleditor-wasm

fleditor-rebuild: rebuild
	@$(if $(filter 1,$(V)),echo "Tip: hard-refresh the browser after compiler changes (Ctrl+Shift+R).",:)

fleditor-node-check:
	@echo "=== uname ==="
	@uname -a
	@echo "=== /usr/bin/node (apt) ==="
	@/usr/bin/node --version 2>&1 || echo "FAIL: apt node does not run (common on WSL1 → Exec format error)"
	@echo "=== Linux picker ==="
	@sh "$(CURDIR)/scripts/fleditor_linux_node.sh" 2>/dev/null || echo "(none)"
	@echo "=== make FLEDITOR_TEST_NODE (smokes / test-mjs) ==="
	@echo "$(if $(strip $(FLEDITOR_TEST_NODE)),$(FLEDITOR_TEST_NODE),(unset — override with FLEDITOR_TEST_NODE=/path/to/node))"
	@echo "=== PATH: command -v node / node.exe ==="
	@command -v node 2>/dev/null && node --version 2>&1 || \
	  command -v node.exe 2>/dev/null && node.exe --version 2>&1 || \
	  echo "(not on MSYS PATH — cmd may still see it; try MSYS2_PATH_TYPE=inherit)"
	@echo "=== Windows Path via where ==="
	@cmd //c "where node" 2>/dev/null | tr -d '\r' | head -n1 | \
	  { read -r w; if [ -n "$$w" ]; then echo "$$w"; cmd //c "node --version"; else echo "(not found)"; fi; }
	@echo "OK: make fleditor-serve-forced (Linux node, else Windows node.exe + wslpath)"

# Long-running servers: keep script output visible (no step_begin/end wrapper).
fleditor-serve:
	sh "$(CURDIR)/scripts/fleditor_run_serve.sh" "$(FLEDITOR_PORT)" "$(FLEDITOR_HOST)"

fleditor-stop:
	@$(call step_begin,fleditor-stop)
	sh "$(CURDIR)/scripts/fleditor_stop.sh" "$(FLEDITOR_PORT)"
	@$(call step_end)

fleditor-serve-forced: fleditor-stop
	sh "$(CURDIR)/scripts/fleditor_run_serve.sh" "$(FLEDITOR_PORT)" "$(FLEDITOR_HOST)"

fleditor-smoke:
	@$(call step_begin,fleditor-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/serve_smoke.js
	@$(call step_end)

fleditor-dbmar-sql-smoke:
	@$(call step_begin,fleditor-dbmar-sql-smoke)
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-settings.js
	$(FLEDITOR_TEST_NODE) test/fleditor/dbmar_sql_console_smoke.js
	@$(call step_end)

fleditor-layout-smoke:
	@$(call step_begin,fleditor-layout-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/layout_smoke.mjs
	@$(call step_end)

fleditor-uiweb-smoke:
	@$(call step_begin,fleditor-uiweb-smoke)
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-uiweb.js
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-settings.js
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-theme.js
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-uiweb-popup.js
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor-uiweb-wasm.js
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor.js
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_host_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_embedded_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_wasm_bridge_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_example_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_wait_shutdown_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/uiweb_wait_contract_smoke.mjs
	@$(call step_end)

fleditor-shutdown-smoke:
	@$(call step_begin,fleditor-shutdown-smoke)
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor.js
	$(FLEDITOR_TEST_NODE) test/fleditor/shutdown_modal_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/shutdown_diagnostics_smoke.mjs
	@$(call step_end)

fleditor-shutdown-diagnostics-smoke:
	@$(call step_begin,fleditor-shutdown-diagnostics-smoke)
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor.js
	$(FLEDITOR_TEST_NODE) test/fleditor/shutdown_diagnostics_smoke.mjs
	@$(call step_end)

fleditor-monitoring-smoke:
	@$(call step_begin,fleditor-monitoring-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/monitoring_panel_smoke.mjs
	@$(call step_end)

fleditor-task-monitoring-smoke:
	@$(call step_begin,fleditor-task-monitoring-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/task_subscription_monitoring_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/task_topic_monitoring_smoke.mjs
	@$(call step_end)

fleditor-theme-smoke:
	@$(call step_begin,fleditor-theme-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/theme_smoke.mjs
	@$(call step_end)

fleditor-networking-smoke:
	@$(call step_begin,fleditor-networking-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/networking_smoke.mjs

fleditor-remote-tunnel-setup-smoke:
	@$(call step_begin,fleditor-remote-tunnel-setup-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/remote_tunnel_setup_smoke.mjs
	@$(call step_end)

fleditor-project-smoke:
	@$(call step_begin,fleditor-project-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/project_smoke.mjs
	@$(call step_end)

fleditor-project-archive-smoke:
	@$(call step_begin,fleditor-project-archive-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/project_archive_smoke.mjs
	@$(call step_end)

fleditor-hex-smoke:
	@$(call step_begin,fleditor-hex-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/hex_roundtrip.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/hex_project_smoke.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/hex_grid.mjs
	@$(call step_end)

fleditor-csv-smoke:
	@$(call step_begin,fleditor-csv-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/csv_parse.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/text_format.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/csv_roundtrip.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/csv_selection_stats.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/csv_vm_parity.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/csv_writer_encoding_bytes.mjs
	@$(call step_end)

fleditor-jsonl-smoke:
	@$(call step_begin,fleditor-jsonl-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/jsonl_parse.mjs
	@$(call step_end)

fleditor-jsonl-adv-filter-smoke:
	@$(call step_begin,fleditor-jsonl-adv-filter)
	$(FLEDITOR_TEST_NODE) test/fleditor/jsonl_adv_filter.mjs
	@$(call step_end)

fleditor-examples-smoke:
	@$(call step_begin,fleditor-examples-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/examples_smoke.mjs
	@$(call step_end)

fleditor-dbsl-docs-smoke:
	@$(call step_begin,fleditor-dbsl-docs-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/dbsl_docs_smoke.mjs
	@$(call step_end)

fleditor-dblm-docs-smoke:
	@$(call step_begin,fleditor-dblm-docs-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/dblm_docs_smoke.mjs
	@$(call step_end)

fleditor-block-map-smoke:
	@$(call step_begin,fleditor-block-map-smoke)
	$(FLEDITOR_TEST_NODE) test/fleditor/block_analyzer.mjs
	$(FLEDITOR_TEST_NODE) test/fleditor/local_blocks.mjs
	@$(call step_end)

# FLEDITOR_TEST_NODE / WASM_NODE: see _FLEDITOR_LINUX_NODE above (absolute path when known).

fleditor-wasm-csv-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-csv-smoke)
	$(WASM_NODE) test/fleditor/wasm_csv_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_csv_reader_smoke.mjs
	@$(call step_end)

fleditor-wasm-api-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-api-smoke)
	$(WASM_NODE) test/fleditor/wasm_api_lifecycle_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_api_limits_memory_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_task_channel_smoke.mjs
	@$(call step_end)

# Complete headless WASM regression suite. DBLM is required and tested as part
# of the generated Emscripten module; no browser or Python test runner is used.
fleditor-wasm-test: dblm=1
fleditor-wasm-test: fleditor-wasm fleditor-wasm-dblm-smoke
	@$(call step_begin,fleditor-wasm-test)
	$(WASM_NODE) test/fleditor/wasm_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_env_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_multifile_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_csv_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_csv_reader_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_file_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_order_flow_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_var_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_api_lifecycle_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_api_limits_memory_smoke.mjs
	$(WASM_NODE) test/fleditor/wasm_task_channel_smoke.mjs
	@$(call step_end)

# Focused DBLM validation against the actual Emscripten build (LMDB + FlatL API).
fleditor-wasm-dblm-smoke: dblm=1
fleditor-wasm-dblm-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-dblm-smoke)
	$(WASM_NODE) test/fleditor/wasm_dblm_smoke.mjs
	@$(call step_end)

# DBMAR is optional in WASM. A disabled build is an expected SKIP, not a failure.
.PHONY: fleditor-wasm-dbmar-config-smoke
fleditor-wasm-dbmar-config-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-dbmar-config-smoke)
	@if [ "$(dbmar)" != "1" ]; then echo 'fleditor WASM DBMAR config smoke: SKIP (built with dbmar=0)'; \
	else $(WASM_NODE) test/fleditor/wasm_dbmar_config_smoke.mjs; fi
	@$(call step_end)

# End-to-end DBMAR WASM integration. Keep it out of ordinary test-mjs runs
# unless the caller explicitly enabled DBMAR and supplied a disposable DSN.
ifeq ($(dbmar),1)
fleditor-wasm-dbmar-e2e: fleditor-wasm $(BINDIR)/dbmar_bridge_server$(EXEEXT)
else
fleditor-wasm-dbmar-e2e: fleditor-wasm
endif
	@$(call step_begin,fleditor-wasm-dbmar-e2e)
	@if [ "$(dbmar)" != "1" ]; then echo 'fleditor WASM DBMAR E2E: SKIP (built with dbmar=0)'; \
	elif [ -z "$(FLAT_DBMAR_DSN)" ]; then echo 'set FLAT_DBMAR_DSN to a disposable MariaDB test database' >&2; exit 2; \
	else $(WASM_NODE) test/fleditor/wasm_dbmar_e2e.mjs; fi
	@$(call step_end)

fleditor-wasm-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-smoke)
	$(WASM_NODE) test/fleditor/wasm_smoke.mjs
	@$(call step_end)

fleditor-wasm-jwt-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-jwt-smoke)
	$(WASM_NODE) test/fleditor/wasm_jwt_crypto_smoke.mjs
	@$(call step_end)

# Cross-runtime JWT test: Native signs -> WASM verifies, then WASM signs -> Native verifies.
# The test is intentionally opt-in because it requires a working Emscripten toolchain.
fleditor-wasm-jwt-interop: fleditor-wasm flatl run_tests
	@$(call step_begin,fleditor-wasm-jwt-interop)
	./$(BINDIR)/run_tests$(EXEEXT) jwt_interop --categ=integ_wasm -v -e
	@$(call step_end)

fleditor-wasm-env-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-env-smoke)
	$(WASM_NODE) test/fleditor/wasm_env_smoke.mjs
	@$(call step_end)

fleditor-wasm-multifile-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-multifile)
	$(WASM_NODE) test/fleditor/wasm_multifile_smoke.mjs
	@$(call step_end)

fleditor-wasm-order-flow-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-order-flow)
	$(WASM_NODE) test/fleditor/wasm_order_flow_smoke.mjs
	@$(call step_end)

fleditor-wasm-var-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-var-smoke)
	$(WASM_NODE) test/fleditor/wasm_var_smoke.mjs
	@$(call step_end)

clean-fb:
	@$(call step_begin,clean-fb)
	@if [ -d "$(TEST_FB_DIR)" ]; then find "$(TEST_FB_DIR)" -type f -name '*.fb' -exec rm -f {} +; fi
	@$(call step_end)

clean:
	@$(call step_begin,clean)
	rm -rf $(BINDIR)
	rm -f $(MIN_OK_FB)
	@$(call step_end)

# Integration test for process-wide native plugin registry synchronization.
.PHONY: test-native-registry-concurrency
test-native-registry-concurrency: $(PLUGIN_TARGET) $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@test -n "$(TEST_PLUGIN_DIR)" || (echo "TEST_PLUGIN_DIR is required" >&2; exit 2)
	@mkdir -p "$(TEST_PLUGIN_DIR)"
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_list.so test/cases/flvm/013_native_registry_concurrency/bad_plugin.c
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/013_native_registry_concurrency/native_registry_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for concurrent first opens of one process-wide DBLM environment.
.PHONY: test-dblm-registry-concurrency
test-dblm-registry-concurrency: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/078_registry_concurrent_first_open/dblm_registry_concurrency_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Transaction-held environment reference, close/reopen, wait resize and force invalidation stress.
.PHONY: test-dblm-transaction-lifetime
test-dblm-transaction-lifetime: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/133_transaction_reference_lifetime/dblm_transaction_lifetime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Cross-process reset waits for an active LMDB writer transaction to finish.
.PHONY: test-dblm-cross-process-reset-writer
test-dblm-cross-process-reset-writer: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/210_cross_process_reset_writer_serialization/cross_process_reset_writer_serialization_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the public FlatRuntime -> real VM execution boundary.
# Verify each FlatRuntime owns and tears down its independent UIBASH Core.
.PHONY: test-uibash-runtime
test-uibash-runtime: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/004_runtime_ownership/runtime_ownership_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# UIBASH nonblocking terminal poll -> decoder/FIFO -> coalesced UDE integration.
.PHONY: test-uibash-input-pump
test-uibash-input-pump: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/011_input_pump/input_pump_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# UIBASH runtime scheduler automatically polls subscribed entered terminals.
.PHONY: test-uibash-runtime-input-pump
test-uibash-runtime-input-pump: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/015_runtime_input_pump/runtime_input_pump_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# UIBASH terminal resize metadata and one-shot EOF lifecycle events.
.PHONY: test-uibash-terminal-events
test-uibash-terminal-events: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/014_terminal_lifecycle_events/terminal_events_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# UIBASH bounded per-session output queue and nonblocking terminal flush.
.PHONY: test-uibash-output
test-uibash-output:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/016_output_buffer/output_buffer_test.c src/lib/uibash_core.c src/lib/uibash_terminal.c src/lib/uibash_output.c $(LDFLAGS) -pthread

# UIBASH runtime redraw pump automatically flushes dirty buffered terminal output.
.PHONY: test-uibash-runtime-redraw
test-uibash-runtime-redraw: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/019_runtime_redraw_pump/runtime_redraw_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# UIBASH render-operation registry and deterministic draw ordering.
.PHONY: test-uibash-render
test-uibash-render:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/020_render_manager/render_manager_test.c src/lib/uibash_core.c src/lib/uibash_redraw.c src/lib/uibash_render.c $(LDFLAGS)

# UIBASH per-session dirty/coalesced redraw scheduler primitives.
.PHONY: test-uibash-redraw
test-uibash-redraw:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/018_redraw_scheduler/redraw_scheduler_test.c src/lib/uibash_core.c src/lib/uibash_redraw.c $(LDFLAGS)

# UIBASH input-ready edge notification integration with the existing UDE broker.
.PHONY: test-uibash-ude-input
test-uibash-ude-input: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/uibash/010_ude_input_notification/ude_input_notification_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm


.PHONY: test-runtime-run-integration
test-runtime-run-integration: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/015_runtime_lifecycle/runtime_run_integration_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for sequential VM lifecycle reuse within one FlatRuntime.
.PHONY: test-runtime-reuse
test-runtime-reuse: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/017_runtime_reuse/runtime_reuse_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the owned FlatVm handle and bytecode/config snapshots.
.PHONY: test-vm-owned-lifecycle
test-vm-owned-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/018_vm_owned_lifecycle/vm_owned_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for cooperative FlatVm instruction-budget stepping/resume.
.PHONY: test-vm-stepping
test-vm-stepping: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/019_vm_stepping/vm_stepping_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for stepping through nested calls, loops and panic recovery.
.PHONY: test-vm-stepping-control-flow
test-vm-stepping-control-flow: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/020_vm_stepping_control_flow/vm_stepping_control_flow_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatVm terminal failures and destruction at a yield boundary.
.PHONY: test-vm-failure-lifecycle
test-vm-failure-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/021_vm_failure_lifecycle/vm_failure_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the first single-threaded cooperative FlatTask scheduler.
.PHONY: test-cooperative-task-scheduler
test-cooperative-task-scheduler: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/schedule/022_cooperative_task_scheduler/cooperative_task_scheduler_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for cooperative task wait/wakeup and safe-point cancellation.
.PHONY: test-task-wait-cancel
test-task-wait-cancel: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/023_task_wait_cancel/task_wait_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatL task.spawn / task.wait native calls.
.PHONY: test-task-native-integration
test-task-native-integration: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/024_task_native_integration/task_native_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for scheduler-managed task.sleep() and WebSocket request/ACK retries.
.PHONY: test-task-sleep
test-task-sleep: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/101_task_sleep/task_sleep_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Loopback WebSocket request/ACK protocol integration test.
.PHONY: test-websocket-request-ack
test-websocket-request-ack: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/102_websocket_request_ack/websocket_request_ack_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for block-scoped panic .any inside a spawned task VM.
.PHONY: test-task-panic-any
test-task-panic-any: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/057_task_panic_block_any/task_panic_any_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for task.spawn positional argument binding to named block parameters.
.PHONY: test-task-spawn-args
test-task-spawn-args: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/025_task_spawn_arguments/task_spawn_arguments_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for runtime-owned Channel storage, value-copy semantics and transactions.
.PHONY: test-mq-core
test-mq-core: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/mq/179_mq_core/mq_core_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-runtime
test-mq-runtime: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/mq/180_mq_runtime_registry/mq_runtime_registry_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-channels
test-runtime-channels: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/026_runtime_channels/runtime_channels_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for Channel event logging and task-held Channel lifetime.
.PHONY: test-channel-lifecycle
test-channel-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/028_channel_lifecycle/channel_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatL Channel natives shared across cooperative tasks.
.PHONY: test-channel-native
test-channel-native: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/027_channel_native/channel_native_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# One-shot cooperative runner used by FLEditor WASM: root Task + scheduler + cleanup.
.PHONY: test-runtime-scheduled-execution
test-runtime-scheduled-execution: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/056_wasm_runtime_task_runner/runtime_scheduled_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for a contended Channel lock, scheduler WAITING, and retrying OP_NATIVE.
.PHONY: test-channel-lock-contention
test-channel-lock-contention: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/029_channel_lock_contention/channel_lock_contention_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stress runtime task scheduling and independent Channel storage.
.PHONY: test-runtime-task-stress
test-runtime-task-stress: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/task/030_runtime_task_stress/runtime_task_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for worker-mode native module capability preflight.
.PHONY: test-native-worker-policy
test-native-worker-policy: $(PLUGIN_TARGET) $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@test -n "$(TEST_PLUGIN_DIR)" || (echo "TEST_PLUGIN_DIR is required" >&2; exit 2)
	@mkdir -p "$(TEST_PLUGIN_DIR)"
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_list.so test/cases/flvm/034_native_capabilities/serialized_plugin.c
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_obj.so test/cases/flvm/034_native_capabilities/legacy_plugin.c
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/034_native_capabilities/native_worker_policy_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm


# Verify the cross-platform FlatThread/FlatMutex/FlatCond lifecycle contract.
# Override THREAD_FLAGS= on native Windows toolchains; POSIX defaults to -pthread.
THREAD_FLAGS ?= -pthread
.PHONY: test-flat-thread-contract
test-flat-thread-contract:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) $(THREAD_FLAGS) -o $(TEST_BIN) test/cases/flvm/055_flat_thread_contract/flat_thread_contract_test.c $(LDFLAGS)

# Verify external activity leases keep the cooperative scheduler alive and wake it without lost notifications.
.PHONY: test-runtime-activity-lease
test-runtime-activity-lease: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/schedule/039_runtime_external_activity_lease/activity_lease_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify scheduler synchronization primitives, MPMC ready queue and dispatch ownership state.
.PHONY: test-scheduler-sync-primitives
test-scheduler-sync-primitives:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/schedule/037_scheduler_sync_primitives/scheduler_sync_test.c src/common/flat_scheduler_sync.c $(LDFLAGS)

# Verify per-module invocation gates, independent-module progress, and DOM teardown gating.
.PHONY: test-native-invocation-gates
test-native-invocation-gates: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@test -n "$(TEST_PLUGIN_DIR)" || (echo "TEST_PLUGIN_DIR is required" >&2; exit 2)
	@mkdir -p "$(TEST_PLUGIN_DIR)"
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_list.so test/cases/flvm/034_native_capabilities/serialized_plugin.c
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_obj.so test/cases/flvm/036_native_invocation_gates/concurrent_obj_plugin.c
	$(CC) $(CFLAGS) -fPIC -shared -o $(TEST_PLUGIN_DIR)/libflat_csv.so test/cases/flvm/036_native_invocation_gates/freeze_race_plugin.c
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/036_native_invocation_gates/native_invocation_gates_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify FlatRuntime scheduler mutex, task registry queries, and single-driver exclusion.
.PHONY: test-runtime-scheduler-mutex
test-runtime-scheduler-mutex: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/schedule/038_runtime_scheduler_mutex/runtime_scheduler_mutex_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify request-only cancellation and scheduler-owned cleanup at safe points.
.PHONY: test-task-cancel-request
test-task-cancel-request: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/040_task_cancel_request/task_cancel_request_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify runtime-owned sync.mx scheduler waits, FIFO handoff, poison recovery and worker cancellation.
.PHONY: test-runtime-mutex
test-runtime-mutex: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/001_mutex/runtime_mutex_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify runtime-wide sync.nl named locks, FIFO handoff, try-lock, ownership cleanup and worker contention.
.PHONY: test-runtime-named-lock
test-runtime-named-lock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/002_named_lock/runtime_named_lock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify runtime-owned sync.rl atomic namespace/key sets, partial unlock, conflict-aware FIFO and cleanup.
# Verify task-ID WaitGroup registration, completion accounting and scheduler wakeups.
.PHONY: test-runtime-wait-group
test-runtime-wait-group: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/004_wait_group/runtime_wait_group_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify native-to-VM block continuations and scheduler-aware Once initialization.
.PHONY: test-runtime-once
test-runtime-once: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/005_once/runtime_once_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-resource-lock
test-runtime-resource-lock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/003_resource_lock/runtime_resource_lock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# The FLVM aggregate case has a deliberately smaller fixture and a matching harness.
.PHONY: test-runtime-resource-lock-flvm
test-runtime-resource-lock-flvm: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/178_runtime_resource_lock/runtime_resource_lock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-resource-lock-cancel
test-runtime-resource-lock-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/003_resource_lock/resource_lock_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify that a shared runtime Channel serializes concurrent set/read operations.
.PHONY: test-channel-mutex-concurrency
test-channel-mutex-concurrency: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/039_channel_mutex_concurrency/channel_mutex_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify cooperative DRAIN/CANCEL admission, blocked-wait detection and escalation.
.PHONY: test-runtime-shutdown
test-runtime-shutdown: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/041_runtime_shutdown/runtime_shutdown_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify task.wait and Channel transaction contention under the real worker pool.
.PHONY: test-worker-task-wait-channel
test-worker-task-wait-channel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/043_worker_task_wait_channel/worker_task_wait_channel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify independent math_gpu.calc_list Vulkan dispatches from real runtime workers.
.PHONY: test-worker-math-gpu-concurrency
test-worker-math-gpu-concurrency: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/math_gpu/126_worker_concurrent_calc_list/worker_concurrent_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stress independent math_gpu.calc_list dispatches across the real runtime worker pool.
.PHONY: test-worker-math-gpu-stress
test-worker-math-gpu-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/math_gpu/127_worker_concurrent_calc_list_stress/worker_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify the runtime-owned worker pool, concurrent dispatch, DRAIN/CANCEL exit and join.
.PHONY: test-runtime-worker-pool
test-runtime-worker-pool: $(FLVM_TEST_COMMON_OBJ_TESTING)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -DFLAT_RUNTIME_TESTING -pthread -o $(TEST_BIN) test/cases/flvm/042_runtime_worker_pool/runtime_worker_pool_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify wait-graph chain cancellation and Channel waiter cleanup under workers.
.PHONY: test-worker-wait-graph-cancel
test-worker-wait-graph-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/044_worker_wait_graph_cancel/worker_wait_graph_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify real libcurl requests from multiple runtime workers after startup preflight.
# Focused regression for POSIX pclose() signal-status preservation.
.PHONY: test-port-shell-signal
test-port-shell-signal:
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/port/005_shell_capture_signal/shell_capture_signal_test.c $(PORT_SRC) $(STR_SRC) $(LDFLAGS)

.PHONY: test-worker-http
test-worker-http: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/045_worker_http_transport/worker_http_transport_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify runtime CANCEL aborts a currently active synchronous libcurl transfer.
.PHONY: test-worker-http-cancel
test-worker-http-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/181_worker_http_cancel/worker_http_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify isolated DOM documents and VM teardown/cancellation under the serialized Lexbor gate.
.PHONY: test-worker-dom
test-worker-dom: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/046_worker_dom_lifecycle/worker_dom_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-worker-multi-graph-cancel
test-worker-multi-graph-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/047_worker_multi_graph_cancel/worker_multi_graph_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stress Channel transactions, concurrent cancellation and DRAIN-to-CANCEL under real workers.
.PHONY: test-worker-channel-shutdown-stress
test-worker-channel-shutdown-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/048_worker_channel_shutdown_stress/worker_channel_shutdown_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Converging wait-graph DAG cancellation regression (archive 322).
.PHONY: test-worker-dag-cancel
test-worker-dag-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/049_worker_dag_cancel/worker_dag_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stress deeper wait-graph fan-out with cancellation at RUNNING and WAITING phases.
.PHONY: test-worker-dag-staged-cancel
test-worker-dag-staged-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/050_worker_dag_staged_cancel/worker_dag_staged_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Reproducible seeded DAG topologies with concurrent request-only cancellation.
.PHONY: test-worker-seeded-dag-stress
test-worker-seeded-dag-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/051_worker_seeded_dag_stress/worker_seeded_dag_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Repeated seeded mixed DRAIN/CANCEL escalation and worker-pool cleanup soak.
.PHONY: test-worker-mixed-shutdown-soak
test-worker-mixed-shutdown-soak: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/052_worker_mixed_shutdown_soak/worker_mixed_shutdown_soak_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify worker failure isolation and repeated runtime lifecycle cleanup (archive 326).
.PHONY: test-worker-failure-isolation-soak
test-worker-failure-isolation-soak: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/053_worker_failure_isolation_soak/worker_failure_isolation_soak_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Compile the runtime against the single-thread Emscripten synchronization branch
# using the host compiler. This is a branch/contract test, not an Emscripten WASM build.
.PHONY: test-emscripten-no-pthreads
test-emscripten-no-pthreads:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(filter-out -pthread,$(CFLAGS)) -DFLAT_WITH_JWT=0 -D__EMSCRIPTEN__ -o $(TEST_BIN) test/cases/flvm/054_emscripten_no_pthreads/emscripten_no_pthreads_test.c $(FB_SRC) $(WASM_SYNC_TEST_VM_SRC) $(PORT_SRC) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(WASM_SYNC_TEST_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Run Phase I sync primitives through the single-thread Emscripten shim (no pthreads).
.PHONY: test-runtime-sync-wasm-branch
test-runtime-sync-wasm-branch:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(filter-out -pthread,$(CFLAGS)) -DFLAT_WITH_JWT=0 -D__EMSCRIPTEN__ -o $(TEST_BIN) test/cases/sync/009_wasm_cooperative/runtime_sync_wasm_cooperative_test.c $(FB_SRC) $(WASM_SYNC_TEST_VM_SRC) $(PORT_SRC) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(WASM_SYNC_TEST_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm


# Compile and validate the native libcurl WebSocket transport boundary.
.PHONY: test-websocket-transport
test-websocket-transport:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/072_websocket_transport/websocket_transport_test.c src/http/flat_ws_transport.c src/http/flat_wss_transport.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) -lm

# Integration test for numeric source IDs, source-kind namespaces and queued event fan-out.
.PHONY: test-runtime-event-source-broker
test-runtime-event-source-broker: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/058_runtime_event_source_broker/runtime_event_source_broker_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate the shared socket event namespace and lifecycle event names.
.PHONY: test-runtime-socket-event-adapter
test-runtime-socket-event-adapter: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/071_runtime_socket_event_adapter/runtime_socket_event_adapter_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for converting one queued event into an ordinary runnable FlatL task.
.PHONY: test-runtime-event-task-dispatch
test-runtime-event-task-dispatch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/059_runtime_event_task_dispatch/runtime_event_task_dispatch_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for dispatching multiple queued events into independent runnable tasks.
.PHONY: test-runtime-event-parallel-dispatch
test-runtime-event-parallel-dispatch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/060_runtime_event_parallel_dispatch/runtime_event_parallel_dispatch_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for proc process/pipe events published by native monitor threads.
.PHONY: test-proc-async-events
test-proc-async-events: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/proc/010_async_events/proc_async_events_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for proc child lifecycle during the existing runtime DRAIN/CANCEL coordinator.
.PHONY: test-proc-runtime-shutdown
test-proc-runtime-shutdown: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/proc/020_runtime_shutdown/proc_runtime_shutdown_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for persistent event subscriptions automatically dispatched by the scheduler.
.PHONY: test-runtime-event-auto-dispatch
test-runtime-event-auto-dispatch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/061_runtime_event_auto_dispatch/runtime_event_auto_dispatch_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatL task.spawnFor()/task.stopFor() native event subscriptions.
.PHONY: test-native-task-spawn-for
test-native-task-spawn-for: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/062_native_task_spawn_for/native_task_spawn_for_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for graceful FlatL task.cancelFor() event subscription cancellation.
.PHONY: test-native-task-cancel-for
test-native-task-cancel-for: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/213_native_task_cancel_for/native_task_cancel_for_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-event-serial-dispatch
test-runtime-event-serial-dispatch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/063_runtime_event_serial_dispatch/runtime_event_serial_dispatch_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatL task.spawnForMode() serial event subscriptions.
.PHONY: test-native-task-spawn-for-mode
test-native-task-spawn-for-mode: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/064_native_task_spawn_for_mode/native_task_spawn_for_mode_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for bounded parallel event-handler concurrency.
.PHONY: test-runtime-event-max-active
test-runtime-event-max-active: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/065_runtime_event_max_active/runtime_event_max_active_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for FlatL task.spawnForLimit() bounded parallel subscriptions.
.PHONY: test-native-task-spawn-for-limit
test-native-task-spawn-for-limit: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/066_native_task_spawn_for_limit/native_task_spawn_for_limit_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the unified task.spawnFor() options object and queue overflow policies.
.PHONY: test-native-task-spawn-for-options
test-native-task-spawn-for-options: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/067_native_task_spawn_for_options/native_task_spawn_for_options_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-native-task-spawn-for-drop-newest
test-native-task-spawn-for-drop-newest: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/068_native_task_spawn_for_options_dropnewest/native_task_spawn_for_options_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-native-task-spawn-for-overflow-wait
test-native-task-spawn-for-overflow-wait: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/069_native_task_spawn_for_overflow_wait/native_task_spawn_for_options_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-task-ude-basic-emit
test-task-ude-basic-emit: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/001_basic_emit/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-task-ude-no-subscriber
test-task-ude-no-subscriber: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/002_emit_no_subscriber/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

TASK_UDE_LINK = $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-task-ude-waits: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_NEEDLE_A='"true\nfalse\ntrue\ntrue\ntrue\ntrue\n"' -DEXPECT_NEEDLE_B='""' -DHARNESS_CONTAINS_TAG='"task-ude-waits-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_stdout_contains.c $(TASK_UDE_LINK)

test-task-ude-waits-watermark: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_NEEDLE_A='"30\nsnapshot-ok"' -DEXPECT_NEEDLE_B='"5\nidle-ok"' -DHARNESS_CONTAINS_TAG='"task-ude-waits-watermark-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_stdout_contains.c $(TASK_UDE_LINK)

.PHONY: test-task-ude-waits test-task-ude-waits-watermark test-task-ude-fan-out test-task-ude-channel-handoff test-task-ude-mutex-serial test-task-ude-close-graceful test-task-ude-duplicate-event test-task-ude-overflow-error test-task-ude-spawn-unknown test-task-ude-invalid-name test-task-ude-emit-closed test-task-ude-spawn-closed test-task-ude-close-event-graceful test-task-ude-topic-close-races test-task-ude-cancel-for

test-task-ude-fan-out: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_NEEDLE_A='"a\n"' -DEXPECT_NEEDLE_B='"b\n"' -DHARNESS_CONTAINS_TAG='"task-ude-fan-out-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_stdout_contains.c $(TASK_UDE_LINK)

test-task-ude-channel-handoff: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_STDOUT='"7\n"' -DHARNESS_OK_TAG='"task-ude-channel-handoff-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_ok.c $(TASK_UDE_LINK)

test-task-ude-mutex-serial: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_STDOUT='"3\n"' -DHARNESS_OK_TAG='"task-ude-mutex-serial-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_ok.c $(TASK_UDE_LINK)

test-task-ude-close-graceful: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/006_close_topic_graceful/runtime_test.c $(TASK_UDE_LINK)

test-task-ude-duplicate-event: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.event.exists"' -DHARNESS_PANIC_TAG='"task-ude-duplicate-event-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-overflow-error: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.emit.overflow"' -DHARNESS_PANIC_TAG='"task-ude-overflow-error-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-spawn-unknown: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.event.unknown"' -DHARNESS_PANIC_TAG='"task-ude-spawn-unknown-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-invalid-name: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.createEvent.name"' -DHARNESS_PANIC_TAG='"task-ude-invalid-name-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-emit-closed: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.event.closed"' -DHARNESS_PANIC_TAG='"task-ude-emit-closed-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-spawn-closed: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -DEXPECT_PANIC='"task.event.closed"' -DHARNESS_PANIC_TAG='"task-ude-spawn-closed-ok"' -o $(TEST_BIN) test/cases/task_ude/harness_panic.c $(TASK_UDE_LINK)

test-task-ude-close-event-graceful: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/015_close_event_graceful/runtime_test.c $(TASK_UDE_LINK)

test-task-ude-topic-close-races: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/016_topic_close_races/runtime_test.c $(TASK_UDE_LINK)

test-task-ude-cancel-for: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task_ude/011_cancel_for_subscription/runtime_test.c $(TASK_UDE_LINK)

.PHONY: test-native-task-spawn-for-overflow-error
test-native-task-spawn-for-overflow-error: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/070_native_task_spawn_for_overflow_error/native_task_spawn_for_options_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the native WebSocket reader publishing runtime socket events.
.PHONY: test-websocket-runtime-event-bridge
test-websocket-runtime-event-bridge: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/073_websocket_runtime_event_bridge/websocket_runtime_event_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate FlatRuntime ownership and numeric lifecycle of WebSocket connections (archive 372).
.PHONY: test-runtime-websocket-registry
test-runtime-websocket-registry: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/074_runtime_websocket_registry/runtime_websocket_registry_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate the native WebSocket server listening-socket foundation.
.PHONY: test-websocket-server-listener
test-websocket-server-listener:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/076_websocket_server_listener/websocket_server_listener_test.c src/http/flat_ws_server_transport.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c -Iexternal/hash $(LDFLAGS)

# Validate the shared TCP/TLS plaintext peer-transport adapter used by WSS server peers.
.PHONY: test-wss-peer-transport
test-wss-peer-transport:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/http -Iexternal/hash -pthread -o $(TEST_BIN) test/cases/flvm/224_wss_peer_transport/wss_peer_transport_test.c src/http/flat_ws_peer_transport.c src/http/flat_ws_server_transport.c src/http/flat_ws_server_frames.c src/common/flat_hash.c src/tls/flat_tls_stream.c src/tls/flat_tls.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)

# Validate a TLS WebSocket registry listener through nonblocking TLS handshake and HTTP Upgrade.
.PHONY: test-wss-server-tls-upgrade
test-wss-server-tls-upgrade:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iexternal/hash -Iinclude -Isrc/http -o $(TEST_BIN) test/cases/flvm/225_wss_server_tls_upgrade/wss_server_tls_upgrade_test.c src/http/flat_ws_server_registry.c src/http/flat_ws_peer_transport.c src/http/flat_ws_server_transport.c src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c src/tls/flat_tls_stream.c src/tls/flat_tls.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)

# End-to-end public FlatL WSS listener test client (OpenSSL client, public FlatL server).
.PHONY: test-wss-public-e2e
test-wss-public-e2e:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/227_wss_public_e2e/wss_public_e2e_test.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)

# Native WSS client transport: TLS verification and RFC6455 Upgrade without libcurl ws/wss support.
.PHONY: test-wss-native-client
test-wss-native-client: $(TEST_BIN)

.PHONY: print-test-wss-native-client-bin
print-test-wss-native-client-bin:
	@echo "$(WSS_NATIVE_CLIENT_BIN)"

$(TEST_BIN): $(WSS_NATIVE_CLIENT_OBJ) $(WSS_NATIVE_CLIENT_TEST_OBJ)
	@mkdir -p "$(@D)"
	$(CC) -pthread -o "$@" $(WSS_NATIVE_CLIENT_TEST_OBJ) $(WSS_NATIVE_CLIENT_OBJ) $(LDFLAGS) $(HTTP_LIBS) $$(pkg-config --cflags --libs openssl)

# Android/Termux Vulkan compute probes use persistent, configuration-specific
# caches just like the native FLVM integration helpers above. Keep shader and
# host executable artifacts under bin/test-cc so repeated suite runs only
# rebuild changed inputs. Include compiler identities and this Makefile in the
# key; changing flags or build rules therefore selects a fresh cache directory.
# Prefer clang++ when present; Ubuntu/WSL often ship only g++ (override: MATH_GPU_CXX=…).
MATH_GPU_CXX ?= $(shell command -v clang++ 2>/dev/null || command -v g++ 2>/dev/null || echo clang++)
MATH_GPU_CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
MATH_GPU_GLSLANG ?= glslangValidator
MATH_GPU_TEST_CONFIG_KEY := $(shell { printf '%s\n' '$(CC)|$(CPPFLAGS)|$(CFLAGS)|$(MATH_GPU_CXX)|$(MATH_GPU_CXXFLAGS)|$(LDFLAGS)|$(MATH_GPU_GLSLANG)|$$( $(MATH_GPU_CXX) --version 2>/dev/null | head -1 )|$$( $(MATH_GPU_GLSLANG) --version 2>/dev/null | head -1 )'; cksum Makefile; } | cksum | awk '{print $$1 "_" $$2}')
MATH_GPU_TEST_DIR = $(BINDIR)/test-cc/$(MATH_GPU_TEST_CONFIG_KEY)/math_gpu

MATH_GPU_001_BIN = $(MATH_GPU_TEST_DIR)/001_vulkan_device/probe_vulkan
MATH_GPU_002_SPV = $(MATH_GPU_TEST_DIR)/002_compute_add/add.spv
MATH_GPU_002_BIN = $(MATH_GPU_TEST_DIR)/002_compute_add/compute_vulkan
MATH_GPU_003_SPV = $(MATH_GPU_TEST_DIR)/003_compute_two_inputs/two_inputs.spv
MATH_GPU_003_BIN = $(MATH_GPU_TEST_DIR)/003_compute_two_inputs/compute_vulkan
MATH_GPU_004_SPV = $(MATH_GPU_TEST_DIR)/004_compute_boundaries/boundaries.spv
MATH_GPU_004_BIN = $(MATH_GPU_TEST_DIR)/004_compute_boundaries/compute_vulkan
MATH_GPU_005_SPV = $(MATH_GPU_TEST_DIR)/005_repeat_dispatch/repeat.spv
MATH_GPU_005_BIN = $(MATH_GPU_TEST_DIR)/005_repeat_dispatch/compute_vulkan
MATH_GPU_006_BIN = $(MATH_GPU_TEST_DIR)/006_device_lifecycle/device_lifecycle
MATH_GPU_009_SPV = $(MATH_GPU_TEST_DIR)/009_fence_sync/repeat.spv
MATH_GPU_009_BIN = $(MATH_GPU_TEST_DIR)/009_fence_sync/fence_sync
MATH_GPU_010_BIN = $(MATH_GPU_TEST_DIR)/010_runtime_context/runtime_context
MATH_GPU_011_BIN = $(MATH_GPU_TEST_DIR)/011_buffer_memory/buffer_memory
MATH_GPU_012_SPV = $(MATH_GPU_TEST_DIR)/012_runtime_dispatch/dispatch.spv
MATH_GPU_ADD_S32_SHADER = src/math_gpu/flat_math_gpu_add_s32.comp
MATH_GPU_ADD_S32_SPV_HEADER = src/lib/flat_math_gpu_add_s32_spv.h
MATH_GPU_IR_S32_SHADER = src/math_gpu/flat_math_gpu_ir_s32.comp
MATH_GPU_IR_S32_SPV_HEADER = src/lib/flat_math_gpu_ir_s32_spv.h
MATH_GPU_IR_TYPED32_SHADER = src/math_gpu/flat_math_gpu_ir_typed32.comp
MATH_GPU_IR_TYPED32_SPV_HEADER = src/lib/flat_math_gpu_ir_typed32_spv.h
MATH_GPU_IR_TYPED64_SHADER = src/math_gpu/flat_math_gpu_ir_typed64.comp
MATH_GPU_IR_TYPED64_SPV_HEADER = src/lib/flat_math_gpu_ir_typed64_spv.h
MATH_GPU_IR_F64_SHADER = src/math_gpu/flat_math_gpu_ir_f64.comp
MATH_GPU_IR_F64_SPV_HEADER = src/lib/flat_math_gpu_ir_f64_spv.h
MATH_GPU_F64_SHADER = src/math_gpu/flat_math_gpu_f64.comp
MATH_GPU_F64_SPV_HEADER = src/lib/flat_math_gpu_f64_spv.h
MATH_GPU_REDUCE_F32_SHADER = src/math_gpu/flat_math_gpu_reduce_f32.comp
MATH_GPU_REDUCE_F32_SPV_HEADER = src/lib/flat_math_gpu_reduce_f32_spv.h
MATH_GPU_REDUCE_F64_SHADER = src/math_gpu/flat_math_gpu_reduce_f64.comp
MATH_GPU_REDUCE_F64_SPV_HEADER = src/lib/flat_math_gpu_reduce_f64_spv.h
MATH_GPU_REDUCE_I32_SHADER = src/math_gpu/flat_math_gpu_reduce_i32.comp
MATH_GPU_REDUCE_I32_SPV_HEADER = src/lib/flat_math_gpu_reduce_i32_spv.h
MATH_GPU_REDUCE_I64_SHADER = src/math_gpu/flat_math_gpu_reduce_i64.comp
MATH_GPU_REDUCE_I64_SPV_HEADER = src/lib/flat_math_gpu_reduce_i64_spv.h
MATH_GPU_012_BIN = $(MATH_GPU_TEST_DIR)/012_runtime_dispatch/runtime_dispatch
MATH_GPU_063_BIN = $(MATH_GPU_TEST_DIR)/063_embedded_add_s32/embedded_add_s32

.PHONY: test-math-gpu-001 test-math-gpu-002 test-math-gpu-003 test-math-gpu-004 test-math-gpu-005 test-math-gpu-006 test-math-gpu-009 test-math-gpu-010 test-math-gpu-011 test-math-gpu-012
.PHONY: test-math-gpu-063 run-math-gpu-063
.PHONY: run-math-gpu-001 run-math-gpu-002 run-math-gpu-003 run-math-gpu-004 run-math-gpu-005 run-math-gpu-006 run-math-gpu-007 run-math-gpu-008 run-math-gpu-009 run-math-gpu-010 run-math-gpu-011 run-math-gpu-012

test-math-gpu-001: $(MATH_GPU_001_BIN)
$(MATH_GPU_001_BIN): test/cases/math_gpu/001_vulkan_device/probe_vulkan.cpp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"

$(MATH_GPU_002_SPV): test/cases/math_gpu/002_compute_add/add.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_002_BIN): test/cases/math_gpu/002_compute_add/compute_vulkan.cpp $(MATH_GPU_002_SPV) Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-002: $(MATH_GPU_002_BIN)

$(MATH_GPU_003_SPV): test/cases/math_gpu/003_compute_two_inputs/two_inputs.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_003_BIN): test/cases/math_gpu/003_compute_two_inputs/compute_vulkan.cpp $(MATH_GPU_003_SPV) Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-003: $(MATH_GPU_003_BIN)

$(MATH_GPU_004_SPV): test/cases/math_gpu/004_compute_boundaries/boundaries.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_004_BIN): test/cases/math_gpu/004_compute_boundaries/compute_vulkan.cpp $(MATH_GPU_004_SPV) Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-004: $(MATH_GPU_004_BIN)

$(MATH_GPU_005_SPV): test/cases/math_gpu/005_repeat_dispatch/repeat.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_005_BIN): test/cases/math_gpu/005_repeat_dispatch/compute_vulkan.cpp $(MATH_GPU_005_SPV) Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-005: $(MATH_GPU_005_BIN)

run-math-gpu-001: test-math-gpu-001
	@"$(MATH_GPU_001_BIN)"
run-math-gpu-002: test-math-gpu-002
	@"$(MATH_GPU_002_BIN)" "$(MATH_GPU_002_SPV)"
run-math-gpu-003: test-math-gpu-003
	@"$(MATH_GPU_003_BIN)" "$(MATH_GPU_003_SPV)"
run-math-gpu-004: test-math-gpu-004
	@"$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 1 && "$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 63 && "$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 64 && "$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 65 && "$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 256 && "$(MATH_GPU_004_BIN)" "$(MATH_GPU_004_SPV)" 1024
run-math-gpu-005: test-math-gpu-005
	@"$(MATH_GPU_005_BIN)" "$(MATH_GPU_005_SPV)"

$(MATH_GPU_006_BIN): test/cases/math_gpu/006_device_lifecycle/device_lifecycle.cpp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-006: $(MATH_GPU_006_BIN)
run-math-gpu-006: test-math-gpu-006
	@"$(MATH_GPU_006_BIN)"

# Exercise the existing partial-initialization cleanup path with a missing shader.
run-math-gpu-007: test-math-gpu-005
	@output=$$("$(MATH_GPU_005_BIN)" "$(MATH_GPU_TEST_DIR)/missing-intentionally.spv" 2>&1); status=$$?; printf '%s\n' "$$output"; test "$$status" -eq 1 && printf '%s\n' "$$output" | grep -Fq 'Cannot open SPIR-V shader:' && echo 'result: INVALID_SHADER_CLEANUP_PASS'

# Exercise deterministic rejection of a malformed SPIR-V byte length after Vulkan setup.
run-math-gpu-008: test-math-gpu-005
	@mkdir -p "$(MATH_GPU_TEST_DIR)/invalid-inputs"; printf '\001\002\003' > "$(MATH_GPU_TEST_DIR)/invalid-inputs/three-bytes.spv"; output=$$("$(MATH_GPU_005_BIN)" "$(MATH_GPU_TEST_DIR)/invalid-inputs/three-bytes.spv" 2>&1); status=$$?; printf '%s\n' "$$output"; test "$$status" -eq 1 && printf '%s\n' "$$output" | grep -Fq 'Invalid SPIR-V file size: 3' && echo 'result: INVALID_SPIRV_SIZE_CLEANUP_PASS'

# Verify repeated submissions with explicit fence completion instead of queue-idle waits.
$(MATH_GPU_009_SPV): test/cases/math_gpu/005_repeat_dispatch/repeat.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_009_BIN): test/cases/math_gpu/009_fence_sync/fence_sync.cpp $(MATH_GPU_009_SPV) Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_CXX) $(MATH_GPU_CXXFLAGS) "$<" -lvulkan -o "$@"
test-math-gpu-009: $(MATH_GPU_009_BIN)
run-math-gpu-009: test-math-gpu-009
	@"$(MATH_GPU_009_BIN)" "$(MATH_GPU_009_SPV)"

# Exercise the C runtime implementation used by the optional FlatL module.
$(MATH_GPU_010_BIN): test/cases/math_gpu/010_runtime_context/runtime_context.c src/lib/flat_math_gpu_runtime.c include/flat_math_gpu_runtime.h Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o "$@" test/cases/math_gpu/010_runtime_context/runtime_context.c src/lib/flat_math_gpu_runtime.c $(LDFLAGS) -lvulkan
test-math-gpu-010: $(MATH_GPU_010_BIN)
run-math-gpu-010: test-math-gpu-010
	@"$(MATH_GPU_010_BIN)"

# Host-visible buffer allocation, mapped reads/writes, range checks and teardown.
$(MATH_GPU_011_BIN): test/cases/math_gpu/011_buffer_memory/buffer_memory.c src/lib/flat_math_gpu_runtime.c include/flat_math_gpu_runtime.h Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o "$@" test/cases/math_gpu/011_buffer_memory/buffer_memory.c src/lib/flat_math_gpu_runtime.c $(LDFLAGS) -lvulkan
test-math-gpu-011: $(MATH_GPU_011_BIN)
run-math-gpu-011: test-math-gpu-011
	@"$(MATH_GPU_011_BIN)"

# Runtime-owned compute pipeline and fence-backed dispatch through FlatL buffers.
# Developer-only target: regenerate the checked-in embedded SPIR-V header.
# Normal builds consume the header and do not require glslangValidator.
.PHONY: math_gpu_shader math_gpu_ir_s32_shader math_gpu_ir_typed32_shader math_gpu_ir_typed64_shader math_gpu_ir_f64_shader math_gpu_reduce_f32_shader math_gpu_reduce_f64_shader math_gpu_reduce_i32_shader math_gpu_reduce_i64_shader
math_gpu_ir_s32_shader: $(MATH_GPU_IR_S32_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_S32_SHADER)" \
		--output "$(MATH_GPU_IR_S32_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_s32_spv --guard FLAT_MATH_GPU_IR_S32_SPV_H

math_gpu_ir_typed32_shader: $(MATH_GPU_IR_TYPED32_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_TYPED32_SHADER)" \
		--output "$(MATH_GPU_IR_TYPED32_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_typed32_spv --guard FLAT_MATH_GPU_IR_TYPED32_SPV_H

math_gpu_ir_typed64_shader: $(MATH_GPU_IR_TYPED64_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_TYPED64_SHADER)" \
		--output "$(MATH_GPU_IR_TYPED64_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_typed64_spv --guard FLAT_MATH_GPU_IR_TYPED64_SPV_H

math_gpu_ir_f64_shader: $(MATH_GPU_IR_F64_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_F64_SHADER)" \
		--output "$(MATH_GPU_IR_F64_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_f64_spv --guard FLAT_MATH_GPU_IR_F64_SPV_H

math_gpu_reduce_f32_shader: $(MATH_GPU_REDUCE_F32_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_F32_SHADER)" \
		--output "$(MATH_GPU_REDUCE_F32_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_f32_spv --guard FLAT_MATH_GPU_REDUCE_F32_SPV_H

math_gpu_reduce_f64_shader: $(MATH_GPU_REDUCE_F64_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_F64_SHADER)" \
		--output "$(MATH_GPU_REDUCE_F64_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_f64_spv --guard FLAT_MATH_GPU_REDUCE_F64_SPV_H

math_gpu_reduce_i32_shader: $(MATH_GPU_REDUCE_I32_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_I32_SHADER)" \
		--output "$(MATH_GPU_REDUCE_I32_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_i32_spv --guard FLAT_MATH_GPU_REDUCE_I32_SPV_H

math_gpu_reduce_i64_shader: $(MATH_GPU_REDUCE_I64_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_I64_SHADER)" \
		--output "$(MATH_GPU_REDUCE_I64_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_i64_spv --guard FLAT_MATH_GPU_REDUCE_I64_SPV_H

math_gpu_shader: $(MATH_GPU_ADD_S32_SHADER) $(MATH_GPU_IR_S32_SHADER) $(MATH_GPU_IR_TYPED32_SHADER) $(MATH_GPU_IR_TYPED64_SHADER) $(MATH_GPU_IR_F64_SHADER) $(MATH_GPU_F64_SHADER) $(MATH_GPU_REDUCE_F32_SHADER) $(MATH_GPU_REDUCE_F64_SHADER) $(MATH_GPU_REDUCE_I32_SHADER) $(MATH_GPU_REDUCE_I64_SHADER) tools/embed_spirv.js
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_ADD_S32_SHADER)" \
		--output "$(MATH_GPU_ADD_S32_SPV_HEADER)" \
		--symbol flat_math_gpu_add_s32_spv
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_S32_SHADER)" \
		--output "$(MATH_GPU_IR_S32_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_s32_spv --guard FLAT_MATH_GPU_IR_S32_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_TYPED32_SHADER)" \
		--output "$(MATH_GPU_IR_TYPED32_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_typed32_spv --guard FLAT_MATH_GPU_IR_TYPED32_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_TYPED64_SHADER)" \
		--output "$(MATH_GPU_IR_TYPED64_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_typed64_spv --guard FLAT_MATH_GPU_IR_TYPED64_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_IR_F64_SHADER)" \
		--output "$(MATH_GPU_IR_F64_SPV_HEADER)" \
		--symbol flat_math_gpu_ir_f64_spv --guard FLAT_MATH_GPU_IR_F64_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_F64_SHADER)" \
		--output "$(MATH_GPU_F64_SPV_HEADER)" \
		--symbol flat_math_gpu_f64_spv --guard FLAT_MATH_GPU_F64_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_F32_SHADER)" \
		--output "$(MATH_GPU_REDUCE_F32_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_f32_spv --guard FLAT_MATH_GPU_REDUCE_F32_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_F64_SHADER)" \
		--output "$(MATH_GPU_REDUCE_F64_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_f64_spv --guard FLAT_MATH_GPU_REDUCE_F64_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_I32_SHADER)" \
		--output "$(MATH_GPU_REDUCE_I32_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_i32_spv --guard FLAT_MATH_GPU_REDUCE_I32_SPV_H
	node tools/embed_spirv.js --compiler "$(MATH_GPU_GLSLANG)" \
		--input "$(MATH_GPU_REDUCE_I64_SHADER)" \
		--output "$(MATH_GPU_REDUCE_I64_SPV_HEADER)" \
		--symbol flat_math_gpu_reduce_i64_spv --guard FLAT_MATH_GPU_REDUCE_I64_SPV_H

$(MATH_GPU_012_SPV): test/cases/math_gpu/012_runtime_dispatch/dispatch.comp Makefile
	@mkdir -p "$(@D)"
	$(MATH_GPU_GLSLANG) -V --target-env vulkan1.0 "$<" -o "$@"
$(MATH_GPU_012_BIN): test/cases/math_gpu/012_runtime_dispatch/runtime_dispatch.c $(MATH_GPU_012_SPV) src/lib/flat_math_gpu_runtime.c include/flat_math_gpu_runtime.h Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o "$@" test/cases/math_gpu/012_runtime_dispatch/runtime_dispatch.c src/lib/flat_math_gpu_runtime.c $(LDFLAGS) -lvulkan
test-math-gpu-012: $(MATH_GPU_012_BIN)
run-math-gpu-012: test-math-gpu-012
	@"$(MATH_GPU_012_BIN)" "$(MATH_GPU_012_SPV)"

# Embedded SPIR-V: this test has no runtime shader-file or glslang dependency.
$(MATH_GPU_063_BIN): test/cases/math_gpu/063_embedded_add_s32/embedded_add_s32.c src/lib/flat_math_gpu_add_s32_spv.h src/lib/flat_math_gpu_runtime.c include/flat_math_gpu_runtime.h Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -o "$@" test/cases/math_gpu/063_embedded_add_s32/embedded_add_s32.c src/lib/flat_math_gpu_runtime.c $(LDFLAGS) $(MATH_GPU_LIBS)
test-math-gpu-063: $(MATH_GPU_063_BIN)
run-math-gpu-063: test-math-gpu-063
	@"$(MATH_GPU_063_BIN)"

# Runtime-owned WSS clients are closed and their reader threads joined at run teardown.
.PHONY: test-wss-runtime-cleanup
test-wss-runtime-cleanup:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/231_wss_runtime_cleanup/wss_runtime_cleanup_server.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)

# Integration test for FlatL sockets WebSocket native bridge.
.PHONY: test-sockets-native-bridge
test-sockets-native-bridge: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/075_sockets_native_bridge/sockets_native_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate FlatL listener connection event source and task.spawnFor payload.
.PHONY: test-websocket-listener-connection-event
test-websocket-listener-connection-event: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/094_native_ws_listener_connection_event/ws_listener_connection_event_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate FlatL server TEXT/BINARY queued sends and graceful CLOSE flush.
.PHONY: test-websocket-server-flatl-send-close
test-websocket-server-flatl-send-close: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/095_native_ws_server_send_close/ws_server_send_close_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm


# Validate independent FlatL peer subscriptions and simultaneous WebSocket clients (archive 412).
.PHONY: test-websocket-server-flatl-multi-client
test-websocket-server-flatl-multi-client: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/096_native_ws_server_multi_client/ws_server_multi_client_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Headless browser WebSocket capability/event-loop/echo smoke (Node.js 22+).
.PHONY: fleditor-wasm-websocket-smoke
fleditor-wasm-websocket-smoke: fleditor-wasm
	@$(call step_begin,fleditor-wasm-websocket-smoke)
	$(WASM_NODE) test/fleditor/wasm_websocket_smoke.mjs
	@$(call step_end)

# FlatL-level WebSocket E2E: WASM program, Node WebSocket server, event handlers and peer close.
.PHONY: fleditor-wasm-websocket-e2e
fleditor-wasm-websocket-e2e: fleditor-wasm
	@$(call step_begin,fleditor-wasm-websocket-e2e)
	$(WASM_NODE) test/fleditor/wasm_websocket_e2e.mjs
	@$(call step_end)

# Validate the native RFC 6455 HTTP Upgrade handshake and accept-key calculation.
.PHONY: test-websocket-server-upgrade
test-websocket-server-upgrade:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -Iexternal/hash -pthread -o $(TEST_BIN) test/cases/flvm/077_websocket_server_upgrade/websocket_server_upgrade_test.c src/http/flat_ws_server_transport.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS)

# Native RFC 6455 server frame parsing/writing, fragmentation and control frames.
.PHONY: test-websocket-server-frames
test-websocket-server-frames:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/078_websocket_server_frames/websocket_server_frames_test.c src/http/flat_ws_server_frames.c $(LDFLAGS)

# Thread-safe ownership registry for native WebSocket server listeners and peers.
# Incremental RFC 6455 client-frame decoder, independent of socket readiness.
.PHONY: test-websocket-server-incremental-frames
test-websocket-server-incremental-frames:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -Iinclude -pthread -o $(TEST_BIN) test/cases/flvm/088_websocket_server_incremental_frames/websocket_server_incremental_frames_test.c src/http/flat_ws_server_frame_reader.c $(LDFLAGS)

.PHONY: test-websocket-server-registry
test-websocket-server-registry:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -Iexternal/hash -Iinclude -o $(TEST_BIN) test/cases/flvm/079_websocket_server_registry/websocket_server_registry_test.c src/http/flat_ws_server_registry.c src/http/flat_ws_peer_transport.c src/http/flat_ws_server_transport.c src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c src/tls/flat_tls_stream.c src/tls/flat_tls.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)

# Runtime-owned nonblocking TCP client connect and bidirectional event delivery.
.PHONY: test-runtime-tcp-client-connect
test-runtime-tcp-client-connect: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/111_runtime_tcp_client_connect/runtime_tcp_client_connect_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime-owned concurrent TCP clients, DNS worker queue and peer-source isolation.
.PHONY: test-runtime-tcp-multi-client
test-runtime-tcp-multi-client: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/113_runtime_tcp_multi_client/runtime_tcp_multi_client_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic TCP resolver queue saturation and recovery.
# Scheduler wakeup bridge for cooperative TCP I/O waiters.
.PHONY: test-runtime-tcp-scheduler-wait
test-runtime-tcp-scheduler-wait: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/214_runtime_tcp_scheduler_wait/runtime_tcp_scheduler_wait_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

.PHONY: test-runtime-tcp-resolver-queue
test-runtime-tcp-resolver-queue: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/114_runtime_tcp_resolver_queue/runtime_tcp_resolver_queue_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# TCP resolver cancellation and runtime teardown with queued DNS work.
.PHONY: test-runtime-tcp-resolver-lifecycle
test-runtime-tcp-resolver-lifecycle: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/115_runtime_tcp_resolver_lifecycle/runtime_tcp_resolver_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# TCP resolver cancellation and teardown while workers own dequeued DNS jobs.
.PHONY: test-runtime-tcp-active-resolver
test-runtime-tcp-active-resolver: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/116_runtime_tcp_active_resolver/runtime_tcp_active_resolver_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# TCP resolver teardown stress with both workers holding dequeued jobs.
.PHONY: test-runtime-tcp-parallel-active-resolver
test-runtime-tcp-parallel-active-resolver: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/117_runtime_tcp_parallel_active_resolver/runtime_tcp_parallel_active_resolver_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime-owned bounded asynchronous DNS resolver and hostname TCP connect.
.PHONY: test-runtime-tcp-async-dns
test-runtime-tcp-async-dns: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/112_runtime_tcp_async_dns/runtime_tcp_async_dns_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime-owned raw TCP listener, peer event source and bounded output bridge.
.PHONY: test-runtime-tcp-event-bridge
test-runtime-tcp-event-bridge: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/108_runtime_tcp_server_event_bridge/runtime_tcp_event_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Raw TCP transport primitives; runtime/FlatL integration is a later phase.
.PHONY: test-tcp-transport
test-tcp-transport:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/107_tcp_transport_foundation/tcp_transport_test.c src/net/flat_tcp_transport.c $(LDFLAGS) $(if $(filter Windows_NT,$(OS)),-lws2_32,)

# Runtime-owned UDP sockets and socket/receive event delivery.
.PHONY: test-runtime-udp-event-bridge
test-runtime-udp-event-bridge: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/121_runtime_udp_event_bridge/runtime_udp_event_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

.PHONY: test-udp-transport
test-udp-transport:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/120_udp_transport_foundation/udp_transport_test.c src/net/flat_udp_transport.c src/net/flat_tcp_transport.c $(LDFLAGS) $(if $(filter Windows_NT,$(OS)),-lws2_32,)

.PHONY: test-io-reactor
test-io-reactor:
	$(CC) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/080_io_reactor/io_reactor_test.c src/common/flat_io_reactor.c $(LDFLAGS)

.PHONY: test-io-reactor-fairness
test-io-reactor-fairness:
	$(CC) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/139_io_reactor_fairness/io_reactor_fairness_test.c src/common/flat_io_reactor.c $(LDFLAGS)

.PHONY: test-runtime-event-worker-wakeup
test-runtime-event-worker-wakeup: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/081_runtime_event_worker_wakeup/runtime_event_worker_wakeup_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

.PHONY: test-runtime-websocket-ownership
test-runtime-websocket-ownership: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/082_runtime_websocket_ownership/runtime_websocket_ownership_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime-owned nonblocking WebSocket listener accept through FlatIoService.
.PHONY: test-runtime-ws-nonblocking-accept
test-runtime-ws-nonblocking-accept: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/085_runtime_ws_nonblocking_accept/runtime_ws_nonblocking_accept_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime reactor drives multiple HTTP Upgrade handshakes incrementally.
.PHONY: test-runtime-ws-incremental-upgrade
test-runtime-ws-incremental-upgrade: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/087_runtime_ws_incremental_upgrade/runtime_ws_incremental_upgrade_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime-owned single-thread I/O service over the portable readiness reactor.
.PHONY: test-io-service
test-io-service:
	$(CC) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/083_io_service/io_service_test.c src/common/flat_io_service.c src/common/flat_io_reactor.c $(LDFLAGS)

# Incremental, nonblocking RFC 6455 HTTP Upgrade parser/writer.
.PHONY: test-websocket-server-incremental-upgrade
test-websocket-server-incremental-upgrade:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -Iexternal/hash -pthread -o $(TEST_BIN) test/cases/flvm/086_websocket_server_incremental_upgrade/websocket_server_incremental_upgrade_test.c src/http/flat_ws_server_transport.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS)

# Runtime reactor decodes incoming WebSocket frames into a bounded event queue.
.PHONY: test-runtime-ws-frame-events
test-runtime-ws-frame-events: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/089_runtime_ws_frame_events/runtime_ws_frame_events_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime reactor drives bounded WebSocket outbound queues and partial writes.
.PHONY: test-runtime-ws-outbound-queue
test-runtime-ws-outbound-queue: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/090_runtime_ws_outbound_queue/runtime_ws_outbound_queue_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime automatically queues WebSocket control replies and closes peers only
# after the queued CLOSE response has been flushed.
.PHONY: test-runtime-ws-control-close-queue
test-runtime-ws-control-close-queue: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/091_runtime_ws_control_close_queue/runtime_ws_control_close_queue_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

.PHONY: test-runtime-ws-global-outbound-budget
test-runtime-ws-global-outbound-budget: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/092_runtime_ws_global_outbound_budget/runtime_ws_global_outbound_budget_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Runtime WebSocket server publishes lifecycle/data events through the shared socket broker.
.PHONY: test-runtime-ws-event-broker
test-runtime-ws-event-broker: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/093_runtime_ws_event_broker/runtime_ws_event_broker_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) -lm

# Validate FlatL WebSocket listener/peer lifecycle introspection.
.PHONY: test-websocket-server-flatl-state
test-websocket-server-flatl-state: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/097_native_ws_server_state/ws_server_state_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate FlatL listener peer enumeration snapshots.
.PHONY: test-websocket-server-flatl-peers
test-websocket-server-flatl-peers: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/098_native_ws_listener_peers/ws_listener_peers_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-websocket-server-flatl-close-all
test-websocket-server-flatl-close-all: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/099_native_ws_server_close_all/ws_server_close_all_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stress listener-wide graceful shutdown with many peers and a remote disconnect.
.PHONY: test-websocket-server-flatl-close-all-stress
test-websocket-server-flatl-close-all-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/100_native_ws_server_close_all_stress/ws_server_close_all_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministically exercise listener-wide close retry after per-peer queue backpressure.
.PHONY: test-websocket-server-flatl-close-all-backpressure
test-websocket-server-flatl-close-all-backpressure: $(FLVM_TEST_COMMON_OBJ_TESTING)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/103_native_ws_server_close_all_backpressure/ws_server_close_all_backpressure_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Saturate the runtime-wide WebSocket outbound budget across several peers and
# verify that closing peers releases reservations for subsequent close-all retries.
.PHONY: test-websocket-server-flatl-global-backpressure
test-websocket-server-flatl-global-backpressure: $(FLVM_TEST_COMMON_OBJ_TESTING)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/104_native_ws_server_global_backpressure/ws_server_global_backpressure_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify runtime teardown joins in-flight WebSocket I/O callbacks before freeing
# the registry and releases queued frames/peer descriptors across repeated cycles.
.PHONY: test-websocket-server-runtime-destroy
test-websocket-server-runtime-destroy: $(FLVM_TEST_COMMON_OBJ_TESTING)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/105_runtime_ws_destroy_lifecycle/runtime_ws_destroy_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministically inject outbound allocation failures and verify reservation rollback.
.PHONY: test-websocket-server-alloc-fault-recovery
test-websocket-server-alloc-fault-recovery: $(FLVM_TEST_COMMON_OBJ_TESTING)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/106_native_ws_server_alloc_fault_recovery/ws_alloc_fault_recovery_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-tcp-native-server-bridge
test-tcp-native-server-bridge: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/109_tcp_native_server_bridge/tcp_native_server_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-tcp-native-echo-spawn-for
test-tcp-native-echo-spawn-for: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/flvm/110_tcp_native_echo_spawn_for/tcp_native_echo_spawn_for_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Concurrent UDP producers, per-socket queue isolation and close-with-pending lifecycle.
.PHONY: test-runtime-udp-concurrency
test-runtime-udp-concurrency: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/122_runtime_udp_concurrency/runtime_udp_concurrency_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP send error injection, event reporting and cross-socket isolation.
.PHONY: test-runtime-udp-send-errors
test-runtime-udp-send-errors: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/126_runtime_udp_send_errors/runtime_udp_send_errors_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP hostname fallback must not report a transient error when a later DNS candidate succeeds.
# Zero-length UDP datagrams remain distinct from WOULD_BLOCK through runtime events and queued sends.
.PHONY: test-runtime-udp-empty-datagrams
test-runtime-udp-empty-datagrams: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/134_runtime_udp_empty_datagrams/runtime_udp_empty_datagrams_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

 .PHONY: test-runtime-udp-empty-queue-limit
test-runtime-udp-empty-queue-limit: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/135_runtime_udp_empty_queue_limit/runtime_udp_empty_queue_limit_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP receive truncation must publish an error, discard partial bytes and keep the socket usable.
.PHONY: test-runtime-udp-truncated-receive
test-runtime-udp-truncated-receive: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/137_runtime_udp_truncated_receive/runtime_udp_truncated_receive_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Maximum portable IPv4 UDP payload boundary and post-rejection socket recovery.
.PHONY: test-runtime-udp-payload-limit
test-runtime-udp-payload-limit: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/136_runtime_udp_payload_limit/runtime_udp_payload_limit_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

.PHONY: test-runtime-udp-resolver-fallback
test-runtime-udp-resolver-fallback: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/133_runtime_udp_resolver_fallback/runtime_udp_resolver_fallback_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime CANCEL closes every raw TCP and UDP endpoint before waking waiters.
.PHONY: test-runtime-transport-cancel-all
test-runtime-transport-cancel-all: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/213_runtime_transport_cancel_all/runtime_transport_cancel_all_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP close ordering against pending WRITE callbacks and active resolver jobs.
.PHONY: test-runtime-udp-close-races
test-runtime-udp-close-races: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/127_runtime_udp_close_races/runtime_udp_close_races_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic UDP resolver saturation, cancellation and teardown lifecycle.
.PHONY: test-runtime-udp-resolver-lifecycle
test-runtime-udp-resolver-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/123_runtime_udp_resolver_lifecycle/runtime_udp_resolver_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP receive batching must let another ready socket progress without reordering datagrams.
.PHONY: test-runtime-udp-receive-fairness
test-runtime-udp-receive-fairness: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/138_runtime_udp_receive_fairness/runtime_udp_receive_fairness_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# UDP socket churn, concurrent resolver jobs and close/lifecycle stress.
.PHONY: test-runtime-udp-stress
test-runtime-udp-stress: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/128_runtime_udp_stress/runtime_udp_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic UDP queued-datagram allocation failure and recovery coverage.
.PHONY: test-runtime-udp-alloc-faults
test-runtime-udp-alloc-faults: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/129_runtime_udp_alloc_faults/runtime_udp_alloc_faults_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic UDP resolver-job allocation failure and recovery coverage.
.PHONY: test-runtime-udp-resolver-alloc-faults
test-runtime-udp-resolver-alloc-faults: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/130_runtime_udp_resolver_alloc_faults/runtime_udp_resolver_alloc_faults_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic UDP pending-receive buffer allocation failure and recovery.
.PHONY: test-runtime-udp-pending-alloc-faults
test-runtime-udp-pending-alloc-faults: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/131_runtime_udp_pending_alloc_faults/runtime_udp_pending_alloc_faults_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Deterministic UDP receive/error event payload allocation failure coverage.
.PHONY: test-runtime-udp-event-alloc-faults
test-runtime-udp-event-alloc-faults: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/132_runtime_udp_event_alloc_faults/runtime_udp_event_alloc_faults_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

.PHONY: test-runtime-udp-reactor-fairness
test-runtime-udp-reactor-fairness: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/140_runtime_udp_reactor_fairness/runtime_udp_reactor_fairness_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm


.PHONY: test-http-transport
test-http-transport:
	bin/run_tests 'http[33]' -v

# FlatL Tunnel Gateway protocol v1 bounded binary frame codec.
.PHONY: test-tunnel-protocol-codec
test-tunnel-protocol-codec:
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/141_tunnel_protocol_codec/tunnel_protocol_codec_test.c src/tunnel/flat_tunnel_protocol.c $(LDFLAGS)

# FlatL Tunnel Gateway session handshake, authentication and channel lifecycle.
.PHONY: test-tunnel-session-state
test-tunnel-session-state:
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/142_tunnel_session_state/tunnel_session_state_test.c src/tunnel/flat_tunnel_session.c $(LDFLAGS)

# In-process virtual UDP network core: logical endpoint routing, datagram queues,
# wildcard binds, ephemeral ports, zero-length packets and bounded backpressure.
.PHONY: test-virtual-udp-network
test-virtual-udp-network:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/143_virtual_udp_network/virtual_udp_network_test.c src/net/flat_virtual_net.c $(LDFLAGS)

# Runtime bridge test: two independent runtimes share one in-memory virtual LAN.
.PHONY: test-runtime-virtual-udp-bridge
test-runtime-virtual-udp-bridge: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/144_runtime_virtual_udp_bridge/runtime_virtual_udp_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# FlatL-level request/reply test over the runtime's attached virtual UDP backend.
.PHONY: test-virtual-udp-flatl-e2e
test-virtual-udp-flatl-e2e: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/145_virtual_udp_flatl_e2e/virtual_udp_flatl_e2e_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Snapshot live virtual-network resources and backpressure counters.
.PHONY: test-virtual-network-stats
test-virtual-network-stats:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/150_virtual_network_stats/virtual_network_stats_test.c src/net/flat_virtual_net.c $(LDFLAGS)

# In-memory virtual TCP stream/listener core; independent of OS socket backends.
.PHONY: test-virtual-tcp-network
test-virtual-tcp-network:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/146_virtual_tcp_network/virtual_tcp_network_test.c src/net/flat_virtual_net.c $(LDFLAGS)

# TCP lifecycle hardening: multi-client isolation and bounded listener churn.
.PHONY: test-virtual-tcp-hardening
test-virtual-tcp-hardening:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/146_virtual_tcp_network/virtual_tcp_network_test.c src/net/flat_virtual_net.c $(LDFLAGS)

# Runtime adapter test: shared virtual TCP network, connection/open events,
# ordered stream delivery, half-close and bidirectional response.
.PHONY: test-runtime-virtual-tcp-bridge
test-runtime-virtual-tcp-bridge: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/147_runtime_virtual_tcp_bridge/runtime_virtual_tcp_bridge_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Runtime adapter test: asynchronous external TCP peers, send backpressure,
# receive delivery, EOF and close using a deterministic transport double.
.PHONY: test-runtime-remote-virtual-tcp
test-runtime-remote-virtual-tcp: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/170_runtime_remote_virtual_tcp/runtime_remote_virtual_tcp_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# FLT1 browser-client adapter for FlatRuntimeVirtualTcp external peers.
# FLT1 browser-client adapter for FlatRuntimeVirtualUdp external datagram peers.
.PHONY: test-tunnel-runtime-udp-client
test-tunnel-runtime-udp-client: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/172_tunnel_runtime_udp_client/tunnel_runtime_udp_client_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# FLT1 UDP client multiplexing, channel isolation, limits and close cleanup.
.PHONY: test-tunnel-runtime-udp-multiplex
test-tunnel-runtime-udp-multiplex: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/173_tunnel_runtime_udp_multiplex/tunnel_runtime_udp_multiplex_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministic functional stress for simultaneous FLT1 UDP channels and bursts.
.PHONY: test-tunnel-runtime-udp-stress
test-tunnel-runtime-udp-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/174_tunnel_runtime_udp_stress/tunnel_runtime_udp_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Informational native UDP Remote Tunnel adapter performance benchmark.
.PHONY: test-tunnel-runtime-udp-perf
test-tunnel-runtime-udp-perf: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/perf/032_udp_tunnel_client/udp_tunnel_perf.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# FLT1 UDP client reconnect lifecycle and fresh channel rebinding.
.PHONY: test-tunnel-runtime-udp-reconnect
test-tunnel-runtime-udp-reconnect: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/175_tunnel_runtime_udp_reconnect/tunnel_runtime_udp_reconnect_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-tunnel-runtime-tcp-client
test-tunnel-runtime-tcp-client: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/171_tunnel_runtime_tcp_client/tunnel_runtime_tcp_client_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# FlatL-level TCP echo and bidirectional half-close over the in-memory virtual network.
.PHONY: test-virtual-tcp-flatl-e2e
test-virtual-tcp-flatl-e2e: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/148_virtual_tcp_flatl_e2e/virtual_tcp_flatl_e2e_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Strict operation-specific payload schemas for the optional FLT1 tunnel.
.PHONY: test-tunnel-message-payloads
test-tunnel-message-payloads:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/151_tunnel_message_payloads/tunnel_message_payloads_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c $(LDFLAGS)

# WebSocket-to-FLT1 client session adapter (transport supplied by native/browser host).
.PHONY: test-tunnel-ws-adapter
test-tunnel-ws-adapter:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/152_tunnel_ws_adapter/tunnel_ws_adapter_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_ws_adapter.c $(LDFLAGS)


# Server-side FLT1 WebSocket gateway handshake and paired client/gateway interoperability.
.PHONY: test-tunnel-ws-gateway
test-tunnel-ws-gateway:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/153_tunnel_ws_gateway/tunnel_ws_gateway_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_session.c src/tunnel/flat_tunnel_ws_adapter.c src/tunnel/flat_tunnel_ws_gateway.c $(LDFLAGS)


# Native FLT1 WebSocket transport binding and real client/server loopback test.
.PHONY: test-tunnel-ws-native
test-tunnel-ws-native:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Iexternal/hash -o $(TEST_BIN) test/cases/flvm/154_tunnel_ws_native_transport/tunnel_ws_native_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_session.c src/tunnel/flat_tunnel_ws_adapter.c src/tunnel/flat_tunnel_ws_gateway.c src/tunnel/flat_tunnel_ws_native.c src/http/flat_ws_transport.c src/http/flat_wss_transport.c src/http/flat_ws_server_transport.c src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS) $(VM_EXTRA_LIBS) $(HTTP_CFLAGS) $(HTTP_LIBS)


# Browser WebSocket event-bridge binding for the FLT1 client adapter.
.PHONY: test-tunnel-ws-browser
test-tunnel-ws-browser:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/155_tunnel_ws_browser_binding/tunnel_ws_browser_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_ws_adapter.c src/tunnel/flat_tunnel_ws_browser.c $(LDFLAGS)

.PHONY: test-tunnel-ws-relay
test-tunnel-ws-relay:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Iexternal/hash -Isrc/http -o $(TEST_BIN) test/cases/flvm/156_tunnel_ws_relay_manager/tunnel_ws_relay_test.c src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c src/tunnel/flat_tunnel_session.c src/tunnel/flat_tunnel_ws_adapter.c src/tunnel/flat_tunnel_ws_gateway.c src/tunnel/flat_tunnel_ws_native.c src/tunnel/flat_tunnel_ws_relay.c src/tunnel/flat_tunnel_tcp_bridge.c src/tunnel/flat_tunnel_tcp_open.c src/tunnel/flat_tunnel_tcp_forward.c src/tunnel/flat_tunnel_tcp_listener.c src/tunnel/flat_tunnel_udp_bridge.c src/net/flat_udp_transport.c src/tunnel/flat_tunnel_connector.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_io_reactor.c src/common/flat_time.c src/http/flat_ws_transport.c src/http/flat_wss_transport.c src/http/flat_ws_server_transport.c src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c src/common/flat_hash.c external/hash/WjCryptLib_Md5.c external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c external/hash/WjCryptLib_Sha512.c $(LDFLAGS) $(VM_EXTRA_LIBS) $(HTTP_CFLAGS) $(HTTP_LIBS)

# Remote tunnel destination allowlist and resolved-IP safety policy.
.PHONY: test-tunnel-destination-policy
test-tunnel-destination-policy:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/157_tunnel_destination_policy/tunnel_destination_policy_test.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c $(LDFLAGS)

.PHONY: test-tunnel-resolver
test-tunnel-resolver:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/158_tunnel_resolver/tunnel_resolver_test.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_time.c $(LDFLAGS) -pthread

.PHONY: test-tunnel-connector
test-tunnel-connector:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/159_tunnel_pinned_connector/tunnel_connector_test.c src/tunnel/flat_tunnel_connector.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_io_reactor.c src/common/flat_time.c $(LDFLAGS) $(if $(filter Windows_NT,$(OS)),-lws2_32,)


# Remote Tunnel authenticated TCP_OPEN orchestration: async DNS -> pinned connect.
.PHONY: test-tunnel-tcp-open
test-tunnel-tcp-open:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/160_tunnel_tcp_open_manager/tunnel_tcp_open_test.c src/tunnel/flat_tunnel_tcp_open.c src/tunnel/flat_tunnel_connector.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_io_reactor.c src/common/flat_time.c $(LDFLAGS) -pthread $(if $(filter Windows_NT,$(OS)),-lws2_32,)


# Remote Tunnel bounded bidirectional TCP stream forwarder.
.PHONY: test-tunnel-tcp-forward
test-tunnel-tcp-forward:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/161_tunnel_tcp_forwarder/tunnel_tcp_forward_test.c src/tunnel/flat_tunnel_tcp_forward.c src/net/flat_tcp_transport.c src/common/flat_time.c $(LDFLAGS) $(if $(filter Windows_NT,$(OS)),-lws2_32,)


# Remote Tunnel TCP bridge: authenticated TCP_OPEN + bounded bidirectional forwarding.
.PHONY: test-tunnel-tcp-bridge
test-tunnel-tcp-bridge:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/162_tunnel_tcp_bridge/tunnel_tcp_bridge_test.c src/tunnel/flat_tunnel_tcp_bridge.c src/tunnel/flat_tunnel_tcp_open.c src/tunnel/flat_tunnel_tcp_forward.c src/tunnel/flat_tunnel_tcp_listener.c src/tunnel/flat_tunnel_udp_bridge.c src/net/flat_udp_transport.c src/tunnel/flat_tunnel_connector.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_io_reactor.c src/common/flat_time.c $(LDFLAGS) -pthread $(if $(filter Windows_NT,$(OS)),-lws2_32,)


# Remote Tunnel TCP_LISTEN/ACCEPT manager with bounded listeners and accepted peers.
.PHONY: test-tunnel-tcp-listener
test-tunnel-tcp-listener:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/flvm/163_tunnel_tcp_listener/tunnel_tcp_listener_test.c src/tunnel/flat_tunnel_tcp_listener.c src/net/flat_tcp_transport.c $(LDFLAGS) $(if $(filter Windows_NT,$(OS)),-lws2_32,)

# Remote Tunnel UDP bind/datagram bridge with bounded receive retry.
.PHONY: test-tunnel-udp-bridge
test-tunnel-udp-bridge:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/164_tunnel_udp_bridge/tunnel_udp_bridge_test.c src/tunnel/flat_tunnel_udp_bridge.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_udp_transport.c src/net/flat_tcp_transport.c src/common/flat_time.c $(LDFLAGS) -pthread $(if $(filter Windows_NT,$(OS)),-lws2_32,)

# Bounded asynchronous UDP DNS resolution and policy-checked address results.
.PHONY: test-tunnel-udp-dns
test-tunnel-udp-dns:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/165_tunnel_udp_dns_resolver/tunnel_udp_dns_test.c src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c src/net/flat_tcp_transport.c src/common/flat_time.c $(LDFLAGS) -pthread $(if $(filter Windows_NT,$(OS)),-lws2_32,)

# Standalone native FLT1 WebSocket relay service (TLS is terminated by a trusted proxy).
ifneq ($(OS),Windows_NT)
.PHONY: flat-tunnel-relay
flat-tunnel-relay: $(BINDIR)/flat-tunnel-relay$(EXEEXT)
$(BINDIR)/flat-tunnel-relay$(EXEEXT): src/tunnel/flat_tunnel_relay_main.c \
        src/tunnel/flat_tunnel_protocol.c src/tunnel/flat_tunnel_messages.c \
        src/tunnel/flat_tunnel_session.c \
        src/tunnel/flat_tunnel_ws_gateway.c src/tunnel/flat_tunnel_ws_relay.c src/tunnel/flat_tunnel_tcp_bridge.c \
        src/tunnel/flat_tunnel_tcp_open.c src/tunnel/flat_tunnel_tcp_forward.c \
        src/tunnel/flat_tunnel_tcp_listener.c src/tunnel/flat_tunnel_udp_bridge.c \
        src/net/flat_udp_transport.c src/tunnel/flat_tunnel_connector.c \
        src/tunnel/flat_tunnel_resolver.c src/tunnel/flat_tunnel_destination_policy.c \
        src/net/flat_tcp_transport.c src/common/flat_io_reactor.c src/common/flat_time.c \
        src/http/flat_ws_server_transport.c \
        src/http/flat_ws_server_frames.c src/http/flat_ws_server_frame_reader.c \
        src/common/flat_hash.c external/hash/WjCryptLib_Md5.c \
        external/hash/WjCryptLib_Sha1.c external/hash/WjCryptLib_Sha256.c \
        external/hash/WjCryptLib_Sha512.c | $(BINDIR)
	@$(call step_begin,flat-tunnel-relay)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Iexternal/hash -Isrc/http -o $@ $^ $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS)
	@$(call step_end)
else
.PHONY: flat-tunnel-relay
flat-tunnel-relay:
	@echo "flat-tunnel-relay is currently supported on POSIX hosts only"
endif

# The standalone relay is a native deliverable and is built by the default POSIX all target.
ifneq ($(OS),Windows_NT)
all: $(BINDIR)/flat-tunnel-relay$(EXEEXT)
endif

# Verify runtime-owned sync.at signed 64-bit atomic operations and worker linearizability.
.PHONY: test-runtime-atomic
test-runtime-atomic: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/006_atomic/runtime_atomic_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
# Verify cross-primitive runtime ownership, mixed task use and teardown cleanup.
.PHONY: test-runtime-sync-lifecycle
test-runtime-sync-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/007_lifecycle/runtime_sync_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Repeated four-worker cross-primitive contention and teardown stress.
.PHONY: test-runtime-sync-stress
test-runtime-sync-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/008_stress/runtime_sync_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Focused RWLock integration coverage in cooperative and native worker-pool modes.
.PHONY: test-runtime-rwlock
test-runtime-rwlock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/010_rwlock/runtime_rwlock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# RWLock cancellation: queued waiter removal and abandoned-reader handoff.
.PHONY: test-runtime-rwlock-cancel
test-runtime-rwlock-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/011_rwlock_cancel/runtime_rwlock_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# RWLock wait-graph cycle detection in cooperative and native worker-pool modes.
.PHONY: test-runtime-rwlock-deadlock
test-runtime-rwlock-deadlock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/012_rwlock_deadlock/runtime_rwlock_deadlock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministic RWLock contiguous-reader batching after a queued writer.
.PHONY: test-runtime-rwlock-reader-batch
test-runtime-rwlock-reader-batch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/013_rwlock_reader_batch/runtime_rwlock_reader_batch_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Repeated reader/writer contention and teardown stress in cooperative and native worker-pool modes.
.PHONY: test-runtime-rwlock-stress
test-runtime-rwlock-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/015_rwlock_stress/runtime_rwlock_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# RWLock deadlock detection through a non-head active reader in the wait graph.
.PHONY: test-runtime-rwlock-multi-reader-deadlock
test-runtime-rwlock-multi-reader-deadlock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/014_rwlock_multi_reader_deadlock/runtime_rwlock_multi_reader_deadlock_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Run RWLock reader/writer contention and teardown through the single-thread Emscripten shim.
.PHONY: test-runtime-rwlock-wasm-branch
test-runtime-rwlock-wasm-branch:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(filter-out -pthread,$(CFLAGS)) -DFLAT_WITH_JWT=0 -D__EMSCRIPTEN__ -o $(TEST_BIN) test/cases/sync/016_rwlock_wasm_cooperative/runtime_rwlock_wasm_cooperative_test.c $(FB_SRC) $(WASM_SYNC_TEST_VM_SRC) $(PORT_SRC) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(WASM_SYNC_TEST_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# RWLock direct spawn-argument references pin handles before a child first uses them.
.PHONY: test-runtime-rwlock-spawn-reference
test-runtime-rwlock-spawn-reference: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/017_rwlock_spawn_reference/runtime_rwlock_spawn_reference_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Keep rwState invalid-handle diagnostics consistent with other RWLock calls.
.PHONY: test-runtime-rwlock-state-invalid
test-runtime-rwlock-state-invalid: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/018_rwlock_state_invalid_handle/runtime_rwlock_state_invalid_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Validate typed Task/Barrier-Generation wait-graph traversal independently.
.PHONY: test-barrier-wait-graph
test-barrier-wait-graph:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -Isrc/common -o $(TEST_BIN) test/cases/sync/019_barrier_wait_graph/wait_graph_test.c src/common/flat_wait_graph.c $(LDFLAGS)

.PHONY: test-barrier-runtime-state
test-barrier-runtime-state:
	$(CC) $(CFLAGS) -Isrc/common -o $(TEST_BIN) test/cases/sync/020_barrier_runtime_state/barrier_runtime_state_test.c src/common/flat_runtime_barrier.c $(LDFLAGS)

.PHONY: test-runtime-barrier-scheduler
test-runtime-barrier-scheduler: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/021_barrier_scheduler/runtime_barrier_scheduler_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-probes-close
test-runtime-barrier-probes-close: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/022_barrier_probes_close/runtime_barrier_probes_close_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-panic-wake-all
test-runtime-barrier-panic-wake-all: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/023_barrier_panic_wake_all/runtime_barrier_panic_wake_all_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-cancel-waiter
test-runtime-barrier-cancel-waiter: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/024_barrier_cancel_waiter/runtime_barrier_cancel_waiter_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-close-active
test-runtime-barrier-close-active: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/025_barrier_close_active/runtime_barrier_close_active_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-stress
test-runtime-barrier-stress: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/026_barrier_stress_4/runtime_barrier_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-multiple-cohorts
test-runtime-barrier-multiple-cohorts: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/029_barrier_multiple_cohorts/runtime_barrier_multiple_cohorts_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-rwlock-wait-chain
test-runtime-barrier-rwlock-wait-chain: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/030_barrier_rwlock_wait_chain/runtime_barrier_rwlock_wait_chain_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm


.PHONY: test-runtime-barrier-rwlock-real-cycle
test-runtime-barrier-rwlock-real-cycle: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/031_barrier_rwlock_real_cycle/runtime_barrier_rwlock_real_cycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Run Barrier fixed-cohort rendezvous and reusable generations through the single-thread Emscripten shim.
.PHONY: test-runtime-barrier-wasm-branch
test-runtime-barrier-wasm-branch:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(filter-out -pthread,$(CFLAGS)) -DFLAT_WITH_JWT=0 -D__EMSCRIPTEN__ -o $(TEST_BIN) test/cases/sync/032_barrier_wasm_cooperative/runtime_barrier_wasm_cooperative_test.c $(FB_SRC) $(WASM_SYNC_TEST_VM_SRC) $(PORT_SRC) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(WASM_SYNC_TEST_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-runtime-barrier-close-live-participant
test-runtime-barrier-close-live-participant: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/sync/033_barrier_close_live_participant/runtime_barrier_close_live_participant_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-native-nonblocking
test-mq-native-nonblocking: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/mq/181_mq_native_nonblocking/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-try-receive
test-mq-try-receive: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -o $(TEST_BIN) test/cases/mq/182_mq_try_receive/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-spawnfor-subscription
test-mq-spawnfor-subscription: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/183_mq_spawnfor_subscription/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-spawnfor-delivery
test-mq-spawnfor-delivery: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/184_mq_spawnfor_delivery/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-spawnfor-native-api
test-mq-spawnfor-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/185_mq_spawnfor_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-ack-nack
test-mq-ack-nack: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/186_mq_ack_nack/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-terminal-no-reply
test-mq-terminal-no-reply: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/187_mq_terminal_no_reply/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-no-reply-management
test-mq-no-reply-management: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/188_mq_no_reply_management/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-no-reply-lifecycle
test-mq-no-reply-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/189_mq_no_reply_lifecycle/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-policy
test-mq-retry-policy: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/190_mq_retry_policy/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-scheduler-delay
test-mq-retry-scheduler-delay: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/193_mq_retry_scheduler_delay/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-delay
test-mq-retry-delay: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/192_mq_retry_delay/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-policy-native
test-mq-retry-policy-native: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/191_mq_retry_policy_native/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-validation
test-mq-retry-validation: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/194_mq_retry_validation/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-policy-update
test-mq-retry-policy-update: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/195_mq_retry_policy_update/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dead-letter-core
test-mq-dead-letter-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/196_mq_dead_letter_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dead-letter-runtime
test-mq-dead-letter-runtime: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/197_mq_dead_letter_runtime/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dead-letter-dispatch
test-mq-dead-letter-dispatch: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/198_mq_dead_letter_dispatch/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dead-letter-native-api
test-mq-dead-letter-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/199_mq_dead_letter_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dlq-management-core
test-mq-dlq-management-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/201_mq_dlq_management_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dlq-management-native-api
test-mq-dlq-management-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/202_mq_dlq_management_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-consumer-stats-core
test-mq-consumer-stats-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/206_mq_consumer_stats_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-consumer-stats-native-api
test-mq-consumer-stats-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/207_mq_consumer_stats_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-stats-example
test-mq-stats-example: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/205_mq_queue_stats_example/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-queue-stats-native-api
test-mq-queue-stats-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/204_mq_queue_stats_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dlq-recovery-example
test-mq-dlq-recovery-example: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/203_mq_dlq_recovery_example/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dead-letter-example
test-mq-dead-letter-example: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/200_mq_dead_letter_example/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-stats-core
test-mq-retry-stats-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/208_mq_retry_stats_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-retry-stats-native-api
test-mq-retry-stats-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/209_mq_retry_stats_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dlq-stats-core
test-mq-dlq-stats-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/210_mq_dlq_stats_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-dlq-stats-native-api
test-mq-dlq-stats-native-api: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/211_mq_dlq_stats_native_api/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-memory-telemetry-core
test-memory-telemetry-core: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/212_memory_telemetry_core/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -Wl,--wrap=malloc -Wl,--wrap=calloc -lm

# Integration test for task.cancel(taskId) and graceful task.shutdown().
.PHONY: test-native-task-lifecycle
test-native-task-lifecycle: $(FLVM_TEST_COMMON_PREREQS)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/task/214_native_task_lifecycle/native_task_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: fleditor-monitoring-performance-smoke fleditor-monitoring-perf
fleditor-monitoring-performance-smoke:
	$(FLEDITOR_TEST_NODE) test/fleditor/monitoring_performance_smoke.mjs

# Real WASM A/B benchmark; requires Emscripten.
fleditor-monitoring-perf: fleditor-wasm
	$(WASM_NODE) test/fleditor/monitoring_perf.mjs

.PHONY: fleditor-task-inspector-smoke
.PHONY: fleditor-monitoring-settings-smoke
fleditor-task-inspector-smoke: all
	@$(FLEDITOR_TEST_NODE) test/fleditor/task_inspector_smoke.mjs

.PHONY: fleditor-task-dependency-graph-smoke
fleditor-task-dependency-graph-smoke:
	@$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor.js
	@$(FLEDITOR_TEST_NODE) test/fleditor/task_dependency_graph_smoke.mjs

fleditor-monitoring-settings-smoke:
	$(FLEDITOR_TEST_NODE) test/fleditor/monitoring_settings_smoke.mjs

.PHONY: fleditor-task-lifecycle-diagnostics-smoke
fleditor-task-lifecycle-diagnostics-smoke:
	@$(call step_begin,fleditor-task-lifecycle-diagnostics-smoke)
	$(FLEDITOR_TEST_NODE) --check docs/fleditor_site/js/fleditor.js
	$(FLEDITOR_TEST_NODE) test/fleditor/task_lifecycle_diagnostics_smoke.mjs
	@$(call step_end)

.PHONY: fleditor-telemetry-audit-smoke
fleditor-telemetry-audit-smoke:
	$(FLEDITOR_TEST_NODE) test/fleditor/telemetry_audit_smoke.mjs

.PHONY: test-mq-blocking-send-receive
test-mq-blocking-send-receive: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/215_mq_blocking_send_receive/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Runtime cancellation must wake an indefinitely blocked MQ receiver.
.PHONY: test-mq-blocked-receive-shutdown
test-mq-blocked-receive-shutdown: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/227_mq_blocked_receive_shutdown/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-wait-graph-deadlock
test-mq-wait-graph-deadlock: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/216_mq_wait_graph_deadlock/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

.PHONY: test-mq-task-handle-refs
test-mq-task-handle-refs: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/217_mq_task_handle_refs/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministic bounded-capacity MQ producer/consumer concurrency regression.
.PHONY: test-mq-concurrent-producer-consumer
test-mq-concurrent-producer-consumer: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/218_mq_concurrent_producer_consumer/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Multi-consumer MQ delivery uniqueness and settlement regression.
.PHONY: test-mq-competing-consumers
test-mq-competing-consumers: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/219_mq_competing_consumers/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Deterministic MQ allocation-failure rollback and recovery regression.
.PHONY: test-mq-allocation-failures
test-mq-allocation-failures: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/220_mq_allocation_failures/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# MQ ACK settlement versus asynchronous task-cancellation race regression.
.PHONY: test-mq-ack-cancel-race
test-mq-ack-cancel-race: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/221_mq_ack_cancel_race/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Concurrent MQ correctness stress: bounded multi-producer/multi-consumer settlement.
.PHONY: test-mq-concurrent-settlement-stress
test-mq-concurrent-settlement-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/222_mq_concurrent_settlement_stress/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Concurrent MQ NACK/requeue followed by ACK settlement correctness regression.
.PHONY: test-mq-concurrent-nack-requeue
test-mq-concurrent-nack-requeue: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/223_mq_concurrent_nack_requeue/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Concurrent timed MQ receivers: multiple FIFO waiters, partial delivery and expiry.
.PHONY: test-mq-concurrent-timed-receivers
test-mq-concurrent-timed-receivers: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/225_mq_concurrent_timed_receivers/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Timed MQ receiver/send deadline race: every send must be accounted exactly once.
.PHONY: test-mq-timeout-delivery-race
test-mq-timeout-delivery-race: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/mq/226_mq_timeout_delivery_race/runtime_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Backend-manager contract test. The mock WebView implementation exercises
# thread ownership/lifecycle without requiring Windows or the WebView2 runtime.
.PHONY: test-uiweb-native-manager-mock
test-uiweb-native-manager-mock:
	@mkdir -p $(BINDIR)
	$(CXX) -std=c++14 -Wall -Wextra -Werror -pthread -Iinclude -Itest/uiweb/mock_webview \
		-D_WIN32 -DFLAT_UIWEB_WINDOWS_BACKEND \
		src/platform/flat_uiweb_native_windows.cpp \
		test/uiweb/native_windows_manager_mock_test.cpp \
		-o $(BINDIR)/uiweb-native-manager-mock-test
	$(BINDIR)/uiweb-native-manager-mock-test

# Optional UIWeb dependencies (not vendored in-repo). Run once: make fetch-uiweb-deps
.PHONY: fetch-uiweb-deps
fetch-uiweb-deps: $(WEBVIEW_HEADER) $(WEBVIEW2_HEADER)

$(WEBVIEW_HEADER):
	@echo "fetch-uiweb: webview/webview $(WEBVIEW_TAG) -> $(WEBVIEW_ROOT)"
	@mkdir -p external
	@tmp=$$(mktemp -d); \
	curl -fsSL -o "$$tmp/webview.zip" "https://github.com/webview/webview/archive/refs/tags/$(WEBVIEW_TAG).zip"; \
	unzip -q "$$tmp/webview.zip" -d "$$tmp"; \
	rm -rf "$(WEBVIEW_ROOT)"; \
	mv "$$tmp"/webview-* "$(WEBVIEW_ROOT)"; \
	rm -rf "$$tmp"
	@test -f "$@"

$(WEBVIEW2_HEADER):
	@echo "fetch-uiweb: Microsoft.Web.WebView2 $(WEBVIEW2_NUGET_VERSION) -> external/webview2"
	@mkdir -p external
	@tmp=$$(mktemp -d); \
	ver="$(WEBVIEW2_NUGET_VERSION)"; ver_lc=$$(printf '%s' "$$ver" | tr '[:upper:]' '[:lower:]'); \
	curl -fsSL -o "$$tmp/webview2.nupkg" \
	  "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$$ver_lc/microsoft.web.webview2.$$ver_lc.nupkg"; \
	rm -rf external/webview2; \
	mkdir -p external/webview2; \
	unzip -q "$$tmp/webview2.nupkg" -d external/webview2; \
	rm -rf "$$tmp"
	@test -f "$@"

# Optional Windows adapter object. The upstream webview C++ API is header based;
# its documented Windows system libraries and the C++ runtime are linked only
# when UIWEB=1. The default build never probes these paths or invokes CXX.
$(BINDIR)/flat_uiweb_native_windows.o: src/platform/flat_uiweb_native_windows.cpp include/flat_uiweb_native.h $(WEBVIEW_HEADER) $(WEBVIEW2_HEADER)
	@test "$(OS)" = "Windows_NT" || { echo "UIWeb Windows adapter requires a Windows/MSYS2 toolchain" >&2; exit 2; }
	@test -f "$(WEBVIEW_HEADER)" || { echo "missing $(WEBVIEW_HEADER); run: make fetch-uiweb-deps" >&2; exit 2; }
	@test -f "$(WEBVIEW2_HEADER)" || { echo "missing $(WEBVIEW2_HEADER); run: make fetch-uiweb-deps" >&2; exit 2; }
	@mkdir -p $(BINDIR)
	$(CXX) -std=c++14 -Wall -Wextra -Werror -Wno-unknown-pragmas -Iinclude -I$(WEBVIEW_ROOT)/core/include -I$(WEBVIEW2_INCLUDE) \
		-D_WIN32 -DFLAT_UIWEB_WINDOWS_BACKEND -c $< -o $@

.PHONY: uiweb-native-windows-compile
uiweb-native-windows-compile: $(BINDIR)/flat_uiweb_native_windows.o

# TLS engine foundation: memory-BIO state machine only; no FlatL native API or
# TCP transport integration is exposed in this stage.
.PHONY: test-tls-foundation
test-tls-foundation:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required (pkg-config openssl)" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/001_memory_bio_foundation/tls_foundation_test.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Bounded nonblocking adapter between the TLS Memory-BIO engine and TCP event loops.
.PHONY: test-tls-stream
test-tls-stream:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required (pkg-config openssl)" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/002_bounded_stream_adapter/tls_stream_test.c src/tls/flat_tls.c src/tls/flat_tls_stream.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Callback bridge between TLS stream and FlatRuntimeTcp event/queue adapters.
.PHONY: test-tls-tcp-bridge
test-tls-tcp-bridge:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required (pkg-config openssl)" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/003_tcp_bridge/tls_tcp_bridge_test.c src/tls/flat_tls.c src/tls/flat_tls_stream.c src/tls/flat_tls_tcp_bridge.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# End-to-end TLS over real nonblocking TCP sockets using the existing
# FlatTcpTransport and the bounded TLS bridge. This is a transport-level
# integration test; FlatRuntimeTcp event publication is integrated separately.
.PHONY: test-tls-tcp-loopback
test-tls-tcp-loopback:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required (pkg-config openssl)" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/004_loopback_tcp_e2e/tls_loopback_test.c src/net/flat_tcp_transport.c src/tls/flat_tls.c src/tls/flat_tls_stream.c src/tls/flat_tls_tcp_bridge.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl) -pthread
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Independent immutable TLS policy handles for runtime listener ownership.
.PHONY: test-tls-context-ownership
test-tls-context-ownership:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required (pkg-config openssl)" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/005_context_ownership/tls_context_ownership_test.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Typed TLS listener adapter; runtime takes an independent context clone.
.PHONY: test-tls-runtime-listener
test-tls-runtime-listener:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/006_runtime_listener_policy/runtime_tls_listener_test.c test/cases/tls/tls_listener_link_stubs.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Create a caller-owned server TLS stream from an accepted peer's policy snapshot.
.PHONY: test-tls-runtime-peer-stream
test-tls-runtime-peer-stream:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/007_runtime_peer_stream/runtime_tls_peer_stream_test.c test/cases/tls/tls_listener_link_stubs.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Runtime-owned accepted-peer TLS stream attachment and deterministic teardown.
.PHONY: test-tls-peer-stream-ownership
test-tls-peer-stream-ownership:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/008_peer_stream_ownership/runtime_tls_peer_ownership_test.c test/cases/tls/tls_listener_link_stubs.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Runtime-owned peer handshake stepping and explicit ciphertext I/O primitives.
.PHONY: test-tls-peer-handshake-step
test-tls-peer-handshake-step:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/009_peer_handshake_step/runtime_tls_handshake_step_test.c test/cases/tls/tls_listener_link_stubs.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Determine the precise next TCP readiness interest for cooperative TLS handshake.
.PHONY: test-tls-peer-handshake-interest
test-tls-peer-handshake-interest:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/009_peer_handshake_step/runtime_tls_handshake_step_test.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

.PHONY: test-tls-auto-server-handshake
test-tls-auto-server-handshake:
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/010_auto_server_handshake/runtime_tls_auto_handshake_test.c test/cases/tls/tls_listener_link_stubs.c src/tls/flat_runtime_tls_listener.c src/tls/flat_tls_stream.c src/tls/flat_tls.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/010_auto_server_handshake/server-cert.pem test/cases/tls/010_auto_server_handshake/server-key.pem

# Do not publish TLS peers until handshake ciphertext has left both bounded queues.
.PHONY: test-tls-publication-flush-barrier
test-tls-publication-flush-barrier:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/011_publication_flush_barrier/runtime_tls_publication_barrier_test.c src/tls/flat_runtime_tls_runtime.c $(LDFLAGS)
	$(TEST_BIN)

# Bidirectional TLS application records through the bounded stream adapter.
.PHONY: test-tls-application-records
test-tls-application-records:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/012_application_records/tls_application_records_test.c src/tls/flat_tls.c src/tls/flat_tls_stream.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# TLS close_notify exchange and strict handling of transport EOF without notify.
.PHONY: test-tls-shutdown
test-tls-shutdown:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@pkg-config --exists openssl || (echo "OpenSSL development package is required" >&2; exit 2)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -o $(TEST_BIN) test/cases/tls/013_shutdown/tls_shutdown_test.c src/tls/flat_tls.c src/tls/flat_tls_stream.c $(LDFLAGS) $$(pkg-config --cflags --libs openssl)
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Real TCP socket end-to-end validation for the runtime TLS server path.
.PHONY: test-runtime-tls-socket-e2e
test-runtime-tls-socket-e2e: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/014_runtime_socket_e2e/runtime_tls_socket_e2e_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

.PHONY: test-runtime-tls-backpressure-e2e
test-runtime-tls-backpressure-e2e: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/015_runtime_backpressure_e2e/runtime_tls_backpressure_e2e_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Real-socket TLS outbound backpressure and exact retry/acceptance semantics.
.PHONY: test-runtime-tls-outbound-backpressure-e2e
test-runtime-tls-outbound-backpressure-e2e: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/016_runtime_outbound_backpressure_e2e/runtime_tls_outbound_backpressure_e2e_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime TLS client connect: async DNS, automatic verified handshake and records.
.PHONY: test-runtime-tls-client-connect
test-runtime-tls-client-connect: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/017_runtime_client_connect/runtime_tls_client_connect_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem

# Public FlatL tls.connect() native integration through the runtime-owned TLS client path.
.PHONY: test-runtime-tls-native-connect
test-runtime-tls-native-connect: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/019_public_native_connect/runtime_tls_native_connect_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Public FlatL tls.listen() native integration: automatic server handshake and plaintext echo.
.PHONY: test-runtime-tls-native-listen
test-runtime-tls-native-listen: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/022_public_native_listen/runtime_tls_native_listen_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Public FlatL tls.connect() lifecycle: abort during handshake, asynchronous
# hostname-verification failure, and synchronous CA-context creation failure.
.PHONY: test-runtime-tls-native-connect-lifecycle
test-runtime-tls-native-connect-lifecycle: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/020_public_connect_lifecycle/runtime_tls_native_connect_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm

# Runtime TLS client cancellation across DNS and nonblocking TCP completion; real-socket certificate/hostname rejection.
.PHONY: test-runtime-tls-client-connect-hardening
test-runtime-tls-client-connect-hardening: $(FLVM_TEST_COMMON_OBJ_TESTING)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DFLAT_RUNTIME_TESTING $(LDFLAGS) $(FLVM_TEST_EXTRA_CPPFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/tls/018_runtime_client_connect_hardening/runtime_tls_client_connect_hardening_test.c $(FLVM_TEST_COMMON_OBJ_TESTING) $(VM_EXTRA_LIBS) $(HTTP_LIBS) $(if $(filter Windows_NT,$(OS)),-lws2_32,) -lm
	$(TEST_BIN) test/cases/tls/001_memory_bio_foundation/server-cert.pem test/cases/tls/001_memory_bio_foundation/server-key.pem test/cases/tls/018_runtime_client_connect_hardening/fixtures/expired-cert.pem test/cases/tls/018_runtime_client_connect_hardening/fixtures/expired-key.pem

.PHONY: test-wss-robustness
test-wss-robustness:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/230_wss_client_robustness/wss_robustness_test.c src/http/flat_ws_transport.c src/http/flat_wss_transport.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) $$(pkg-config --cflags --libs openssl)

# Runtime-wide CANCEL must close registered WSS clients and publish one terminal event each.
.PHONY: test-wss-cancel-cleanup
test-wss-cancel-cleanup: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/232_wss_cancel_cleanup/wss_cancel_cleanup_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Concurrent WebSocket SEND and runtime CANCEL must serialize ownership, close
# the socket, and publish exactly one terminal event.
.PHONY: test-wss-send-cancel test-wss-send-cancel-server
test-wss-send-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/233_wss_send_cancel_race/wss_send_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-wss-send-cancel-server:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/233_wss_send_cancel_race/wss_send_cancel_server.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) $(shell pkg-config --cflags --libs openssl)

# Multiple WSS reader threads must finish publication before their single
# terminal CLOSE event, and runtime CANCEL must join every reader.
.PHONY: test-wss-reader-cancel test-wss-reader-cancel-server
test-wss-reader-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/234_wss_reader_cancel_fanout/wss_reader_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-wss-reader-cancel-server:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/234_wss_reader_cancel_fanout/wss_reader_cancel_server.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) $(shell pkg-config --cflags --libs openssl)

# Repeated WSS reconnect cycles cover both local close and peer-initiated CLOSE.
.PHONY: test-wss-reconnect test-wss-reconnect-server
test-wss-reconnect: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/235_wss_reconnect_close_stress/wss_reconnect_close_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-wss-reconnect-server:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/235_wss_reconnect_close_stress/wss_reconnect_close_server.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) $(shell pkg-config --cflags --libs openssl)

# Runtime CANCEL racing an in-progress WSS connect/Upgrade must not leak a late client.
.PHONY: test-wss-connect-cancel test-wss-connect-cancel-server
test-wss-connect-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/flvm/236_wss_connect_cancel_race/wss_connect_cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-wss-connect-cancel-server:
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/flvm/236_wss_connect_cancel_race/wss_connect_cancel_server.c $(LDFLAGS) $(HTTP_CFLAGS) $(HTTP_LIBS) $(shell pkg-config --cflags --libs openssl)

# Integration test for retired secondary-index DBI handles with live snapshots/cursors.
.PHONY: test-dblm-index-drop-retired
# Native two-process DBLM DROP/recreate lifecycle test (POSIX only).
.PHONY: test-dblm-cross-process-index-generation
# Repeated two-process DROP/recreate, retained snapshot, and reopen recovery test.
.PHONY: test-dblm-cross-process-lifecycle-stress
# Two-process reset/recreate coverage for Key Tags and optional numeric DBIs.
.PHONY: test-dblm-cross-process-reset-keytags
test-dblm-cross-process-reset-keytags: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/209_cross_process_reset_keytag_lifecycle/cross_process_reset_keytag_lifecycle_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-dblm-cross-process-lifecycle-stress: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/208_cross_process_lifecycle_stress/cross_process_lifecycle_stress_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-dblm-cross-process-index-generation: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/207_cross_process_index_generation/cross_process_index_generation_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

test-dblm-index-drop-retired: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/206_index_drop_retired_snapshot/index_drop_retired_snapshot_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for DBLM resize lifecycle events and task.spawnFor delivery.
.PHONY: test-dblm-resize-events
test-dblm-resize-events: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/129_map_grow_resize_events/resize_events_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for scheduler-native DBLM waitResize (park/wakeup + timeout).
.PHONY: test-dblm-wait-resize
test-dblm-wait-resize: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/130_wait_resize/wait_resize_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for DBLM mapGrow wait/timeout coordination across runtimes.
.PHONY: test-dblm-map-grow-wait
test-dblm-map-grow-wait: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/124_map_grow_wait_other_task/dblm_map_grow_wait_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for DBLM force map growth across VM/runtime instances.
.PHONY: test-dblm-map-grow-force
test-dblm-map-grow-force: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/125_map_grow_force_abort_all/dblm_map_grow_force_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for the DBLM force native-operation gate.
.PHONY: test-dblm-map-grow-force-gate
test-dblm-map-grow-force-gate: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/127_map_grow_force_native_gate/dblm_map_grow_force_gate_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Integration test for safe force behavior with a foreign-thread LMDB writer.
.PHONY: test-dblm-map-grow-force-writer
test-dblm-map-grow-force-writer: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/128_map_grow_force_foreign_writer/dblm_map_grow_force_writer_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Standalone format-1 binary JSON codec tests.
.PHONY: test-dblm-bjson-codec
test-dblm-bjson-codec: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -o $(TEST_BIN) test/cases/dblm/218_binary_json_codec/binary_json_codec_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Standalone generic FLJ1 zero-copy accessor tests.
.PHONY: test-dblm-bjson-accessors
test-dblm-bjson-accessors: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -o $(TEST_BIN) test/cases/dblm/221_binary_json_accessors/binary_json_accessors_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

BJSON_BENCH_ITERATIONS ?= 1000

# Direct FLJ1 -> JSON text serializer tests (no FlatValue tree in serializer).
.PHONY: test-dblm-bjson-serializer
test-dblm-bjson-serializer: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -o $(TEST_BIN) test/cases/dblm/239_binary_json_direct_serializer/binary_json_direct_serializer_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Compare direct FLJ1 serialization with the previous decode + stringify path.
.PHONY: bench-dblm-bjson-serializer
bench-dblm-bjson-serializer: $(FLVM_TEST_COMMON_OBJ)
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -DBENCH_ITERATIONS=$(BJSON_BENCH_ITERATIONS) -o bin/dblm_flj1_serializer_compare test/bench/dblm_flj1_serializer_compare.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	bin/dblm_flj1_serializer_compare

# Isolate FLJ1 fast-open and root-view setup without measuring the serializer.
VIEW_BENCH_ITERATIONS ?= 200000
.PHONY: bench-dblm-bjson-view-open
bench-dblm-bjson-view-open: $(FLVM_TEST_COMMON_OBJ)
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -DVIEW_BENCH_ITERATIONS=$(VIEW_BENCH_ITERATIONS) -o bin/dblm_flj1_view_open_bench test/bench/dblm_flj1_view_open_bench.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	bin/dblm_flj1_view_open_bench

# Isolate the validation/initialization prefix of the FLJ1 GET callback.
GET_PREFIX_BENCH_ITERATIONS ?= 200000
.PHONY: bench-dblm-get-callback-prefix
bench-dblm-get-callback-prefix: $(FLVM_TEST_COMMON_OBJ)
	@mkdir -p bin
	$(CC) $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -DGET_PREFIX_BENCH_ITERATIONS=$(GET_PREFIX_BENCH_ITERATIONS) -o bin/dblm_get_callback_prefix_bench test/bench/dblm_get_callback_prefix_bench.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	bin/dblm_get_callback_prefix_bench

# Callback cost isolation suite. These diagnostic callbacks share the same
# indirect-call boundary and input fixture; they do not call LMDB or duplicate
# the production serializer/result-install path.
GET_ISOLATION_ITERATIONS ?= 200000
GET_ISOLATION_BENCH_COMMON = $(FLVM_TEST_COMMON_OBJ)
GET_ISOLATION_BENCH_FLAGS = $(CPPFLAGS) $(CFLAGS) -Iinclude -Isrc/lib -DGET_ISOLATION_ITERATIONS=$(GET_ISOLATION_ITERATIONS)
GET_ISOLATION_BENCH_LIBS = $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

bin/dblm_get_callback_minimal_bench: test/bench/dblm_get_callback_minimal_bench.c test/bench/dblm_get_callback_isolation_common.h $(GET_ISOLATION_BENCH_COMMON)
	@mkdir -p bin
	$(CC) $(GET_ISOLATION_BENCH_FLAGS) -o $@ $< $(GET_ISOLATION_BENCH_COMMON) $(GET_ISOLATION_BENCH_LIBS)

bin/dblm_get_callback_init_bench: test/bench/dblm_get_callback_init_bench.c test/bench/dblm_get_callback_isolation_common.h $(GET_ISOLATION_BENCH_COMMON)
	@mkdir -p bin
	$(CC) $(GET_ISOLATION_BENCH_FLAGS) -o $@ $< $(GET_ISOLATION_BENCH_COMMON) $(GET_ISOLATION_BENCH_LIBS)

bin/dblm_get_callback_view_bench: test/bench/dblm_get_callback_view_bench.c test/bench/dblm_get_callback_isolation_common.h $(GET_ISOLATION_BENCH_COMMON)
	@mkdir -p bin
	$(CC) $(GET_ISOLATION_BENCH_FLAGS) -o $@ $< $(GET_ISOLATION_BENCH_COMMON) $(GET_ISOLATION_BENCH_LIBS)

.PHONY: bench-dblm-get-callback-minimal
bench-dblm-get-callback-minimal: bin/dblm_get_callback_minimal_bench
	bin/dblm_get_callback_minimal_bench

.PHONY: bench-dblm-get-callback-init
bench-dblm-get-callback-init: bin/dblm_get_callback_init_bench
	bin/dblm_get_callback_init_bench

.PHONY: bench-dblm-get-callback-view
bench-dblm-get-callback-view: bin/dblm_get_callback_view_bench
	bin/dblm_get_callback_view_bench

.PHONY: bench-dblm-get-callback-suite
bench-dblm-get-callback-suite: bin/dblm_get_callback_minimal_bench bin/dblm_get_callback_init_bench bin/dblm_get_callback_view_bench
	bin/dblm_get_callback_minimal_bench
	bin/dblm_get_callback_init_bench
	bin/dblm_get_callback_view_bench
	$(MAKE) bench-dblm-bjson-view-open
	$(MAKE) bench-dblm-get-callback-prefix
	$(MAKE) bench-dblm-get-callback-runtime-suite

# Direct FLJ1 JSON_QUERY matcher tests, including malformed-record rejection.
.PHONY: test-dblm-bjson-query
test-dblm-bjson-query: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Isrc/lib -Iexternal/lmdb/liblmdb -o $(TEST_BIN) test/cases/dblm/223_binary_json_query_corruption/binary_json_query_corruption_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Standalone parser tests for the DBLM Key Tags expression language.
.PHONY: test-dblm-key-query-parser
test-dblm-key-query-parser:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc/lib -o $(TEST_BIN) src/lib/flat_dblm_key_query.c test/cases/dblm/136_key_query_parser/key_query_parser_test.c

# Standalone parser tests for DBLM primary-key Key Tags segments.
.PHONY: test-dblm-key-segments
test-dblm-key-segments:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc/lib -o $(TEST_BIN) src/lib/flat_dblm_key_segments.c test/cases/dblm/137_key_segments/key_segments_test.c

# Standalone Key Tags AST matcher tests.
.PHONY: test-dblm-key-matcher
test-dblm-key-matcher:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc/lib -o $(TEST_BIN) src/lib/flat_dblm_key_query.c src/lib/flat_dblm_key_segments.c src/lib/flat_dblm_key_match.c test/cases/dblm/138_key_matcher/key_matcher_test.c

# Two processes issue reset concurrently against independently opened DB environments.
.PHONY: test-dblm-cross-process-simultaneous-reset
test-dblm-cross-process-simultaneous-reset: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -o $(TEST_BIN) test/cases/dblm/211_cross_process_simultaneous_reset/cross_process_simultaneous_reset_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Stage991 test-only model for catalog epoch/generation cache consistency.
.PHONY: test-dblm-catalog-generation-cache
test-dblm-catalog-generation-cache:
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iexternal/lmdb/liblmdb -o $(TEST_BIN) test/cases/dblm/212_catalog_generation_cache_tests/catalog_generation_cache_tests.c external/lmdb/liblmdb/mdb.c external/lmdb/liblmdb/midl.c $(LDFLAGS) -lm

.PHONY: test-dblm-catalog-cache-registry
test-dblm-catalog-cache-registry:
	$(CC) $(CFLAGS) -Iinclude -Iexternal/lmdb/liblmdb -pthread -o /tmp/flatl-dblm-catalog-cache-registry-test \
		test/cases/dblm/215_catalog_cache_registry/catalog_cache_registry_test.c \
		src/lib/flat_dblm_catalog_cache.c external/lmdb/liblmdb/mdb.c external/lmdb/liblmdb/midl.c
	/tmp/flatl-dblm-catalog-cache-registry-test

# Persistent DBLM jsonFormat environment configuration tests.
.PHONY: test-dblm-json-format-config
test-dblm-json-format-config: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Isrc/lib -o $(TEST_BIN) test/cases/dblm/219_json_format_config/json_format_config_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Runtime integration test for format-1 primary-value storage in dblm.set().
.PHONY: test-dblm-bjson-set-storage
test-dblm-bjson-set-storage: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	@mkdir -p "$(dir $(TEST_BIN))"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -Iinclude -Isrc/lib -Iexternal/lmdb/liblmdb -o $(TEST_BIN) test/cases/dblm/220_binary_json_set_storage/binary_json_set_storage_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Runtime-integrated callback differential benchmarks. All strategies are
# separate C translation units linked into one executable to avoid five costly
# full-runtime links. Individual targets select one strategy at runtime.
GET_RUNTIME_BENCH_ITERATIONS ?= 2000
GET_RUNTIME_BENCH_FLAGS = $(CPPFLAGS) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -Iinclude -Isrc/lib -DGET_RUNTIME_ITERATIONS=$(GET_RUNTIME_BENCH_ITERATIONS)
GET_RUNTIME_BENCH_LIBS = $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
GET_RUNTIME_BENCH_SRCS = test/bench/dblm_get_runtime_callback_bench.c test/bench/dblm_get_runtime_noop_bench.c test/bench/dblm_get_runtime_init_bench.c test/bench/dblm_get_runtime_view_bench.c test/bench/dblm_get_runtime_decode_bench.c test/bench/dblm_get_runtime_full_bench.c
GET_RUNTIME_BENCH_COMMON = test/bench/dblm_get_runtime_callback_common.h $(FLVM_TEST_COMMON_OBJ)
GET_RUNTIME_BENCH_CONFIG = bin/.dblm_get_runtime_bench_$(GET_RUNTIME_BENCH_ITERATIONS)
$(GET_RUNTIME_BENCH_CONFIG):
	@mkdir -p bin
	@touch $@

bin/dblm_get_runtime_callback_bench: $(GET_RUNTIME_BENCH_SRCS) $(GET_RUNTIME_BENCH_COMMON) $(GET_RUNTIME_BENCH_CONFIG)
	@mkdir -p bin
	$(CC) $(GET_RUNTIME_BENCH_FLAGS) -o $@ $(GET_RUNTIME_BENCH_SRCS) $(FLVM_TEST_COMMON_OBJ) $(GET_RUNTIME_BENCH_LIBS)

.PHONY: bench-dblm-get-runtime-noop bench-dblm-get-runtime-init bench-dblm-get-runtime-view bench-dblm-get-runtime-decode bench-dblm-get-runtime-full bench-dblm-get-callback-runtime-suite
bench-dblm-get-runtime-noop: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench noop
bench-dblm-get-runtime-init: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench init
bench-dblm-get-runtime-view: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench view
bench-dblm-get-runtime-decode: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench decode
bench-dblm-get-runtime-full: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench full

bench-dblm-get-callback-runtime-suite: bin/dblm_get_runtime_callback_bench
	bin/dblm_get_runtime_callback_bench noop
	bin/dblm_get_runtime_callback_bench init
	bin/dblm_get_runtime_callback_bench view
	bin/dblm_get_runtime_callback_bench decode
	bin/dblm_get_runtime_callback_bench full

# Full callback investigation: standalone microbenchmarks plus runtime-integrated A/B variants.
.PHONY: bench-dblm-get-callback-suite-all
bench-dblm-get-callback-suite-all: bench-dblm-get-callback-suite

# Stage1074: DBMAR bridge per-client session ownership over the authenticated loopback listener.
.PHONY: test-dbmar-bridge-transport test-dbmar-bridge-live FORCE_DBMAR_BRIDGE
FORCE_DBMAR_BRIDGE:
$(BINDIR)/dbmar_bridge_server$(EXEEXT): FORCE_DBMAR_BRIDGE test/dbmar/bridge_server.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c | $(BINDIR)
	@if [ "$(dbmar)" != "1" ]; then echo 'DBMAR bridge requires dbmar=1' >&2; exit 2; fi
	$(CC) $(CPPFLAGS) $(CFLAGS) $(DBMAR_CFLAGS) -Iinclude -O2 -pthread -ffunction-sections -fdata-sections \
		test/dbmar/bridge_server.c src/lib/flat_dbmar_manager.c src/lib/flat_dbmar_runtime.c \
		src/common/value_pool.c src/common/value_collection.c src/common/value_json.c src/common/flat_number.c \
		src/common/value_live.c src/common/flat_locale.c src/common/value_parse.c \
		-Wl,--gc-sections $(LDFLAGS) $(DBMAR_LIBS) -o $@

test-dbmar-bridge-transport: $(BINDIR)/dbmar_bridge_server$(EXEEXT)
	@$(call announce,test-dbmar-bridge-transport: loopback bind + HTTP auth boundary)
	sh test/dbmar/test_bridge_transport.sh ./$(BINDIR)/dbmar_bridge_server$(EXEEXT)
	@$(call done_msg,test-dbmar-bridge-transport)

test-dbmar-bridge-live: $(BINDIR)/dbmar_bridge_server$(EXEEXT)
	@if [ -z "$(FLAT_DBMAR_DSN)" ]; then echo 'set FLAT_DBMAR_DSN to a test database DSN' >&2; exit 2; fi
	@$(call announce,test-dbmar-bridge-live: protocol v1 lifecycle + concurrency + session ownership + admin close-all)
	FLAT_DBMAR_DSN='$(FLAT_DBMAR_DSN)' sh test/dbmar/test_bridge_live.sh ./$(BINDIR)/dbmar_bridge_server$(EXEEXT)
	@$(call done_msg,test-dbmar-bridge-live)

# Native-call integration with the optional math plugin, while keeping flvm's
# build configuration minimal to reduce local/Termux build time.
test-fb7-native-calls-minimal:
	$(MAKE) flc
	$(MAKE) flvm-minimal http=0 dom=0 dom_compile=0 env=0 path=0 fs=0 enc=0 \
		re=0 re_compile=0 hash=0 jwt=0 bytes=0 dbsl=0 dbsl_compile=0 \
		dbmar=0 dbmar_compile=0 dblm=0 tls=0 UIWEB=0
	$(MAKE) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-native-calls-minimal)
	@sh test/fb7/native_call_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-block-calls-minimal:
	$(MAKE) flc
	$(MAKE) flvm-minimal http=0 dom=0 dom_compile=0 env=0 path=0 fs=0 enc=0 \
		re=0 re_compile=0 hash=0 jwt=0 bytes=0 dbsl=0 dbsl_compile=0 \
		dbmar=0 dbmar_compile=0 dblm=0 tls=0 UIWEB=0
	$(MAKE) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-block-calls-minimal)
	@sh test/fb7/block_call_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-foreach-free: $(BINDIR)/flc$(EXEEXT) $(BINDIR)/flvm$(EXEEXT) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-foreach-free)
	@sh test/fb7/foreach_free_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

test-fb7-foreach-free-minimal:
	$(MAKE) flc
	$(MAKE) flvm-minimal http=0 dom=0 dom_compile=0 env=0 path=0 fs=0 enc=0 \
		re=0 re_compile=0 hash=0 jwt=0 bytes=0 dbsl=0 dbsl_compile=0 \
		dbmar=0 dbmar_compile=0 dblm=0 tls=0 UIWEB=0
	$(MAKE) $(BINDIR)/libflat_math.so
	@$(call step_begin,test-fb7-foreach-free-minimal)
	@sh test/fb7/foreach_free_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)


test-fb7-for-minimal:
	$(MAKE) flc
	$(MAKE) flvm-minimal http=0 dom=0 dom_compile=0 env=0 path=0 fs=0 enc=0 \
		re=0 re_compile=0 hash=0 jwt=0 bytes=0 dbsl=0 dbsl_compile=0 \
		dbmar=0 dbmar_compile=0 dblm=0 tls=0 UIWEB=0
	@$(call step_begin,test-fb7-for-minimal)
	@sh test/fb7/for_smoke.sh ./$(BINDIR)/flc$(EXEEXT) ./$(BINDIR)/flvm$(EXEEXT)
	@$(call step_end)

# FFI2: standalone Library Manager and Symbol Resolution regression (not yet a VM module).
.PHONY: test-ffi-library-manager
test-ffi-library-manager:
	sh test/ffi/run_library_manager.sh

# FFI3: standalone C signature parser and type descriptor regression.
.PHONY: test-ffi-signature
test-ffi-signature:
	sh test/ffi/run_signature.sh

# FFI9/v31: runtime errors, callback retirement, and independent signature-handle lifecycle.
# The runtime adapter now contains the task-callback dispatcher, which uses
# FlatValue pools and the Runtime Event Broker.  Link the shared VM/runtime
# objects so those real implementations are present; a standalone FFI-only
# link would leave the dispatcher dependencies unresolved.
.PHONY: test-ffi-runtime
ifeq ($(ffi),1)
test-ffi-runtime: $(FLVM_TEST_COMMON_PREREQS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $(BINDIR)/test_ffi_runtime test/ffi/runtime.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	$(BINDIR)/test_ffi_runtime
else
test-ffi-runtime:
	$(error test-ffi-runtime requires make ffi=1)
endif

# FFI16-v31: runtime teardown must join native callback producers before freeing closures.
# Link the same cached VM/runtime objects as test-ffi-runtime: the FFI runtime
# adapter now contains task-callback dispatch code that references FlatValue
# pools and the Runtime Event Broker, even when this test uses a standalone
# (non-FlatRuntime-owned) FFI runtime.
.PHONY: test-ffi-runtime-destroy-callbacks
ifeq ($(ffi),1)
test-ffi-runtime-destroy-callbacks: $(FLVM_TEST_COMMON_PREREQS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -o $(BINDIR)/libffi_runtime_destroy_fixture.so test/ffi/runtime_destroy_fixture.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $(BINDIR)/test_ffi_runtime_destroy_callbacks test/ffi/runtime_destroy_callbacks.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) $(FFI_LINK_LIBS) -ldl -lm
	$(BINDIR)/test_ffi_runtime_destroy_callbacks $(BINDIR)/libffi_runtime_destroy_fixture.so
else
test-ffi-runtime-destroy-callbacks:
	$(error test-ffi-runtime-destroy-callbacks requires make ffi=1)
endif

.PHONY: test-ffi-symbol-pin
test-ffi-symbol-pin:
	sh test/ffi/run_library_manager.sh


.PHONY: test-ffi-callback-trampoline
test-ffi-callback-trampoline:
	sh test/ffi/run_callback_trampoline.sh

.PHONY: test-ffi-callback-bridge
test-ffi-callback-bridge:
	sh test/ffi/run_callback_bridge.sh

# FFI5: VM-level FFI native module integration.

# FFI16-v30: exercise the native callback trampoline through the existing
# runtime event broker and task.spawnFor scheduler dispatch.
.PHONY: test-ffi-vm test-ffi-fixture print-ffi-test-library-path print-ffi-task-callback-bin build-ffi-task-callback
ifeq ($(ffi),1)
# Platform-specific fixture name is passed to FlatL through FLAT_FFI_TEST_LIBRARY.
ifeq ($(OS),Windows_NT)
FFI_TEST_LIBRARY_NAME = flat_ffi_test.dll
FFI_TEST_LIBRARY_FLAGS = -shared
else ifeq ($(shell uname -s 2>/dev/null),Darwin)
FFI_TEST_LIBRARY_NAME = libflat_ffi_test.dylib
FFI_TEST_LIBRARY_FLAGS = -dynamiclib
else
FFI_TEST_LIBRARY_NAME = libflat_ffi_test.so
FFI_TEST_LIBRARY_FLAGS = -fPIC -shared
endif
FFI_TEST_LIBRARY_PATH = $(BINDIR)/$(FFI_TEST_LIBRARY_NAME)

# Keep the fixture as a normal Make target so run_tests cases can prepare it
# themselves and repeated runs reuse the up-to-date shared library.
$(FFI_TEST_LIBRARY_PATH): test/cases/mod_ffi/fixture.c | $(BINDIR)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_LIBRARY_FLAGS) -o "$@" "$<"

test-ffi-fixture: $(FFI_TEST_LIBRARY_PATH)

print-ffi-test-library-path:
	@printf '%s\n' '$(FFI_TEST_LIBRARY_PATH)'

print-ffi-task-callback-bin:
	@printf '%s\n' '$(FFI_TASK_CALLBACK_BIN)'

# This is a build helper used by case.toml. The default output lives in the
# flag-specific test-cc cache; a caller may override it with a temp path.
FFI_TASK_CALLBACK_BIN ?= $(BINDIR)/test-cc/$(FLVM_TEST_CONFIG_KEY)/mod_ffi/012_async_task_callback/async_task_callback_test$(EXEEXT)
$(FFI_TASK_CALLBACK_BIN): test/cases/mod_ffi/012_async_task_callback/async_task_callback_test.c $(FLVM_TEST_COMMON_PREREQS)
	@mkdir -p "$(dir $@)"
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o "$@" "$<" $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) $(FFI_LINK_LIBS) -lm

build-ffi-task-callback: $(FFI_TASK_CALLBACK_BIN)

# Public test target runs the real case through bin/run_tests and reports its
# assertion result; it is not merely a silent C compilation target.
.PHONY: test-ffi-task-callback
test-ffi-task-callback: flc flvm test-ffi-fixture $(BINDIR)/run_tests$(EXEEXT)
	@./$(BINDIR)/run_tests$(EXEEXT) -e 'mod_ffi[12]'

test-ffi-vm: flc flvm test-ffi-fixture $(BINDIR)/run_tests$(EXEEXT)
	FLAT_FFI_TEST_LIBRARY='$(FFI_TEST_LIBRARY_PATH)' ./$(BINDIR)/run_tests$(EXEEXT) -v mod_ffi
	CC='$(CC)' CPPFLAGS='$(CPPFLAGS)' CFLAGS='$(CFLAGS)' sh test/ffi/run_exports.sh '$(FFI_TEST_LIBRARY_PATH)'
else
.PHONY: test-ffi-task-callback test-ffi-fixture build-ffi-task-callback print-ffi-test-library-path print-ffi-task-callback-bin
test-ffi-task-callback test-ffi-fixture build-ffi-task-callback print-ffi-test-library-path print-ffi-task-callback-bin:
	$(error $@ requires make ffi=1)
test-ffi-vm:
	$(error test-ffi-vm requires make ffi=1)
endif

.PHONY: test-ffi-call
ifeq ($(ffi),1)
ifeq ($(OS),Windows_NT)
FFI_TEST_THREAD_FLAGS =
FFI_TEST_LOADER_LIBS =
else
FFI_TEST_THREAD_FLAGS = -pthread
FFI_TEST_LOADER_LIBS = -ldl
endif
test-ffi-call:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_call test/ffi/call.c src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c $(LDFLAGS) $(FFI_LINK_LIBS) $(FFI_TEST_LOADER_LIBS) -lm
	$(BINDIR)/test_ffi_call
else
test-ffi-call:
	$(error test-ffi-call requires make ffi=1)
endif

# FFI16-v31: call and retained-callback activity leases across DRAIN/CANCEL.
FFI_ACTIVITY_FIXTURE_PATH = $(BINDIR)/flat_ffi_activity_fixture$(suffix $(FFI_TEST_LIBRARY_NAME))
.PHONY: test-ffi-runtime-activity
ifeq ($(ffi),1)
ifeq ($(OS),Windows_NT)
test-ffi-runtime-activity:
	@echo "ffi runtime activity integration: SKIP (POSIX test fixture)"
else
test-ffi-runtime-activity: $(FLVM_TEST_COMMON_OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) $(FFI_TEST_LIBRARY_FLAGS) -o $(FFI_ACTIVITY_FIXTURE_PATH) test/ffi/call_manager_destroy_fixture.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_runtime_activity test/ffi/runtime_activity.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
	$(BINDIR)/test_ffi_runtime_activity '$(FFI_ACTIVITY_FIXTURE_PATH)'
endif
else
test-ffi-runtime-activity:
	$(error test-ffi-runtime-activity requires make ffi=1)
endif

# FFI16-v25: manager destruction drains already-entered wait operations.
.PHONY: test-ffi-call-manager-destroy
ifeq ($(ffi),1)
test-ffi-call-manager-destroy:
	sh test/ffi/run_call_manager_destroy.sh
else
test-ffi-call-manager-destroy:
	$(error test-ffi-call-manager-destroy requires make ffi=1)
endif

# FFI15-v4: waiters racing call-handle close while the native worker is active.
.PHONY: test-ffi-call-races
ifeq ($(ffi),1)
ifeq ($(OS),Windows_NT)
test-ffi-call-races:
	@echo "ffi call wait/close races: SKIP (POSIX pthread regression)"
else
test-ffi-call-races:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_LIBRARY_FLAGS) -o $(FFI_TEST_LIBRARY_PATH) test/cases/mod_ffi/fixture.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_call_races test/ffi/call_races.c src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c $(LDFLAGS) $(FFI_LINK_LIBS) $(FFI_TEST_LOADER_LIBS) -lm
	$(BINDIR)/test_ffi_call_races
endif
else
test-ffi-call-races:
	$(error test-ffi-call-races requires make ffi=1)
endif

# FFI15-v5: call start racing symbol and library handle closure.
.PHONY: test-ffi-start-close-races
ifeq ($(ffi),1)
ifeq ($(OS),Windows_NT)
test-ffi-start-close-races:
	@echo "ffi start/close races: SKIP (POSIX pthread regression)"
else
test-ffi-start-close-races:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_LIBRARY_FLAGS) -o $(FFI_TEST_LIBRARY_PATH) test/cases/mod_ffi/fixture.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_start_close_races test/ffi/start_close_races.c src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c $(LDFLAGS) $(FFI_LINK_LIBS) $(FFI_TEST_LOADER_LIBS) -lm
	$(BINDIR)/test_ffi_start_close_races
endif
else
test-ffi-start-close-races:
	$(error test-ffi-start-close-races requires make ffi=1)
endif

# FFI15-v6: orderly manager teardown with an active native call.
.PHONY: test-ffi-destroy-active
ifeq ($(ffi),1)
ifeq ($(OS),Windows_NT)
test-ffi-destroy-active:
	@echo "ffi manager teardown: SKIP (POSIX fixture path in this regression)"
else
test-ffi-destroy-active:
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_LIBRARY_FLAGS) -o $(FFI_TEST_LIBRARY_PATH) test/cases/mod_ffi/fixture.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_destroy_active test/ffi/destroy_active.c src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c $(LDFLAGS) $(FFI_LINK_LIBS) $(FFI_TEST_LOADER_LIBS) -lm
	$(BINDIR)/test_ffi_destroy_active
endif
else
test-ffi-destroy-active:
	$(error test-ffi-destroy-active requires make ffi=1)
endif

# FFI10: concurrent call-handle stress against one shared symbol/signature.
.PHONY: test-ffi-stress
ifeq ($(ffi),1)
test-ffi-stress: test-ffi-vm
	$(CC) $(CPPFLAGS) $(CFLAGS) $(FFI_TEST_THREAD_FLAGS) -o $(BINDIR)/test_ffi_stress test/ffi/stress.c src/ffi/flat_ffi_library.c src/ffi/flat_ffi_signature.c src/ffi/flat_ffi_call.c $(LDFLAGS) $(FFI_LINK_LIBS) $(FFI_TEST_LOADER_LIBS) -lm
	$(BINDIR)/test_ffi_stress
else
test-ffi-stress:
	$(error test-ffi-stress requires make ffi=1)
endif

.PHONY: test-ffi-callback-bridge-destroy
test-ffi-callback-bridge-destroy:
	sh test/ffi/run_callback_bridge_destroy.sh

.PHONY: test-ffi-callback-bridge-split
test-ffi-callback-bridge-split:
	sh test/ffi/run_callback_bridge_split.sh

# Verify external activity leases gate STOPPED and destruction in both shutdown modes.
.PHONY: test-runtime-activity-shutdown
test-runtime-activity-shutdown: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/schedule/040_runtime_external_activity_shutdown/activity_shutdown_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Standalone C capability report for the Vulkan device/driver used by math_gpu.
MATH_GPU_013_BIN = $(MATH_GPU_TEST_DIR)/013_capabilities/probe_capabilities
.PHONY: test-math-gpu-013 run-math-gpu-013
test-math-gpu-013: $(MATH_GPU_013_BIN)
$(MATH_GPU_013_BIN): test/cases/math_gpu/013_capabilities/probe_capabilities.c Makefile
	@mkdir -p "$(@D)"
	$(CC) $(CPPFLAGS) $(CFLAGS) $(VULKAN_CFLAGS) "$<" $(LDFLAGS) $(if $(strip $(VULKAN_LIBS)),$(VULKAN_LIBS),-lvulkan) -o "$@"
run-math-gpu-013: test-math-gpu-013
	@"$(MATH_GPU_013_BIN)"

# Verify DRAIN lets active math_gpu worker dispatches finish before runtime teardown.
.PHONY: test-worker-math-gpu-drain
test-worker-math-gpu-drain: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/math_gpu/128_worker_drain_during_dispatch/drain_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm

# Verify CANCEL waits for active math_gpu worker dispatches to release Vulkan resources safely.
.PHONY: test-worker-math-gpu-cancel
test-worker-math-gpu-cancel: $(FLVM_TEST_COMMON_OBJ)
	@test -n "$(TEST_BIN)" || (echo "TEST_BIN is required" >&2; exit 2)
	$(CC) $(CFLAGS) -pthread -o $(TEST_BIN) test/cases/math_gpu/129_worker_cancel_during_dispatch/cancel_test.c $(FLVM_TEST_COMMON_OBJ) $(LDFLAGS) $(FLC_LDFLAGS) $(EXPORT_DYNAMIC) $(VM_EXTRA_LIBS) $(UIWEB_NATIVE_LIBS) $(HTTP_CFLAGS) $(DOM_CFLAGS) $(RE_CFLAGS) $(HASH_CFLAGS) $(HTTP_LIBS) $(DOM_LIBS) $(RE_LIBS) -lm
