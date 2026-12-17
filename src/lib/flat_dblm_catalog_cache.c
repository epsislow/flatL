#include "flat_dblm_catalog_cache.h"
#include "flat_sync.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef ENOENT
#define ENOENT 2
#endif
#if !defined(_WIN32)
#include <time.h>
#endif

static int catalog_cache_diag_enabled(void) {
    const char *value = getenv("FLAT_DBLM_PERF_DIAG");
    return value && strcmp(value, "1") == 0;
}

static uint64_t catalog_cache_now_ns(void) {
#if defined(_WIN32)
    return 0;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
#endif
}

static FlatMutex g_catalog_cache_mutex = FLAT_MUTEX_INITIALIZER;
static FlatDblmCatalogCacheVersion *g_catalog_cache_versions;

static uint64_t g_diag_registry_hit_ns;
static uint64_t g_diag_registry_miss_ns;
static uint64_t g_diag_hits;
static uint64_t g_diag_misses;

void flat_dblm_catalog_cache_diag_take(uint64_t *registry_hit_ns,
                                       uint64_t *registry_miss_ns,
                                       uint64_t *hits,
                                       uint64_t *misses) {
    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    if (registry_hit_ns) *registry_hit_ns = g_diag_registry_hit_ns;
    if (registry_miss_ns) *registry_miss_ns = g_diag_registry_miss_ns;
    if (hits) *hits = g_diag_hits;
    if (misses) *misses = g_diag_misses;
    g_diag_registry_hit_ns = 0;
    g_diag_registry_miss_ns = 0;
    g_diag_hits = 0;
    g_diag_misses = 0;
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);
}

struct FlatDblmCatalogCacheVersion {
    char *identity;
    uint64_t epoch;
    uint64_t generation;
    unsigned refs;
    int retired;
    size_t count;
    FlatDblmIndexDef *defs;
    struct FlatDblmCatalogCacheVersion *next;
};

static int version_is_newer(uint64_t a_epoch, uint64_t a_generation,
                            uint64_t b_epoch, uint64_t b_generation) {
    return a_epoch > b_epoch || (a_epoch == b_epoch && a_generation > b_generation);
}

static void version_free(FlatDblmCatalogCacheVersion *version) {
    if (!version) return;
    free(version->identity);
    free(version->defs);
    free(version);
}

static FlatDblmCatalogCacheVersion *version_find_locked(const char *identity,
                                                         uint64_t epoch,
                                                         uint64_t generation) {
    FlatDblmCatalogCacheVersion *v;
    for (v = g_catalog_cache_versions; v; v = v->next)
        if (v->epoch == epoch && v->generation == generation &&
            strcmp(v->identity, identity) == 0) return v;
    return NULL;
}

