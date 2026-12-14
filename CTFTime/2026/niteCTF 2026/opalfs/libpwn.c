#include "libpwn.h"

#define OPALFS_IOC_SET_POLICY 0x40107201U
#define OPALFS_IOC_DISCARD    0x40107202U
#define OPALFS_IOC_FLUSH      0x40107203U
#define OPALFS_IOC_STATS      0x80207204U

struct opalfs_range {
    uint64_t start;
    uint64_t length;
};

struct opalfs_flush_stats {
    uint64_t start;
    uint64_t length;
    uint64_t generation;
    uint32_t policy_result;
    uint32_t flush_count;
};

int opalfs_open(const char *path)
{
    return open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
}

ssize_t opalfs_write(int fd, const void *buf,
                     size_t len, off_t offset)
{
    return pwrite(fd, buf, len, offset);
}

ssize_t opalfs_read(int fd, void *buf,
                    size_t len, off_t offset)
{
    return pread(fd, buf, len, offset);
}

int opalfs_flush(int fd, uint64_t start, uint64_t length)
{
    struct opalfs_range range = {
        .start = start,
        .length = length
    };

    return ioctl(fd, OPALFS_IOC_FLUSH, &range);
}

int opalfs_discard(int fd, uint64_t start, uint64_t length)
{
    struct opalfs_range range = {
        .start = start,
        .length = length
    };

    return ioctl(fd, OPALFS_IOC_DISCARD, &range);
}


int opalfs_get_stats(int fd, struct opalfs_flush_stats *stats)
{
    return ioctl(fd, OPALFS_IOC_STATS, stats);
}

int opalfs_set_policy(int fd, struct sock_filter *instructions,
                      unsigned short count)
{
    struct sock_fprog program = {
        .len = count,
        .filter = instructions
    };

    return ioctl(fd, OPALFS_IOC_SET_POLICY, &program);
}