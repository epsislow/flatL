#include "flat_dblm_runtime.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TASK_ID 211u

static int putb(int fd, char c) {
    ssize_t n;
    do { n = write(fd, &c, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}
static int getb(int fd, char *c) {
    ssize_t n;
    do { n = read(fd, c, 1); } while (n < 0 && errno == EINTR);
    return n == 1 ? 0 : -1;
}
static int open_db(FlatDblmRuntime *rt, const char *path, uint32_t *id,
                   char *err, size_t errsz, int *lmdb) {
    flat_dblm_runtime_init(rt);
    return flat_dblm_open_ex(rt, path, 0, 1000, 1024 * 1024, 0, 0,
                             1, 0, id, err, errsz, lmdb);
}
static int child_reset(const char *path, int ready_fd, int go_fd, int result_fd) {
    FlatDblmRuntime rt;
    uint32_t id = 0;
    char err[256] = {0}, c = 0;
    int lmdb = 0, rc = 1;
    if (open_db(&rt, path, &id, err, sizeof(err), &lmdb) != 0) goto done;
    if (putb(ready_fd, 'R') != 0) goto done;
    if (getb(go_fd, &c) != 0 || c != 'G') goto done;
    rc = flat_dblm_reset(&rt, id, err, sizeof(err), &lmdb) == 0 ? 0 : 1;
    if (rc) fprintf(stderr, "child reset failed: %s lmdb=%d\n", err, lmdb);
done:
    if (id) (void)flat_dblm_close(&rt, id, err, sizeof(err), &lmdb);
    flat_dblm_runtime_destroy(&rt);
    (void)putb(result_fd, rc ? 'E' : 'O');
    return rc;
}
int main(void) {
    char path[] = "/tmp/flatl-dblm-simultaneous-reset-XXXXXX";
    char err[256] = {0}, c = 0;
    int ready[2], go[2], result[2], lmdb = 0, status = 0;
    pid_t p1 = -1, p2 = -1;
    int s1 = 0, s2 = 0;
    FlatDblmRuntime rt;
    uint32_t id = 0;
    uint64_t count = 0;

    if (!mkdtemp(path)) { perror("mkdtemp"); return 1; }
    if (pipe(ready) || pipe(go) || pipe(result)) { perror("pipe"); return 1; }

    /* Seed a visible record so the final empty-state assertion proves reset. */
    if (open_db(&rt, path, &id, err, sizeof(err), &lmdb) != 0 ||
        flat_dblm_set(&rt, id, TASK_ID, "seed", 4, "{\"v\":1}", 7,
                      err, sizeof(err), &lmdb) != 0) {
        fprintf(stderr, "seed failed: %s lmdb=%d\n", err, lmdb);
        return 1;
    }
    if (flat_dblm_close(&rt, id, err, sizeof(err), &lmdb) != 0) return 1;
    flat_dblm_runtime_destroy(&rt);
    id = 0;

    p1 = fork();
    if (p1 == 0) {
        close(ready[0]); close(go[1]); close(result[0]);
        _exit(child_reset(path, ready[1], go[0], result[1]));
    }
    if (p1 < 0) { perror("fork p1"); return 1; }
    p2 = fork();
    if (p2 == 0) {
        close(ready[0]); close(go[1]); close(result[0]);
        _exit(child_reset(path, ready[1], go[0], result[1]));
    }
    if (p2 < 0) { perror("fork p2"); return 1; }

    close(ready[1]); close(go[0]); close(result[1]);
    if (getb(ready[0], &c) || c != 'R' || getb(ready[0], &c) || c != 'R') {
        fprintf(stderr, "both processes did not open the DB before release\n");
        status = 1;
    }
    if (!status && (putb(go[1], 'G') || putb(go[1], 'G'))) status = 1;
    if (getb(result[0], &c) || c != 'O') status = 1;
    if (getb(result[0], &c) || c != 'O') status = 1;

    close(ready[0]); close(go[1]); close(result[0]);
    if (waitpid(p1, &s1, 0) < 0 || !WIFEXITED(s1) || WEXITSTATUS(s1) != 0) status = 1;
    if (waitpid(p2, &s2, 0) < 0 || !WIFEXITED(s2) || WEXITSTATUS(s2) != 0) status = 1;

    if (!status) {
        if (open_db(&rt, path, &id, err, sizeof(err), &lmdb) != 0) {
            fprintf(stderr, "verification open failed: %s lmdb=%d\n", err, lmdb);
            status = 1;
        } else {
            if (flat_dblm_count(&rt, id, TASK_ID, &count, err, sizeof(err), &lmdb) != 0 || count != 0) {
                fprintf(stderr, "post-reset count=%llu err=%s lmdb=%d\n",
                        (unsigned long long)count, err, lmdb);
                status = 1;
            }
            (void)flat_dblm_close(&rt, id, err, sizeof(err), &lmdb);
            flat_dblm_runtime_destroy(&rt);
        }
    }
    {
        char f[512];
        snprintf(f, sizeof(f), "%s/data.mdb", path); unlink(f);
        snprintf(f, sizeof(f), "%s/lock.mdb", path); unlink(f);
        rmdir(path);
    }
    if (!status) puts("PASS: simultaneous cross-process resets both complete and leave an empty database");
    return status;
}
