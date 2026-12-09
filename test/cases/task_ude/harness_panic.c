#include "fb_format.h"
#include "flat_runtime.h"

#include <stdio.h>
#include <string.h>

#ifndef EXPECT_PANIC
#define EXPECT_PANIC "task."
#endif
#ifndef HARNESS_PANIC_TAG
#define HARNESS_PANIC_TAG "task-ude-panic-ok"
#endif

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatVmResult result;
    int rc;

    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    rc = flat_runtime_run_scheduled(&bc, NULL, &result);
    if (result.termination != FLAT_TERM_PANIC ||
        strstr(result.diagnostic, EXPECT_PANIC) == NULL) {
        fprintf(stderr, "task_ude harness_panic failed: run=%d term=%d expect=[%s] diag=%s\n",
                rc, (int)result.termination, EXPECT_PANIC, result.diagnostic);
        flat_fb_free(&bc);
        return 3;
    }
    flat_fb_free(&bc);
    puts(HARNESS_PANIC_TAG);
    return 0;
}