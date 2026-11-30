#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_runtime_virtual_udp.h"
#include "flat_task.h"
#include "flat_virtual_net.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatVirtualNet *network = NULL;
    FlatTaskId root_id = 0;
    uint64_t turns = 0;
    FlatTaskState state;
    int rc = 1;
    unsigned attempts;

    memset(&bc, 0, sizeof bc);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    network = flat_virtual_net_create(NULL);
    if (!runtime || !network) { rc = 3; goto done; }
    if (flat_runtime_virtual_udp_attach(runtime, network) != 0) { rc = 4; goto done; }
    if (flat_runtime_task_create(runtime, &bc, NULL, &root_id) != 0 ||
        flat_runtime_task_start(runtime, root_id) != 0) { rc = 5; goto done; }

    /* Drive the same cooperative scheduler used by the host runtime. */
    for (attempts = 0; attempts < 1000u; ++attempts) {
        if (flat_runtime_schedule(runtime, 64, 0, &turns) != 0) { rc = 6; goto done; }
        state = flat_runtime_task_state(runtime, root_id);
        if (state == FLAT_TASK_COMPLETED) { rc = 0; break; }
        if (state == FLAT_TASK_FAILED || state == FLAT_TASK_CANCELLED) { rc = 7; goto done; }
    }
    if (rc != 0) { fprintf(stderr, "virtual UDP FlatL program did not complete\n"); rc = 8; goto done; }
    if (flat_runtime_task_destroy(runtime, root_id) != 0) { rc = 9; goto done; }
    root_id = 0;
    if (flat_runtime_destroy(runtime) != 0) { rc = 10; runtime = NULL; goto done; }
    runtime = NULL;
    if (flat_virtual_net_destroy(network) != FLAT_VIRTUAL_NET_OK) { rc = 11; network = NULL; goto done; }
    network = NULL;
    rc = 0;

done:
    if (runtime) {
        if (root_id) (void)flat_runtime_task_destroy(runtime, root_id);
        if (flat_runtime_destroy(runtime) != 0 && rc == 0) rc = 12;
    }
    if (network) (void)flat_virtual_net_destroy(network);
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "virtual UDP FlatL end-to-end failed: %d\n", rc); return rc; }
    puts("virtual-udp-flatl-e2e-ok");
    return 0;
}
