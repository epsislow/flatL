#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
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
#if defined(__linux__) || defined(__ANDROID__)
#include <link.h>
#include <elf.h>
#endif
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


#if defined(__linux__) || defined(__ANDROID__)
/* ELF dynamic-symbol inspection. All metadata pointers are checked against
   PT_LOAD ranges before dereferencing; malformed tables fail closed. */
typedef struct FlatFfiElfRange { uintptr_t lo, hi; } FlatFfiElfRange;

static int elf_range_contains(const FlatFfiElfRange *ranges, size_t n,
                              uintptr_t p, size_t bytes) {
    size_t i;
    if (bytes > UINTPTR_MAX - p) return 0;
    for (i = 0; i < n; ++i)
        if (p >= ranges[i].lo && p + bytes <= ranges[i].hi) return 1;
    return 0;
}

typedef struct FlatFfiPhdrLookup {
    const char *identity;
    uintptr_t base;
    const ElfW(Phdr) *phdr;
    size_t phnum;
    const ElfW(Dyn) *dynamic;
} FlatFfiPhdrLookup;

static const char *elf_basename(const char *path) {
    const char *p;
    if (!path) return "";
    p = strrchr(path, '/');
    return p ? p + 1 : path;
}

static int elf_find_phdr(struct dl_phdr_info *info, size_t info_size, void *opaque) {
    FlatFfiPhdrLookup *q=(FlatFfiPhdrLookup *)opaque;
    const char *loaded = info->dlpi_name ? info->dlpi_name : "";
    size_t i;
    int match = 0;
    (void)info_size;
    if (!loaded[0]) return 0;
    if (strcmp(loaded, q->identity) == 0) match = 1;
    else if (!strchr(q->identity, '/') &&
             strcmp(elf_basename(loaded), q->identity) == 0) match = 1;
    if (!match) return 0;
    q->base=(uintptr_t)info->dlpi_addr;
    q->phdr=info->dlpi_phdr;
    q->phnum=(size_t)info->dlpi_phnum;
    for (i=0;i<q->phnum;i++) {
        if (q->phdr[i].p_type == PT_DYNAMIC) {
            uintptr_t v=(uintptr_t)q->phdr[i].p_vaddr;
            if (v > UINTPTR_MAX-q->base) return 1;
            q->dynamic=(const ElfW(Dyn) *)(q->base+v);
            break;
        }
    }
    return 1;
}

static int elf_build_ranges(const FlatFfiPhdrLookup *lookup,
                            FlatFfiElfRange *ranges, size_t cap, size_t *out_n) {
    const ElfW(Phdr) *ph=lookup->phdr;
    uintptr_t base=lookup->base;
    size_t i,n=0;
    if (!ph || !lookup->phnum || lookup->phnum>4096) return -1;
    for (i=0;i<lookup->phnum;i++) {
        uintptr_t lo,hi;
        if (ph[i].p_type!=PT_LOAD || !ph[i].p_memsz) continue;
        if ((uintptr_t)ph[i].p_vaddr>UINTPTR_MAX-base) return -1;
        lo=base+(uintptr_t)ph[i].p_vaddr;
        if ((uintptr_t)ph[i].p_memsz>UINTPTR_MAX-lo) return -1;
        hi=lo+(uintptr_t)ph[i].p_memsz;
        if (n>=cap) return -1;
        ranges[n].lo=lo; ranges[n].hi=hi; ++n;
    }
    if (!n) return -1;
    *out_n=n;
    return 0;
}

/* Dynamic pointer tags contain ELF virtual addresses. Depending on the
   loader/ABI they may already be relocated, or may still be relative to the
   object's load bias. Accept either representation, but only when the
   resulting address is inside a validated PT_LOAD range. */
