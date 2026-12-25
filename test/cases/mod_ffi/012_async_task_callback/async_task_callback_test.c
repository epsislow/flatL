#include "fb_format.h"
#include "flat_runtime.h"
#include "flat_task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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
        fseek(f, 0, SEEK_SET) != 0 || fread(out, 1, (size_t)n, f) != (size_t)n) rc = -1;
    else out[n] = '\0';
    fclose(f);
    return rc;
}

int main(int argc, char **argv) {
    FlatBytecode bc;
    FlatRuntime *runtime = NULL;
    FlatTaskId root_id = 0;
    uint64_t turns = 0;
    FILE *capture = NULL;
    int saved = -1;
    int rc = 0;
    char output[512];
    memset(&bc, 0, sizeof(bc));
    if (argc != 2 || flat_fb_load_file(argv[1], &bc) != 0) return 2;
    runtime = flat_runtime_create(NULL);
    if (!runtime || flat_runtime_task_create(runtime, &bc, NULL, &root_id) != 0 ||
        flat_runtime_task_start(runtime, root_id) != 0) { rc = 3; goto done; }
    capture = capture_begin(&saved);
    if (!capture) { rc = 4; goto done; }
    if (flat_runtime_schedule(runtime, 128, 0, &turns) != 0 || turns == 0 ||
        flat_runtime_task_state(runtime, root_id) != FLAT_TASK_COMPLETED) rc = 5;
    if (capture_end(capture, saved, output, sizeof(output)) != 0) rc = 6;
    capture = NULL; saved = -1;
    if (!rc && strcmp(output, "37\n2.5\n") != 0) {
        fprintf(stderr, "unexpected async FFI callback output: %s", output);
        rc = 7;
    }
done:
    if (capture) (void)capture_end(capture, saved, output, sizeof(output));
    if (runtime) {
        if (root_id) (void)flat_runtime_task_destroy(runtime, root_id);
        if (flat_runtime_destroy(runtime) != 0 && !rc) rc = 8;
    }
    flat_fb_free(&bc);
    if (rc) { fprintf(stderr, "FFI async task callback failed: %d\n", rc); return rc; }
    puts("ffi-async-task-callback-ok");
    return 0;
}
