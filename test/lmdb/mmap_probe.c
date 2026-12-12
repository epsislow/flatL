#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PROBE_SIZE 4096
#define PROBE_TEXT "flatL mmap shared mapping probe"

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
    void *mapping = MAP_FAILED;
    char readback[sizeof(PROBE_TEXT)];
    char probe_path[4096];
    const char *tmpdir = getenv("TMPDIR");

    if (tmpdir == NULL || tmpdir[0] == '\0')
        tmpdir = "/tmp";
    if (snprintf(probe_path, sizeof(probe_path), "%s/flatl-mmap-probe.bin", tmpdir) >=
        (int)sizeof(probe_path)) {
        fprintf(stderr, "FAIL: TMPDIR path is too long\n");
        return 1;
    }

    (void)unlink(probe_path);

    fd = open(probe_path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return fail("open(create)");

    if (ftruncate(fd, PROBE_SIZE) != 0) {
        result = fail("ftruncate");
        goto done;
    }

    mapping = mmap(NULL, PROBE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mapping == MAP_FAILED) {
        result = fail("mmap(MAP_SHARED)");
        goto done;
    }

    memcpy(mapping, PROBE_TEXT, sizeof(PROBE_TEXT));
    if (msync(mapping, PROBE_SIZE, MS_SYNC) != 0) {
        result = fail("msync(MS_SYNC)");
        goto done;
    }

    if (munmap(mapping, PROBE_SIZE) != 0) {
        mapping = MAP_FAILED;
        result = fail("munmap");
        goto done;
    }
    mapping = MAP_FAILED;

    if (close(fd) != 0) {
        fd = -1;
        result = fail("close(after mapping)");
        goto done;
    }
    fd = -1;

    fd = open(probe_path, O_RDONLY);
    if (fd < 0) {
        result = fail("open(readback)");
        goto done;
    }

    memset(readback, 0, sizeof(readback));
    if (read(fd, readback, sizeof(PROBE_TEXT)) != (ssize_t)sizeof(PROBE_TEXT)) {
        result = fail("read(readback)");
        goto done;
    }

    if (memcmp(readback, PROBE_TEXT, sizeof(PROBE_TEXT)) != 0) {
        fprintf(stderr, "FAIL: mapped write was not visible after reopen\n");
        goto done;
    }

    puts("PASS: open, ftruncate, mmap(MAP_SHARED), write, msync, munmap, reopen/read");
    result = 0;

done:
    if (mapping != MAP_FAILED)
        (void)munmap(mapping, PROBE_SIZE);
    if (fd >= 0)
        (void)close(fd);
    (void)unlink(probe_path);
    return result;
}
