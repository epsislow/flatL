#ifndef FLAT_FFI_LIBRARY_H
#define FLAT_FFI_LIBRARY_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FlatFfiLibraryManager FlatFfiLibraryManager;
typedef struct FlatFfiLibraryPin FlatFfiLibraryPin;
typedef struct FlatFfiSymbolPin FlatFfiSymbolPin;
typedef uint64_t FlatFfiLibraryHandle;
typedef uint64_t FlatFfiSymbolHandle;

#define FLAT_FFI_LIBRARY_OK 0
#define FLAT_FFI_LIBRARY_ERROR (-1)

/* A manager owns all public handles and library generations created through it. */
FlatFfiLibraryManager *flat_ffi_library_manager_create(void);
/* Releases remaining library/symbol handles and generations. Destroy the call
   manager first; no external pins or concurrent API entry may remain. */
void flat_ffi_library_manager_destroy(FlatFfiLibraryManager *manager);

/* Each successful open returns a distinct handle. Identical OPEN identities share a generation. */
int flat_ffi_library_open(FlatFfiLibraryManager *manager,
                          const char *path,
                          FlatFfiLibraryHandle *out_handle,
                          char *error,
                          size_t error_capacity);

/* Closes one public handle. The generation is retired when its final handle closes. */
int flat_ffi_library_close(FlatFfiLibraryManager *manager,
                           FlatFfiLibraryHandle handle,
                           char *error,
                           size_t error_capacity);

/* Pins the generation while a future FFI invocation may execute code from it. */
int flat_ffi_library_pin(FlatFfiLibraryManager *manager,
                         FlatFfiLibraryHandle handle,
                         FlatFfiLibraryPin **out_pin,
                         char *error,
                         size_t error_capacity);
void flat_ffi_library_unpin(FlatFfiLibraryPin *pin);

/* Resolve a symbol from an OPEN library generation. Each symbol handle pins
   that generation independently and must be released with symbol_close(). */
int flat_ffi_symbol_open(FlatFfiLibraryManager *manager,
                          FlatFfiLibraryHandle library,
                          const char *name,
                          FlatFfiSymbolHandle *out_symbol,
                          char *error,
                          size_t error_capacity);
/* Returns the resolved address while the symbol handle remains open. */
int flat_ffi_symbol_address(FlatFfiLibraryManager *manager,
                             FlatFfiSymbolHandle symbol,
                             void **out_address,
                             char *error,
                             size_t error_capacity);
/* Atomically retain a symbol's library generation and copy its address.
   The returned pin remains valid even if symbol_close() races or completes.
   Release it with flat_ffi_symbol_unpin() after the native call has finished. */
int flat_ffi_symbol_pin(FlatFfiLibraryManager *manager,
                        FlatFfiSymbolHandle symbol,
                        FlatFfiSymbolPin **out_pin,
                        void **out_address,
                        char *error,
                        size_t error_capacity);
void flat_ffi_symbol_unpin(FlatFfiSymbolPin *pin);
int flat_ffi_symbol_close(FlatFfiLibraryManager *manager,
                          FlatFfiSymbolHandle symbol,
                          char *error,
                          size_t error_capacity);


typedef struct FlatFfiExportInfo {
    char *name;
    char kind[16]; /* function, object, unknown */
    uintptr_t address;
    uint64_t size;
} FlatFfiExportInfo;

/* Snapshot of defined, externally visible ELF dynamic symbols. The caller
   owns the returned array and each name; release with exports_free(). */
int flat_ffi_library_exports(FlatFfiLibraryManager *manager,
                             FlatFfiLibraryHandle library,
                             FlatFfiExportInfo **out_exports,
                             size_t *out_count,
                             char *error,
                             size_t error_capacity);
void flat_ffi_library_exports_free(FlatFfiExportInfo *exports, size_t count);

/* Diagnostic snapshot intended for tests and runtime observability. */
typedef struct FlatFfiLibraryStats {
    size_t open_generations;
    size_t retired_generations;
    size_t public_handles;
    size_t active_pins;
} FlatFfiLibraryStats;
int flat_ffi_library_stats(FlatFfiLibraryManager *manager, FlatFfiLibraryStats *out_stats);

#ifdef __cplusplus
}
#endif
#endif
