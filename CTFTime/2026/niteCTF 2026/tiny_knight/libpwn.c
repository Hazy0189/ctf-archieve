#include "libpwn.h"

#define TINYMOD_DEVICE "/dev/tinymod"

#define TINYMOD_ALLOC  0x40107600UL
#define TINYMOD_FREE   0x40107601UL
#define TINYMOD_WRITE  0x40107603UL

struct tinymod_request {
    uint32_t index;
    uint32_t size;
    uint64_t user_ptr;
};

_Static_assert(sizeof(struct tinymod_request) == 16,
               "Invalid request structure size");


int tinymod_open(void)
{
    return open(TINYMOD_DEVICE, O_RDWR | O_CLOEXEC);
}


int tinymod_alloc(int fd, uint32_t index, uint32_t size)
{
    struct tinymod_request req = {
        .index    = index,
        .size     = size,
        .user_ptr = 0
    };

    return ioctl(fd, TINYMOD_ALLOC, &req);
}


int tinymod_free(int fd, uint32_t index)
{
    struct tinymod_request req = {
        .index    = index,
        .size     = 0,
        .user_ptr = 0
    };

    return ioctl(fd, TINYMOD_FREE, &req);
}


int tinymod_write(int fd, uint32_t index,
                  const void *buffer, uint32_t size)
{
    struct tinymod_request req = {
        .index    = index,
        .size     = size,
        .user_ptr = (uint64_t)(uintptr_t)buffer
    };

    return ioctl(fd, TINYMOD_WRITE, &req);
}


int tinymod_close(int fd)
{
    return close(fd);
}