int flat_dblm_catalog_cache_acquire(const char *identity,
                                    uint64_t epoch, uint64_t generation,
                                    FlatDblmCatalogCacheLoader loader,
                                    void *context,
                                    FlatDblmCatalogCacheVersion **out_version) {
    FlatDblmCatalogCacheVersion *version, *fresh, *dead = NULL, **link;
    FlatDblmIndexDef *defs = NULL;
    size_t count = 0;
    int rc;
    if (!identity || !identity[0] || !loader || !out_version || epoch == 0)
        return EINVAL;
    *out_version = NULL;

    {
        uint64_t started = catalog_cache_diag_enabled() ? catalog_cache_now_ns() : 0;
        (void)flat_mutex_lock(&g_catalog_cache_mutex);
        version = version_find_locked(identity, epoch, generation);
        if (version) {
            version->refs++;
            (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            if (catalog_cache_diag_enabled()) {
                uint64_t ended = catalog_cache_now_ns();
                (void)flat_mutex_lock(&g_catalog_cache_mutex);
                g_diag_hits++;
                if (ended >= started) g_diag_registry_hit_ns += ended - started;
                (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            }
            *out_version = version;
            return 0;
        }
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    }

    if (catalog_cache_diag_enabled()) {
        (void)flat_mutex_lock(&g_catalog_cache_mutex);
        g_diag_misses++;
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    }

    /* Catalog cursor scan and decode deliberately happen outside the mutex. */
    rc = loader(context, &defs, &count);
    if (rc != 0) { free(defs); return rc; }
    if (count > FLAT_DBLM_MAX_INDEXES || (count && !defs)) { free(defs); return EINVAL; }
    fresh = (FlatDblmCatalogCacheVersion *)calloc(1, sizeof(*fresh));
    if (!fresh) { free(defs); return ENOMEM; }
    fresh->identity = (char *)malloc(strlen(identity) + 1);
    if (!fresh->identity) { free(defs); free(fresh); return ENOMEM; }
    strcpy(fresh->identity, identity);
    fresh->epoch = epoch;
    fresh->generation = generation;
    fresh->refs = 1;
    fresh->count = count;
    fresh->defs = defs;

    {
        uint64_t started = catalog_cache_diag_enabled() ? catalog_cache_now_ns() : 0;
        (void)flat_mutex_lock(&g_catalog_cache_mutex);
        version = version_find_locked(identity, epoch, generation);
        if (version) {
            version->refs++;
            (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            if (catalog_cache_diag_enabled()) {
                uint64_t ended = catalog_cache_now_ns();
                (void)flat_mutex_lock(&g_catalog_cache_mutex);
                g_diag_hits++;
                if (ended >= started) g_diag_registry_hit_ns += ended - started;
                (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            }
            version_free(fresh);
            *out_version = version;
            return 0;
        }

    /* Retire only versions older than the snapshot being published. A late
     * old-snapshot loader must never evict a newer generation. */
    for (link = &g_catalog_cache_versions; *link;) {
        FlatDblmCatalogCacheVersion *cur = *link;
        if (strcmp(cur->identity, identity) == 0 &&
            version_is_newer(epoch, generation, cur->epoch, cur->generation)) {
            cur->retired = 1;
            if (cur->refs == 0) {
                *link = cur->next;
                cur->next = dead;
                dead = cur;
                continue;
            }
        }
        link = &(*link)->next;
    }
    /* If a newer version is already present, this late old snapshot is
     * immediately historical and is reclaimed when its final lease ends. */
    {
        FlatDblmCatalogCacheVersion *cur;
        for (cur = g_catalog_cache_versions; cur; cur = cur->next) {
            if (strcmp(cur->identity, identity) == 0 &&
                version_is_newer(cur->epoch, cur->generation, epoch, generation)) {
                fresh->retired = 1;
                break;
            }
        }
    }
    fresh->next = g_catalog_cache_versions;
    g_catalog_cache_versions = fresh;
        if (catalog_cache_diag_enabled()) {
            uint64_t ended = catalog_cache_now_ns();
            if (ended >= started) g_diag_registry_miss_ns += ended - started;
        }
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    }
    while (dead) { FlatDblmCatalogCacheVersion *next = dead->next; version_free(dead); dead = next; }
    *out_version = fresh;
    return 0;
}

int flat_dblm_catalog_cache_try_acquire(const char *identity,
                                        uint64_t epoch, uint64_t generation,
                                        FlatDblmCatalogCacheVersion **out_version) {
    FlatDblmCatalogCacheVersion *version;
    if (!identity || !identity[0] || !out_version || epoch == 0) return EINVAL;
    *out_version = NULL;
    {
        uint64_t started = catalog_cache_diag_enabled() ? catalog_cache_now_ns() : 0;
        (void)flat_mutex_lock(&g_catalog_cache_mutex);
        version = version_find_locked(identity, epoch, generation);
        if (version) {
            version->refs++;
            (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            if (catalog_cache_diag_enabled()) {
                uint64_t ended = catalog_cache_now_ns();
                (void)flat_mutex_lock(&g_catalog_cache_mutex);
                g_diag_hits++;
                if (ended >= started) g_diag_registry_hit_ns += ended - started;
                (void)flat_mutex_unlock(&g_catalog_cache_mutex);
            }
            *out_version = version;
            return 0;
        }
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    }
    return ENOENT;
}

void flat_dblm_catalog_cache_release(FlatDblmCatalogCacheVersion *version) {
    FlatDblmCatalogCacheVersion **link, *dead = NULL;
    if (!version) return;
    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    if (version->refs) version->refs--;
    if (version->refs == 0 && version->retired) {
        for (link = &g_catalog_cache_versions; *link && *link != version; link = &(*link)->next) {}
        if (*link == version) { *link = version->next; dead = version; }
    }
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    version_free(dead);
}

const FlatDblmIndexDef *flat_dblm_catalog_cache_defs(
    const FlatDblmCatalogCacheVersion *version, size_t *out_count) {
    if (out_count) *out_count = version ? version->count : 0;
    return version ? version->defs : NULL;
}

int flat_dblm_catalog_cache_clear(const char *identity) {
    FlatDblmCatalogCacheVersion **link, *dead = NULL;
    if (!identity || !identity[0]) return EINVAL;
    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    /* Check first, then mutate: an EBUSY result must leave the registry intact. */
    {
        FlatDblmCatalogCacheVersion *cur;
        for (cur = g_catalog_cache_versions; cur; cur = cur->next) {
            if (strcmp(cur->identity, identity) == 0 && cur->refs != 0) {
                (void)flat_mutex_unlock(&g_catalog_cache_mutex);
                return EBUSY;
            }
        }
    }
    for (link = &g_catalog_cache_versions; *link;) {
        FlatDblmCatalogCacheVersion *cur = *link;
        if (strcmp(cur->identity, identity) == 0) {
            *link = cur->next;
            cur->next = dead;
            dead = cur;
            continue;
        }
        link = &(*link)->next;
    }
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    while (dead) { FlatDblmCatalogCacheVersion *next = dead->next; version_free(dead); dead = next; }
    return 0;
}

size_t flat_dblm_catalog_cache_count(const char *identity) {
    FlatDblmCatalogCacheVersion *v;
    size_t count = 0;
    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    for (v = g_catalog_cache_versions; v; v = v->next)
        if (!identity || strcmp(v->identity, identity) == 0) count++;
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    return count;
}
