#include "flat_dblm_catalog_cache.h"
#include "flat_sync.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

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

static FlatMutex g_catalog_cache_mutex = FLAT_MUTEX_INITIALIZER;
static FlatDblmCatalogCacheVersion *g_catalog_cache_versions;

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

    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    version = version_find_locked(identity, epoch, generation);
    if (version) {
        version->refs++;
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
        *out_version = version;
        return 0;
    }
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);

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

    (void)flat_mutex_lock(&g_catalog_cache_mutex);
    version = version_find_locked(identity, epoch, generation);
    if (version) {
        version->refs++;
        (void)flat_mutex_unlock(&g_catalog_cache_mutex);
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
    (void)flat_mutex_unlock(&g_catalog_cache_mutex);
    while (dead) { FlatDblmCatalogCacheVersion *next = dead->next; version_free(dead); dead = next; }
    *out_version = fresh;
    return 0;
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
