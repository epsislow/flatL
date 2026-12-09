#include "fb_format.h"
#include "flat_runtime.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef EXPECT_STDOUT
#define EXPECT_STDOUT ""
#endif
#ifndef HARNESS_OK_TAG
#define HARNESS_OK_TAG "task-ude-ok"
#endif

static FILE *capture_begin(int *saved) {
    FILE *f = tmpfile();
    if (!f) return NULL;
    fflush(stdout);
    *saved = dup(STDOUT_FILENO);
    if (*saved < 0 || dup2(fileno(f), STDOUT_FILENO) < 0) {
        if (*saved >= 0) close(*saved);
        fclose(f);
        return NULL;
    }
    return f;
}

static int capture_end(FILE *f, int saved, char *out, size_t cap) {
    long n;
    int rc = 0;
    fflush(stdout);
    if (dup2(saved, STDOUT_FILENO) < 0) rc = -1;
    close(saved);
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || (size_t)n >= cap ||
        fseek(f, 0, SEEK_SET) != 0 || fread(out, 1, (size_t)n, f) != (size_t)n)
        rc = -1;
    else
        out[n] = '\0';
    fclose(f);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatVmResult result;
    FILE *capture = NULL;
    int saved = -1;
    char output[512];
    int rc = 0;

    memset(&bc, 0, sizeof bc);
    memset(&result, 0, sizeof result);
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    capture = capture_begin(&saved);
    if (!capture) {
        flat_fb_free(&bc);
        return 3;
    }
    rc = flat_runtime_run_scheduled(&bc, NULL, &result);
    if (capture_end(capture, saved, output, sizeof output) != 0) rc = -1;
    if (rc != 0 || result.exit_code != 0 || result.termination != FLAT_TERM_OK ||
        result.state != FLAT_VM_COMPLETED || strcmp(output, EXPECT_STDOUT) != 0) {
        fprintf(stderr,
                "task_ude harness_ok failed run=%d exit=%d term=%d state=%d expect=[%s] got=[%s] diag=%s\n",
                rc, result.exit_code, (int)result.termination, (int)result.state, EXPECT_STDOUT,
                output, result.diagnostic);
        flat_fb_free(&bc);
        return 4;
    }
    flat_fb_free(&bc);
    puts(HARNESS_OK_TAG);
    return 0;
}