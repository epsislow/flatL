#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#include "flat_ffi_library.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>
#endif

typedef enum FlatFfiGenerationState {
    FLAT_FFI_GEN_OPEN = 1,
    FLAT_FFI_GEN_RETIRED = 2
} FlatFfiGenerationState;

typedef struct FlatFfiGeneration {
    char *identity;
    uint64_t id;
    void *loader_handle;
    size_t public_handles;
    size_t active_pins;
    FlatFfiGenerationState state;
    struct FlatFfiGeneration *next;
} FlatFfiGeneration;

typedef struct FlatFfiSymbolEntry {
    FlatFfiSymbolHandle id;
    FlatFfiGeneration *generation;
    void *address;
    struct FlatFfiSymbolEntry *next;
} FlatFfiSymbolEntry;

typedef struct FlatFfiHandleEntry {
    FlatFfiLibraryHandle id;
    FlatFfiGeneration *generation;
    int closed;
    struct FlatFfiHandleEntry *next;
} FlatFfiHandleEntry;

struct FlatFfiLibraryManager {
#if defined(_WIN32)
    CRITICAL_SECTION mutex;
#else
    pthread_mutex_t mutex;
#endif
    FlatFfiGeneration *generations;
    FlatFfiHandleEntry *handles;
    FlatFfiSymbolEntry *symbols;
    uint64_t next_handle;
    uint64_t next_symbol;
    uint64_t next_generation;
    int destroying;
};

struct FlatFfiLibraryPin {
    FlatFfiLibraryManager *manager;
    FlatFfiGeneration *generation;
};

struct FlatFfiSymbolPin {
    FlatFfiLibraryManager *manager;
    FlatFfiGeneration *generation;
};

static int manager_lock(FlatFfiLibraryManager *m) {
#if defined(_WIN32)
    EnterCriticalSection(&m->mutex); return 0;
#else
    return pthread_mutex_lock(&m->mutex);
#endif
}
static void manager_unlock(FlatFfiLibraryManager *m) {
#if defined(_WIN32)
    LeaveCriticalSection(&m->mutex);
#else
    (void)pthread_mutex_unlock(&m->mutex);
#endif
}
static void set_error(char *dst, size_t cap, const char *msg) {
    if (dst && cap) { snprintf(dst, cap, "%s", msg ? msg : "ffi.error"); }
}
static void loader_close(void *h) {
    if (!h) return;
#if defined(_WIN32)
    (void)FreeLibrary((HMODULE)h);
#else
    (void)dlclose(h);
#endif
}
static void *loader_open(const char *path, char *error, size_t cap) {
#if defined(_WIN32)
    HMODULE h = LoadLibraryA(path);
    if (!h) { snprintf(error, cap, "ffi.load-failed: Windows error %lu", (unsigned long)GetLastError()); return NULL; }
    return (void *)h;
#else
    void *h;
    (void)dlerror();
    h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) set_error(error, cap, dlerror());
    return h;
#endif
}
static char *canonical_identity(const char *path, char *error, size_t cap) {
#if defined(_WIN32)
    DWORD n;
    char *buf;
    if (!path || !path[0]) { set_error(error, cap, "ffi.invalid-path"); return NULL; }
    n = GetFullPathNameA(path, 0, NULL, NULL);
    if (!n) { set_error(error, cap, "ffi.canonicalize-failed"); return NULL; }
    buf = (char *)malloc((size_t)n + 1);
    if (!buf) { set_error(error, cap, "ffi.out-of-memory"); return NULL; }
    if (!GetFullPathNameA(path, n + 1, buf, NULL)) { free(buf); set_error(error, cap, "ffi.canonicalize-failed"); return NULL; }
    return buf;
#else
    char resolved[PATH_MAX];
    char *copy;
    if (!path || !path[0]) { set_error(error, cap, "ffi.invalid-path"); return NULL; }
    if (realpath(path, resolved)) {
        copy = strdup(resolved);
    } else {
        /* Permit loader search names (e.g. libm.so.6) as stable literal identities. */
        if (strchr(path, '/')) { set_error(error, cap, "ffi.canonicalize-failed: path does not resolve"); return NULL; }
        copy = strdup(path);
    }
    if (!copy) set_error(error, cap, "ffi.out-of-memory");
    return copy;
#endif
}
static int identity_equal(const char *a, const char *b) {
#if defined(_WIN32)
    return _stricmp(a, b) == 0;
#else
    return strcmp(a, b) == 0;
#endif
}
static FlatFfiGeneration *find_open_generation(FlatFfiLibraryManager *m, const char *identity) {
    FlatFfiGeneration *g;
    for (g = m->generations; g; g = g->next)
        if (g->state == FLAT_FFI_GEN_OPEN && identity_equal(g->identity, identity)) return g;
    return NULL;
}
static FlatFfiHandleEntry *find_handle(FlatFfiLibraryManager *m, FlatFfiLibraryHandle id) {
    FlatFfiHandleEntry *h;
    for (h = m->handles; h; h = h->next) if (h->id == id) return h;
    return NULL;
}
static void unlink_generation(FlatFfiLibraryManager *m, FlatFfiGeneration *g) {
    FlatFfiGeneration **p = &m->generations;
    while (*p && *p != g) p = &(*p)->next;
    if (*p) *p = g->next;
}
static void destroy_generation(FlatFfiGeneration *g) {
    if (!g) return;
    loader_close(g->loader_handle);
    free(g->identity);
    free(g);
}

