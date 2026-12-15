// Test fixtures can also run on WSL versions without memfd_create.
#include <cerrno>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

static inline int test_memfd_create(const char *name, unsigned int flags) {
    const int fd = memfd_create(name, flags);
    if (fd >= 0 || errno != ENOSYS) return fd;
    char path[] = FH_CAMERA_TEST_DIRECTORY "/buffer.XXXXXX";
    const int temporary = mkostemp(path, O_CLOEXEC);
    if (temporary >= 0) unlink(path);
    return temporary;
}

#define memfd_create test_memfd_create
