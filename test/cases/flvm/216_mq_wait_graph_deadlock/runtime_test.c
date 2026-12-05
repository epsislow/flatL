#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatVmResult result;
    int rc;
    if (argc != 2) return 2;
    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (flat_fb_load_file(argv[1], &bc) != 0) return 3;
    rc = flat_runtime_run_scheduled(&bc, NULL, &result);
    flat_fb_free(&bc);
    if (rc != 0 || result.exit_code != 0 || result.termination != FLAT_TERM_OK ||
        result.state != FLAT_VM_COMPLETED) {
        fprintf(stderr, "MQ wait-graph runtime failed rc=%d exit=%d term=%d state=%d diagnostic=%s\n",
                rc, result.exit_code, (int)result.termination, (int)result.state, result.diagnostic);
        return 4;
    }
    puts("mq-wait-graph-deadlock-ok");
    return 0;
}