FlatFfiLibraryManager *flat_ffi_library_manager_create(void) {
    FlatFfiLibraryManager *m = (FlatFfiLibraryManager *)calloc(1, sizeof(*m));
    if (!m) return NULL;
#if defined(_WIN32)
    InitializeCriticalSection(&m->mutex);
#else
    if (pthread_mutex_init(&m->mutex, NULL) != 0) { free(m); return NULL; }
#endif
    m->next_handle = 1;
    m->next_symbol = 1;
    m->next_generation = 1;
    return m;
}

void flat_ffi_library_manager_destroy(FlatFfiLibraryManager *m) {
    FlatFfiGeneration *g, *gn;
    FlatFfiHandleEntry *h, *hn;
    FlatFfiSymbolEntry *se, *sen;
    if (!m) return;
    manager_lock(m); m->destroying = 1;
    g = m->generations; m->generations = NULL;
    h = m->handles; m->handles = NULL;
    se = m->symbols; m->symbols = NULL;
    manager_unlock(m);
    for (; g; g = gn) { gn = g->next; destroy_generation(g); }
    for (; h; h = hn) { hn = h->next; free(h); }
    for (; se; se = sen) { sen = se->next; free(se); }
#if defined(_WIN32)
    DeleteCriticalSection(&m->mutex);
#else
    pthread_mutex_destroy(&m->mutex);
#endif
    free(m);
}

