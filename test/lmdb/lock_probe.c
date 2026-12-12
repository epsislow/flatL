#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fail(const char *operation)
{
    int saved_errno = errno;
    fprintf(stderr, "FAIL: %s: errno=%d (%s)\n",
            operation, saved_errno, strerror(saved_errno));
    return 1;
}

int main(void)
{
    int fd = -1;
    int result = 1;
    char path[4096];
    const char *tmpdir = getenv("TMPDIR");
    struct flock lock;

    if (tmpdir == NULL || tmpdir[0] == '\0')
        tmpdir = "/tmp";
    if (snprintf(path, sizeof(path), "%s/flatl-lmdb-lock-probe.lock", tmpdir) >=
        (int)sizeof(path)) {
        fprintf(stderr, "FAIL: TMPDIR path is too long\n");
        return 1;
    }

    (void)unlink(path);
    fd = open(path, O_CREAT | O_RDWR, 0600);
    if (fd < 0)
        return fail("open(lock file)");

    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = 0;
    lock.l_len = 1;

    if (fcntl(fd, F_SETLK, &lock) != 0) {
        result = fail("fcntl(F_SETLK, F_WRLCK)");
        goto done;
    }

    memset(&lock, 0, sizeof(lock));
    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = 0;
    lock.l_len = 1;
    if (fcntl(fd, F_GETLK, &lock) != 0) {
        result = fail("fcntl(F_GETLK)");
        goto done;
    }

    lock.l_type = F_UNLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = 0;
    lock.l_len = 1;
    if (fcntl(fd, F_SETLK, &lock) != 0) {
        result = fail("fcntl(F_SETLK, F_UNLCK)");
        goto done;
    }

    puts("PASS: open lock file, fcntl(F_SETLK), F_GETLK, F_UNLCK");
    result = 0;

done:
    if (fd >= 0)
        (void)close(fd);
    (void)unlink(path);
    return result;
}
