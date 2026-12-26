#ifndef FLAT_UIBASH_EVENT_H
#define FLAT_UIBASH_EVENT_H

#include <stdint.h>

#include "flat_runtime.h"
#include "flat_value.h"

struct FlatFileTable;
struct FlatUibashCore;

#ifdef __cplusplus
extern "C" {
#endif

#define FLAT_UIBASH_EVENT_SOURCE_KIND "uibash"
#define FLAT_UIBASH_EVENT_INPUT_READY "input"

/* Publish one coalesced UDE input-ready edge for a session. The caller must
 * have fed decoded keys into the Core before calling. Returns 1 when the UDE
 * broker accepted the event, 0 when no notification was needed or no listener
 * exists, and -1 on invalid state/publication failure.
 */
int flat_uibash_event_publish_input_ready(FlatRuntime *runtime,
                                          struct FlatUibashCore *core,
                                          uint32_t term_id,
                                          FlatCollectionPool *source_coll,
                                          FlatStringPool *source_pool,
                                          struct FlatFileTable *source_files);

/* Consumer-side acknowledgement. Call under the runtime scheduler mutex after
 * draining available keys. Returns 1 to keep draining, 0 when empty and the
 * edge is cleared, or -1 if the notification state is invalid.
 */
int flat_uibash_event_input_consumer_finish(FlatRuntime *runtime,
                                            struct FlatUibashCore *core,
                                            uint32_t term_id);

#ifdef __cplusplus
}
#endif

#endif /* FLAT_UIBASH_EVENT_H */
