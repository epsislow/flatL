#include "flat_dblm_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static int open_format(FlatDblmRuntime *rt, const char *path, unsigned format,
                       uint32_t *id, char *err, size_t errsz, int *lmdb) {
    flat_dblm_runtime_init(rt);
    return flat_dblm_open_ex_cache_format(rt, path, 0, 1000, 1024 * 1024,
        0, 0, 0, 0, 1, format, id, err, errsz, lmdb);
}

static int close_format(FlatDblmRuntime *rt, uint32_t id) {
    char err[128] = {0}; int lmdb = 0;
    if (flat_dblm_close(rt, id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "close failed: %s (%d)\n", err, lmdb); return -1;
    }
    flat_dblm_runtime_destroy(rt);
    return 0;
}

static int expect_mismatch(const char *path, unsigned format) {
    FlatDblmRuntime rt; uint32_t id = 0; char err[128] = {0}; int lmdb = 0;
    int rc = open_format(&rt, path, format, &id, err, sizeof err, &lmdb);
    if (rc == 0) {
        (void)close_format(&rt, id);
        fprintf(stderr, "expected format mismatch for format %u\n", format);
        return -1;
    }
    if (strcmp(err, "dblm.open.json_format_mismatch") != 0) {
        fprintf(stderr, "unexpected mismatch error: %s (%d)\n", err, lmdb);
        return -1;
    }
    flat_dblm_runtime_destroy(&rt);
    return 0;
}

static int expect_cross_process_mismatch(const char *path, unsigned format) {
    pid_t pid = fork(); int status = 0;
    if (pid < 0) { perror("fork"); return -1; }
    if (pid == 0) _exit(expect_mismatch(path, format) == 0 ? 0 : 1);
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "cross-process format mismatch check failed\n"); return -1;
    }
    return 0;
}

int main(void) {
    const char *tmpdir = getenv("TMPDIR");
    char root[512];
    char path1[768], path2[768], err[128] = {0};
    int n;
    FlatDblmRuntime rt; uint32_t id = 0; int lmdb = 0;
    if (!tmpdir || !tmpdir[0]) tmpdir = "/tmp";
    n = snprintf(root, sizeof root, "%s/flat-dblm-json-format-XXXXXX", tmpdir);
    if (n < 0 || (size_t)n >= sizeof root) {
        fprintf(stderr, "TMPDIR path is too long\n"); return 1;
    }
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    n = snprintf(path1, sizeof path1, "%s/format1", root);
    if (n < 0 || (size_t)n >= sizeof path1) {
        fprintf(stderr, "format1 path is too long\n"); return 1;
    }
    n = snprintf(path2, sizeof path2, "%s/format2", root);
    if (n < 0 || (size_t)n >= sizeof path2) {
        fprintf(stderr, "format2 path is too long\n"); return 1;
    }

    /* A new environment may select format 1; it remains fixed after close. */
    if (open_format(&rt, path1, 1, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "open format1 failed: %s (%d)\n", err, lmdb); return 1;
    }
    if (expect_mismatch(path1, 0) != 0) return 1; /* live same-process handle */
    if (close_format(&rt, id) != 0 || expect_mismatch(path1, 0) != 0 ||
        expect_cross_process_mismatch(path1, 0) != 0) return 1;
    if (open_format(&rt, path1, 1, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "reopen format1 failed: %s (%d)\n", err, lmdb); return 1;
    }
    if (close_format(&rt, id) != 0) return 1;

    /* Format 2 is reserved but may be selected and persisted independently. */
    if (open_format(&rt, path2, 2, &id, err, sizeof err, &lmdb) != 0) {
        fprintf(stderr, "open format2 failed: %s (%d)\n", err, lmdb); return 1;
    }
    if (close_format(&rt, id) != 0 || expect_mismatch(path2, 1) != 0 ||
        expect_cross_process_mismatch(path2, 1) != 0) return 1;

    printf("dblm-json-format-config-ok\n");
    return 0;
}