static int elf_resolve_dyn_ptr(uintptr_t raw, uintptr_t base,
                               const FlatFfiElfRange *ranges, size_t nr,
                               size_t minimum, uintptr_t *out) {
    uintptr_t relocated;
    if (elf_range_contains(ranges,nr,raw,minimum)) {
        *out=raw;
        return 0;
    }
    if (raw>UINTPTR_MAX-base) return -1;
    relocated=base+raw;
    if (!elf_range_contains(ranges,nr,relocated,minimum)) return -1;
    *out=relocated;
    return 0;
}

static int elf_symbol_count(const ElfW(Dyn) *dyn, size_t dyn_count,
                            uintptr_t base,
                            const FlatFfiElfRange *ranges, size_t nr,
                            size_t *out_count, const ElfW(Sym) **out_symtab,
                            const char **out_strtab, size_t *out_strsz) {
    uintptr_t symtab_raw=0, strtab_raw=0, hash_raw=0, gh_raw=0;
    uintptr_t symtab_addr=0, strtab_addr=0, hash_addr=0, gh_addr=0;
    const ElfW(Sym) *symtab = NULL;
    const char *strtab = NULL;
    const uint32_t *hash = NULL, *gh = NULL;
    size_t strsz = 0, i, count = 0;
    for (i = 0; i < dyn_count && dyn[i].d_tag != DT_NULL; ++i) {
        uintptr_t ptr = (uintptr_t)dyn[i].d_un.d_ptr;
        if (dyn[i].d_tag == DT_SYMTAB) symtab_raw = ptr;
        else if (dyn[i].d_tag == DT_STRTAB) strtab_raw = ptr;
        else if (dyn[i].d_tag == DT_STRSZ) strsz = (size_t)dyn[i].d_un.d_val;
        else if (dyn[i].d_tag == DT_HASH) hash_raw = ptr;
#ifdef DT_GNU_HASH
        else if (dyn[i].d_tag == DT_GNU_HASH) gh_raw = ptr;
#endif
    }
    if (!strsz ||
        elf_resolve_dyn_ptr(strtab_raw,base,ranges,nr,strsz,&strtab_addr)!=0 ||
        elf_resolve_dyn_ptr(symtab_raw,base,ranges,nr,sizeof(ElfW(Sym)),&symtab_addr)!=0)
        return -1;
    strtab=(const char *)strtab_addr;
    symtab=(const ElfW(Sym) *)symtab_addr;
    if (hash_raw) {
        if (elf_resolve_dyn_ptr(hash_raw,base,ranges,nr,2*sizeof(uint32_t),&hash_addr)!=0)
            return -1;
        hash=(const uint32_t *)hash_addr;
    }
#ifdef DT_GNU_HASH
    if (gh_raw) {
        if (elf_resolve_dyn_ptr(gh_raw,base,ranges,nr,4*sizeof(uint32_t),&gh_addr)!=0)
            return -1;
        gh=(const uint32_t *)gh_addr;
    }
#endif
    if (!symtab || !strtab || !strsz ||
        !elf_range_contains(ranges,nr,(uintptr_t)strtab,strsz)) return -1;
    if (hash) {
        uint32_t nchain;
        if (!elf_range_contains(ranges,nr,(uintptr_t)hash,2*sizeof(uint32_t))) return -1;
        nchain = hash[1];
        if (!nchain || nchain > 1000000u ||
            !elf_range_contains(ranges,nr,(uintptr_t)hash,
                                ((size_t)2 + (size_t)hash[0] + (size_t)nchain)*sizeof(uint32_t))) return -1;
        count = nchain;
    } else if (gh) {
        uint32_t nbuckets, symoffset, bloom_size, max_sym = 0;
        const ElfW(Addr) *bloom;
        const uint32_t *buckets, *chains;
        size_t word = sizeof(ElfW(Addr)), chain_cap=0, b;
        uintptr_t p = (uintptr_t)gh;
        if (!elf_range_contains(ranges,nr,p,4*sizeof(uint32_t))) return -1;
        nbuckets=gh[0]; symoffset=gh[1]; bloom_size=gh[2];
        if (!nbuckets || !bloom_size || nbuckets>1000000u || bloom_size>1000000u ||
            symoffset>1000000u) return -1;
        if (p > UINTPTR_MAX - 4*sizeof(uint32_t)) return -1;
        bloom=(const ElfW(Addr) *)(p+4*sizeof(uint32_t));
        if ((size_t)bloom_size > (UINTPTR_MAX-(uintptr_t)bloom)/word) return -1;
        buckets=(const uint32_t *)((uintptr_t)bloom+(size_t)bloom_size*word);
        if (!elf_range_contains(ranges,nr,(uintptr_t)buckets,(size_t)nbuckets*sizeof(uint32_t))) return -1;
        chains=buckets+nbuckets;
        /* Bound chain walks by the containing readable PT_LOAD extent. */
        for (b=0;b<nr;b++) if ((uintptr_t)chains>=ranges[b].lo && (uintptr_t)chains<ranges[b].hi) {
            chain_cap=(ranges[b].hi-(uintptr_t)chains)/sizeof(uint32_t); break;
        }
        if (b==nr) return -1;
        if (chain_cap>1000000u) chain_cap=1000000u;
        for (b=0;b<nbuckets;b++) {
            uint32_t idx=buckets[b];
            size_t steps=0;
            if (!idx) continue;
            if (idx<symoffset) return -1;
            while (steps<chain_cap && (size_t)(idx-symoffset)<chain_cap) {
                uint32_t c=chains[idx-symoffset];
                if (idx>max_sym) max_sym=idx;
                if (c&1u) break;
                if (idx==UINT32_MAX) return -1;
                ++idx; ++steps;
            }
            if (steps>=chain_cap || (size_t)(idx-symoffset)>=chain_cap) return -1;
        }
        count=max_sym ? (size_t)max_sym+1 : (size_t)symoffset;
        if (!count || count>1000000u) return -1;
    } else return -1;
    if (count > SIZE_MAX/sizeof(ElfW(Sym)) ||
        !elf_range_contains(ranges,nr,(uintptr_t)symtab,count*sizeof(ElfW(Sym)))) return -1;
    *out_count=count; *out_symtab=symtab; *out_strtab=strtab; *out_strsz=strsz;
    return 0;
}

