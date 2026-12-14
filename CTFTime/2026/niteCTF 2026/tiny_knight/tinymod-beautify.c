#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/ioctl.h>
#include <linux/bug.h>
#include <linux/limits.h>

#define TINYMOD_MAX_CHUNKS  16
#define TINYMOD_MAX_SIZE    0x1000U
#define TINYMOD_IOC_MAGIC   0x76

struct tinymod_request {
    __u32 index;
    __u32 size;
    __u64 user_ptr;
};

#define TINYMOD_ALLOC _IOW(TINYMOD_IOC_MAGIC, 0, struct tinymod_request)
#define TINYMOD_FREE  _IOW(TINYMOD_IOC_MAGIC, 1, struct tinymod_request)
#define TINYMOD_WRITE _IOW(TINYMOD_IOC_MAGIC, 3, struct tinymod_request)

struct tinymod_chunk {
    void   *data;
    size_t  size;
};

static struct tinymod_chunk chunks[TINYMOD_MAX_CHUNKS];
static DEFINE_MUTEX(tinymod_lock);


/* ============================================================
 * IOCTL Handler
 * ============================================================ */

static long tinymod_ioctl(
    struct file *file,
    unsigned int cmd,
    unsigned long arg
)
{
    struct tinymod_request req = { 0 };
    struct tinymod_chunk *chunk;
    long ret = -EINVAL;

    if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
        return -EFAULT;

    if (req.index >= TINYMOD_MAX_CHUNKS)
        return -EINVAL;

    mutex_lock(&tinymod_lock);

    chunk = &chunks[req.index];

    switch (cmd) {

    case TINYMOD_ALLOC:

        if (req.size - 1U >= TINYMOD_MAX_SIZE)
            break;

        if (chunk->data) {
            ret = -EBUSY;
            break;
        }

        chunk->data = kmalloc(req.size, GFP_KERNEL);

        if (!chunk->data) {
            ret = -ENOMEM;
            break;
        }

        chunk->size = req.size;
        ret = 0;

        break;

    case TINYMOD_FREE:

        if (!chunk->data)
            break;

        kfree(chunk->data);

        /*
         * Original behavior preserved:
         * Neither data nor size is cleared.
         */

        ret = 0;

        break;

    case TINYMOD_WRITE:

        if (!chunk->data ||
            !req.size ||
            req.size > chunk->size)
            break;

        BUG_ON(req.size > INT_MAX);

        ret = copy_from_user(
            chunk->data,
            u64_to_user_ptr(req.user_ptr),
            req.size
        ) ? -EFAULT : 0;

        break;

    default:
        break;
    }

    mutex_unlock(&tinymod_lock);

    return ret;
}


/* ============================================================
 * Device Registration
 * ============================================================ */

static const struct file_operations tinymod_fops = {
    .owner          = THIS_MODULE,
    .unlocked_ioctl = tinymod_ioctl,
};

static struct miscdevice tinymod_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name  = "tinymod",
    .fops  = &tinymod_fops,
};


/* ============================================================
 * Module Initialization
 * ============================================================ */

static int __init tinymod_init(void)
{
    int ret;

    ret = misc_register(&tinymod_misc);

    if (ret)
        pr_err("tinymod: registration failed: %d\n", ret);
    else
        pr_info("tinymod: registered\n");

    return ret;
}


/* ============================================================
 * Module Cleanup
 * ============================================================ */

static void __exit tinymod_exit(void)
{
    misc_deregister(&tinymod_misc);

    pr_info("tinymod: deregistered\n");
}

module_init(tinymod_init);
module_exit(tinymod_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Reconstructed tinymod kernel module");