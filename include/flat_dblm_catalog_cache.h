#ifndef FLAT_DBLM_CATALOG_CACHE_H
#define FLAT_DBLM_CATALOG_CACHE_H

#include "flat_dblm_runtime.h"
#include <stddef.h>
#include <stdint.h>

typedef struct FlatDblmCatalogCacheVersion FlatDblmCatalogCacheVersion;
typedef int (*FlatDblmCatalogCacheLoader)(void *context,
                                          FlatDblmIndexDef **out_defs,
                                          size_t *out_count);

/* The loader runs without the registry mutex held and transfers ownership of
 * its malloc-allocated definition array on success. */
int flat_dblm_catalog_cache_acquire(const char *identity,
                                    uint64_t epoch, uint64_t generation,
                                    FlatDblmCatalogCacheLoader loader,
                                    void *context,
                                    FlatDblmCatalogCacheVersion **out_version);
/* Registry hit only; does not run the loader. Returns ENOENT on miss. */
int flat_dblm_catalog_cache_try_acquire(const char *identity,
                                        uint64_t epoch, uint64_t generation,
                                        FlatDblmCatalogCacheVersion **out_version);
void flat_dblm_catalog_cache_release(FlatDblmCatalogCacheVersion *version);
const FlatDblmIndexDef *flat_dblm_catalog_cache_defs(
    const FlatDblmCatalogCacheVersion *version, size_t *out_count);

/* Called only after the owning LMDB environment has no active transactions.
 * Returns EBUSY if a lease unexpectedly remains. */
int flat_dblm_catalog_cache_clear(const char *identity);
size_t flat_dblm_catalog_cache_count(const char *identity);

/* Opt-in diagnostics (FLAT_DBLM_PERF_DIAG=1). Snapshot is zeroed after read. */
void flat_dblm_catalog_cache_diag_take(uint64_t *registry_hit_ns,
                                       uint64_t *registry_miss_ns,
                                       uint64_t *hits,
                                       uint64_t *misses);

#endif