static int export_name_cmp(const void *a,const void *b) {
    const FlatFfiExportInfo *x=(const FlatFfiExportInfo *)a;
    const FlatFfiExportInfo *y=(const FlatFfiExportInfo *)b;
    return strcmp(x->name,y->name);
}
#endif

void flat_ffi_library_exports_free(FlatFfiExportInfo *exports, size_t count) {
    size_t i;
    if (!exports) return;
    for (i=0;i<count;i++) free(exports[i].name);
    free(exports);
}

int flat_ffi_library_exports(FlatFfiLibraryManager *m, FlatFfiLibraryHandle id,
                             FlatFfiExportInfo **out, size_t *out_count,
                             char *error, size_t cap) {
    if (out) *out=NULL;
    if (out_count) *out_count=0;
    if (!m || !id || !out || !out_count) {
        set_error(error,cap,"ffi.exports.invalid-argument"); return -1;
    }
#if !defined(__linux__) && !defined(__ANDROID__)
    set_error(error,cap,"ffi.exports.unsupported-platform"); return -1;
#else
    {
        FlatFfiLibraryPin *pin=NULL;
        FlatFfiPhdrLookup lookup;
        FlatFfiExportInfo *items=NULL;
        size_t item_n=0,item_cap=0,i,nranges=0,dyn_count=0,sym_count=0,strsz=0;
        FlatFfiElfRange ranges[32];
        const ElfW(Dyn) *dyn;
        const ElfW(Sym) *symtab=NULL;
        const char *strtab=NULL;
        int result=-1;
        if (flat_ffi_library_pin(m,id,&pin,error,cap)!=0) return -1;
        memset(&lookup,0,sizeof lookup);
        lookup.identity=pin->generation->identity;
        (void)dl_iterate_phdr(elf_find_phdr,&lookup);
        if (!lookup.phdr || !lookup.dynamic) {
            set_error(error,cap,"ffi.exports.elf-program-headers-unavailable"); goto done;
        }
        if (elf_build_ranges(&lookup,ranges,32,&nranges)!=0) {
            set_error(error,cap,"ffi.exports.invalid-elf-program-headers"); goto done;
        }
        dyn=lookup.dynamic;
        for (i=0;i<nranges;i++) if ((uintptr_t)dyn>=ranges[i].lo && (uintptr_t)dyn<ranges[i].hi) {
            dyn_count=(ranges[i].hi-(uintptr_t)dyn)/sizeof(*dyn); break;
        }
        if (i==nranges || !dyn_count || dyn_count>65536) {
            set_error(error,cap,"ffi.exports.invalid-dynamic-table"); goto done;
        }
        if (elf_symbol_count(dyn,dyn_count,lookup.base,ranges,nranges,&sym_count,&symtab,&strtab,&strsz)!=0) {
            set_error(error,cap,"ffi.exports.invalid-symbol-tables"); goto done;
        }
        items=(FlatFfiExportInfo *)calloc(sym_count,sizeof(*items));
        if (!items) { set_error(error,cap,"ffi.out-of-memory"); goto done; }
        for (i=0;i<sym_count;i++) {
            const ElfW(Sym) *sym=&symtab[i];
            unsigned bind=((unsigned)sym->st_info >> 4), type=((unsigned)sym->st_info & 0x0fu);
            unsigned vis=((unsigned)sym->st_other & 0x03u);
            const char *name;
            size_t remain;
            if (sym->st_shndx==SHN_UNDEF ||
                (bind!=STB_GLOBAL && bind!=STB_WEAK
#ifdef STB_GNU_UNIQUE
                 && bind!=STB_GNU_UNIQUE
#endif
                ) || (vis!=STV_DEFAULT && vis!=STV_PROTECTED)) continue;
            if (sym->st_name>=strsz) continue;
            name=strtab+sym->st_name; remain=strsz-sym->st_name;
            if (!remain || !memchr(name,0,remain) || !name[0]) continue;
            if (type!=STT_FUNC && type!=STT_OBJECT && type!=STT_NOTYPE
#ifdef STT_GNU_IFUNC
                && type!=STT_GNU_IFUNC
#endif
               ) continue;
            if (item_n==item_cap) {
                size_t nc=item_cap?item_cap*2:64;
                FlatFfiExportInfo *ni;
                if (nc>sym_count) nc=sym_count;
                ni=(FlatFfiExportInfo *)realloc(items,nc*sizeof(*items));
                if (!ni) { set_error(error,cap,"ffi.out-of-memory"); goto done; }
                items=ni; item_cap=nc;
            }
            memset(&items[item_n],0,sizeof(items[item_n]));
            items[item_n].name=strdup(name);
            if (!items[item_n].name) { set_error(error,cap,"ffi.out-of-memory"); goto done; }
            snprintf(items[item_n].kind,sizeof(items[item_n].kind),"%s",
                     (type==STT_FUNC
#ifdef STT_GNU_IFUNC
                      || type==STT_GNU_IFUNC
#endif
                     )?"function":type==STT_OBJECT?"object":"unknown");
            if (sym->st_shndx==SHN_ABS) {
                items[item_n].address=(uintptr_t)sym->st_value;
            } else {
                if ((uintptr_t)sym->st_value>UINTPTR_MAX-lookup.base) {
                    free(items[item_n].name); items[item_n].name=NULL; continue;
                }
                items[item_n].address=lookup.base+(uintptr_t)sym->st_value;
            }
            items[item_n].size=(uint64_t)sym->st_size;
            ++item_n;
        }
        qsort(items,item_n,sizeof(*items),export_name_cmp);
        *out=items; *out_count=item_n; items=NULL; result=0;
done:
        flat_ffi_library_exports_free(items,item_n);
        flat_ffi_library_unpin(pin);
        return result;
    }
#endif
}