int flat_ffi_library_open(FlatFfiLibraryManager *m, const char *path,
                          FlatFfiLibraryHandle *out, char *error, size_t cap) {
    char *identity;
    void *loaded = NULL;
    FlatFfiGeneration *g;
    FlatFfiHandleEntry *entry;
    if (out) *out = 0;
    if (!m || !out) { set_error(error, cap, "ffi.invalid-argument"); return -1; }
    identity = canonical_identity(path, error, cap);
    if (!identity) return -1;
    /* Load a candidate outside the registry lock. A racing opener may publish
       the same identity first; in that case this temporary loader reference is dropped. */
    loaded = loader_open(path, error, cap);
    if (!loaded) { free(identity); return -1; }
    entry = (FlatFfiHandleEntry *)calloc(1, sizeof(*entry));
    if (!entry) { loader_close(loaded); free(identity); set_error(error, cap, "ffi.out-of-memory"); return -1; }

    if (manager_lock(m) != 0) { free(entry); loader_close(loaded); free(identity); set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    if (m->destroying) { manager_unlock(m); free(entry); loader_close(loaded); free(identity); set_error(error, cap, "ffi.manager-destroying"); return -1; }
    if (m->next_handle == 0 || m->next_handle == UINT64_MAX) {
        manager_unlock(m); free(entry); loader_close(loaded); free(identity); set_error(error, cap, "ffi.handle-space-exhausted"); return -1;
    }
    g = find_open_generation(m, identity);
    if (!g) {
        g = (FlatFfiGeneration *)calloc(1, sizeof(*g));
        if (!g) { manager_unlock(m); free(entry); loader_close(loaded); free(identity); set_error(error, cap, "ffi.out-of-memory"); return -1; }
        g->identity = identity; identity = NULL;
        g->loader_handle = loaded; loaded = NULL;
        g->id = m->next_generation++;
        g->state = FLAT_FFI_GEN_OPEN;
        g->next = m->generations; m->generations = g;
    }
    entry->id = m->next_handle++;
    entry->generation = g;
    entry->next = m->handles; m->handles = entry;
    g->public_handles++;
    *out = entry->id;
    manager_unlock(m);
    loader_close(loaded);
    free(identity);
    return 0;
}

int flat_ffi_library_close(FlatFfiLibraryManager *m, FlatFfiLibraryHandle id, char *error, size_t cap) {
    FlatFfiHandleEntry *h;
    FlatFfiGeneration *g, *to_destroy = NULL;
    if (!m || !id) { set_error(error, cap, "ffi.invalid-handle"); return -1; }
    if (manager_lock(m) != 0) { set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    h = find_handle(m, id);
    if (!h || h->closed || !h->generation) { manager_unlock(m); set_error(error, cap, "ffi.invalid-or-closed-handle"); return -1; }
    h->closed = 1; g = h->generation;
    {
        FlatFfiHandleEntry **p = &m->handles;
        while (*p && *p != h) p = &(*p)->next;
        if (*p) *p = h->next;
    }
    free(h);
    if (g->public_handles) g->public_handles--;
    if (g->public_handles == 0 && g->state == FLAT_FFI_GEN_OPEN) g->state = FLAT_FFI_GEN_RETIRED;
    if (g->state == FLAT_FFI_GEN_RETIRED && g->active_pins == 0) { unlink_generation(m, g); to_destroy = g; }
    manager_unlock(m);
    destroy_generation(to_destroy);
    return 0;
}

int flat_ffi_library_pin(FlatFfiLibraryManager *m, FlatFfiLibraryHandle id,
                         FlatFfiLibraryPin **out, char *error, size_t cap) {
    FlatFfiHandleEntry *h;
    FlatFfiLibraryPin *pin;
    if (out) *out = NULL;
    if (!m || !id || !out) { set_error(error, cap, "ffi.invalid-argument"); return -1; }
    pin = (FlatFfiLibraryPin *)calloc(1, sizeof(*pin));
    if (!pin) { set_error(error, cap, "ffi.out-of-memory"); return -1; }
    if (manager_lock(m) != 0) { free(pin); set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    h = find_handle(m, id);
    if (!h || h->closed || !h->generation || h->generation->state != FLAT_FFI_GEN_OPEN) {
        manager_unlock(m); free(pin); set_error(error, cap, "ffi.invalid-or-retired-handle"); return -1;
    }
    h->generation->active_pins++;
    pin->manager = m; pin->generation = h->generation;
    manager_unlock(m);
    *out = pin;
    return 0;
}

void flat_ffi_library_unpin(FlatFfiLibraryPin *pin) {
    FlatFfiLibraryManager *m;
    FlatFfiGeneration *g, *to_destroy = NULL;
    if (!pin) return;
    m = pin->manager; g = pin->generation;
    if (m && manager_lock(m) == 0) {
        if (g->active_pins) g->active_pins--;
        if (g->state == FLAT_FFI_GEN_RETIRED && g->public_handles == 0 && g->active_pins == 0) {
            unlink_generation(m, g); to_destroy = g;
        }
        manager_unlock(m);
    }
    destroy_generation(to_destroy);
    free(pin);
}

static FlatFfiSymbolEntry *find_symbol(FlatFfiLibraryManager *m, FlatFfiSymbolHandle id) {
    FlatFfiSymbolEntry *s;
    for (s = m->symbols; s; s = s->next) if (s->id == id) return s;
    return NULL;
}

int flat_ffi_symbol_open(FlatFfiLibraryManager *m, FlatFfiLibraryHandle library,
                         const char *name, FlatFfiSymbolHandle *out,
                         char *error, size_t cap) {
    FlatFfiHandleEntry *h;
    FlatFfiSymbolEntry *entry;
    void *address = NULL;
    if (out) *out = 0;
    if (!m || !library || !name || !name[0] || !out) {
        set_error(error, cap, "ffi.invalid-argument"); return -1;
    }
    entry = (FlatFfiSymbolEntry *)calloc(1, sizeof(*entry));
    if (!entry) { set_error(error, cap, "ffi.out-of-memory"); return -1; }
    if (manager_lock(m) != 0) { free(entry); set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    h = find_handle(m, library);
    if (!h || h->closed || !h->generation || h->generation->state != FLAT_FFI_GEN_OPEN) {
        manager_unlock(m); free(entry); set_error(error, cap, "ffi.invalid-or-retired-handle"); return -1;
    }
    if (m->next_symbol == 0 || m->next_symbol == UINT64_MAX) {
        manager_unlock(m); free(entry); set_error(error, cap, "ffi.symbol-handle-space-exhausted"); return -1;
    }
#if defined(_WIN32)
    address = (void *)GetProcAddress((HMODULE)h->generation->loader_handle, name);
    if (!address) {
        DWORD e = GetLastError(); manager_unlock(m); free(entry);
        if (error && cap) snprintf(error, cap, "ffi.symbol-not-found: Windows error %lu", (unsigned long)e);
        return -1;
    }
#else
    (void)dlerror();
    address = dlsym(h->generation->loader_handle, name);
    {
        const char *loader_error = dlerror();
        if (loader_error) { set_error(error, cap, loader_error); manager_unlock(m); free(entry); return -1; }
    }
#endif
    entry->id = m->next_symbol++;
    entry->generation = h->generation;
    entry->address = address;
    entry->next = m->symbols;
    m->symbols = entry;
    h->generation->active_pins++;
    *out = entry->id;
    manager_unlock(m);
    return 0;
}

int flat_ffi_symbol_address(FlatFfiLibraryManager *m, FlatFfiSymbolHandle id,
                            void **out, char *error, size_t cap) {
    FlatFfiSymbolEntry *s;
    if (out) *out = NULL;
    if (!m || !id || !out) { set_error(error, cap, "ffi.invalid-argument"); return -1; }
    if (manager_lock(m) != 0) { set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    s = find_symbol(m, id);
    if (!s || !s->generation || !s->address) {
        manager_unlock(m); set_error(error, cap, "ffi.invalid-or-closed-symbol"); return -1;
    }
    *out = s->address;
    manager_unlock(m);
    return 0;
}

int flat_ffi_symbol_pin(FlatFfiLibraryManager *m, FlatFfiSymbolHandle id,
                        FlatFfiSymbolPin **out_pin, void **out_address,
                        char *error, size_t cap) {
    FlatFfiSymbolEntry *s;
    FlatFfiSymbolPin *pin;
    if (out_pin) *out_pin = NULL;
    if (out_address) *out_address = NULL;
    if (!m || !id || !out_pin || !out_address) {
        set_error(error, cap, "ffi.invalid-argument"); return -1;
    }
    pin = (FlatFfiSymbolPin *)calloc(1, sizeof(*pin));
    if (!pin) { set_error(error, cap, "ffi.out-of-memory"); return -1; }
    if (manager_lock(m) != 0) {
        free(pin); set_error(error, cap, "ffi.manager-lock-failed"); return -1;
    }
    s = find_symbol(m, id);
    if (!s || !s->generation || !s->address) {
        manager_unlock(m); free(pin);
        set_error(error, cap, "ffi.invalid-or-closed-symbol"); return -1;
    }
    /* The symbol entry and generation are protected until the extra pin is
       committed, so concurrent symbol_close() cannot unload the library. */
    s->generation->active_pins++;
    pin->manager = m;
    pin->generation = s->generation;
    *out_address = s->address;
    *out_pin = pin;
    manager_unlock(m);
    return 0;
}

void flat_ffi_symbol_unpin(FlatFfiSymbolPin *pin) {
    FlatFfiLibraryManager *m;
    FlatFfiGeneration *g, *to_destroy = NULL;
    if (!pin) return;
    m = pin->manager;
    if (m && manager_lock(m) == 0) {
        g = pin->generation;
        if (g && g->active_pins) g->active_pins--;
        if (g && g->state == FLAT_FFI_GEN_RETIRED &&
            g->public_handles == 0 && g->active_pins == 0) {
            unlink_generation(m, g);
            to_destroy = g;
        }
        manager_unlock(m);
    }
    destroy_generation(to_destroy);
    free(pin);
}

int flat_ffi_symbol_close(FlatFfiLibraryManager *m, FlatFfiSymbolHandle id,
                          char *error, size_t cap) {
    FlatFfiSymbolEntry *s, **p;
    FlatFfiGeneration *g, *to_destroy = NULL;
    if (!m || !id) { set_error(error, cap, "ffi.invalid-symbol"); return -1; }
    if (manager_lock(m) != 0) { set_error(error, cap, "ffi.manager-lock-failed"); return -1; }
    s = find_symbol(m, id);
    if (!s) { manager_unlock(m); set_error(error, cap, "ffi.invalid-or-closed-symbol"); return -1; }
    p = &m->symbols; while (*p && *p != s) p = &(*p)->next;
    if (*p) *p = s->next;
    g = s->generation;
    free(s);
    if (g->active_pins) g->active_pins--;
    if (g->state == FLAT_FFI_GEN_RETIRED && g->public_handles == 0 && g->active_pins == 0) {
        unlink_generation(m, g); to_destroy = g;
    }
    manager_unlock(m);
    destroy_generation(to_destroy);
    return 0;
}

int flat_ffi_library_stats(FlatFfiLibraryManager *m, FlatFfiLibraryStats *out) {
    FlatFfiGeneration *g;
    FlatFfiHandleEntry *h;
    if (!m || !out || manager_lock(m) != 0) return -1;
    memset(out, 0, sizeof(*out));
    for (g = m->generations; g; g = g->next) {
        if (g->state == FLAT_FFI_GEN_OPEN) out->open_generations++;
        else out->retired_generations++;
        out->active_pins += g->active_pins;
    }
    for (h = m->handles; h; h = h->next) if (!h->closed) out->public_handles++;
    manager_unlock(m);
    return 0;
}
