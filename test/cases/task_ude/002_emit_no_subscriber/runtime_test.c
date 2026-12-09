#include "fb_format.h"
#include "flat_runtime.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatVmResult result;
    int rc;

    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    rc = flat_runtime_run_scheduled(&bc, NULL, &result);
    if (result.termination != FLAT_TERM_PANIC ||
        strstr(result.diagnostic, "task.emit.no-subscriber") == NULL) {
        fprintf(stderr, "no-subscriber emit was not rejected: run=%d term=%d diag=%s\n",
                rc, (int)result.termination, result.diagnostic);
        flat_fb_free(&bc);
        return 3;
    }
    flat_fb_free(&bc);
    puts("task-ude-no-subscriber-ok");
    return 0;
}