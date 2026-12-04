#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_mq_runtime.h"
#include "flat_runtime_event.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv) {
    FlatBytecode bc; FlatRuntime *runtime = NULL; FlatMqId queue_id = 0;
    FlatEventSubscriptionId first = 0, second = 0; FlatEventSubscriptionOptions options; int rc = 1;
    if (argc != 2) return 2;
    memset(&bc, 0, sizeof bc); memset(&options, 0, sizeof options);
    options.mode = FLAT_EVENT_DISPATCH_PARALLEL; options.max_active = 4;
    options.queue_capacity = 256; options.overflow = FLAT_EVENT_OVERFLOW_WAIT;
    if (flat_fb_load_file(argv[1], &bc) != 0) return 3;
    runtime = flat_runtime_create(NULL); if (!runtime) goto done;
    if (flat_runtime_mq_create(runtime, 4, &queue_id) != 0) goto done;
    if (flat_runtime_event_subscribe_handler_config(runtime, queue_id, "mq", "message", &bc,
        "#onMessage", NULL, 0, NULL, NULL, NULL, &options, &first) != 0 || !first) goto done;
    if (flat_runtime_event_subscribe_handler_config(runtime, queue_id, "mq", "message", &bc,
        "#onMessage", NULL, 0, NULL, NULL, NULL, &options, &second) == 0 || second) goto done;
    if (flat_runtime_event_unsubscribe(runtime, first) != 0) goto done;
    if (flat_runtime_mq_close(runtime, queue_id) != 0) goto done;
    queue_id = 0; rc = 0;
done:
    if (runtime && first) (void)flat_runtime_event_unsubscribe(runtime, first);
    if (runtime && queue_id) (void)flat_runtime_mq_close(runtime, queue_id);
    if (runtime) (void)flat_runtime_destroy(runtime);
    flat_fb_free(&bc);
    if (rc) fprintf(stderr, "MQ spawnFor subscription registration test failed\n");
    return rc;
}
