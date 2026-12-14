/*
 * OpalFS -- source reconstruction from Hex-Rays output.
 * This is not the original source. See README.md for assumptions.
 */
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/fs_parser.h>
#include <linux/statfs.h>
#include <linux/fiemap.h>
#include <linux/filter.h>
#include <linux/slab.h>
#include <linux/random.h>
#include <linux/rbtree_augmented.h>
#include <linux/workqueue.h>
#include <linux/uio.h>
#include <linux/uaccess.h>
#include <linux/pagemap.h>
#include <linux/mount.h>
#include <linux/list.h>

#define OPALFS_MAGIC           0x6f70616c
#define OPALFS_MAX_FILE_SIZE   (1ULL << 30)
#define OPALFS_EXTENT_DATA_SIZE 192U
#define OPALFS_MAX_EXTENTS     4096U
#define OPALFS_MAX_PENDING     256U
#define OPALFS_DEFAULT_DELAY   10U
#define OPALFS_POLICY_MAGIC    0x504f4c4943592121ULL

/* Literal ABI values recovered from the dispatch routine (x86-64). */
#define OPALFS_IOC_SET_POLICY  0x40107201U
#define OPALFS_IOC_DISCARD     0x40107202U
#define OPALFS_IOC_FLUSH       0x40107203U
#define OPALFS_IOC_STATS       0x80207204U

struct opalfs_mount_info {
	u64 cookie;
	u32 flush_delay_ms;
};

struct opalfs_range {
	u64 start;
	u64 length;
};

struct opalfs_flush_stats {
	u64 start;
	u64 length;
	u64 generation;
	u32 policy_result;
	u32 flush_count;
};

struct opalfs_extent {
	struct rb_node node;
	u64 start;
	u64 length;
	u64 generation;
	u64 policy_magic;
	struct bpf_prog *policy;
	u8 data[OPALFS_EXTENT_DATA_SIZE];
};

struct opalfs_inode_info {
	struct mutex lock;
	struct rb_root extents;
	struct rb_root pending;
	u32 extent_count;
	u32 pending_count;
	u64 generation;
	struct bpf_prog *policy;
	struct opalfs_flush_stats stats;
	struct inode vfs_inode;
};

struct opalfs_pending_write {
	struct delayed_work work;
	struct rb_node node;
	u64 start;
	u64 last;
	u64 subtree_last;
	struct opalfs_inode_info *owner;
	struct opalfs_extent *extent;
	struct list_head collected;
	bool discarded;
};

static struct kmem_cache *opalfs_inode_cache;
static struct kmem_cache *opalfs_extent_cache;
static const struct inode_operations opalfs_dir_iops;
static const struct inode_operations opalfs_file_iops;
static const struct file_operations opalfs_file_ops;
static const struct super_operations opalfs_sops;
static const struct fs_context_operations opalfs_context_ops;

static inline struct opalfs_inode_info *opalfs_inode(struct inode *inode)
{
	return container_of(inode, struct opalfs_inode_info, vfs_inode);
}

static inline struct opalfs_extent *extent_from_node(struct rb_node *node)
{
	return rb_entry(node, struct opalfs_extent, node);
}

static inline struct opalfs_pending_write *pending_from_node(struct rb_node *node)
{
	return rb_entry(node, struct opalfs_pending_write, node);
}

/* Extent tree: ordered by byte offset. */
static struct opalfs_extent *opalfs_find_extent(struct opalfs_inode_info *info,
					      u64 pos)
{
	struct rb_node *node = info->extents.rb_node;

	while (node) {
		struct opalfs_extent *extent = extent_from_node(node);

		if (pos < extent->start)
			node = node->rb_left;
		else if (pos < extent->start + extent->length)
			return extent;
		else
			node = node->rb_right;
	}
	return NULL;
}

static struct opalfs_extent *opalfs_find_next_extent(struct opalfs_inode_info *info,
						   u64 pos)
{
	struct rb_node *node = info->extents.rb_node;
	struct opalfs_extent *next = NULL;

	while (node) {
		struct opalfs_extent *extent = extent_from_node(node);

		if (extent->start > pos) {
			next = extent;
			node = node->rb_left;
		} else {
			node = node->rb_right;
		}
	}
	return next;
}

/* Original: ext_insert. Caller holds info->lock. */
static void opalfs_insert_extent(struct opalfs_inode_info *info,
				struct opalfs_extent *extent)
{
	struct rb_node **link = &info->extents.rb_node;
	struct rb_node *parent = NULL;

	while (*link) {
		parent = *link;
		if (extent->start < extent_from_node(parent)->start)
			link = &parent->rb_left;
		else
			link = &parent->rb_right;
	}
	rb_link_node(&extent->node, parent, link);
	rb_insert_color(&extent->node, &info->extents);
	info->extent_count++;
}

/* Preserve the augmentation expression seen in the decompilation. */
static u64 opalfs_pending_recompute(struct opalfs_pending_write *pending)
{
	struct rb_node *child = pending->node.rb_left;
	u64 last = pending->last;

	if (!child)
		child = pending->node.rb_right;
	if (child)
		last = max(last, pending_from_node(child)->subtree_last);
	return last;
}

static void opalfs_pending_propagate(struct rb_node *node, struct rb_node *stop)
{
	while (node != stop) {
		struct opalfs_pending_write *pending = pending_from_node(node);
		u64 last = opalfs_pending_recompute(pending);

		if (last == pending->subtree_last)
			break;
		pending->subtree_last = last;
		node = rb_parent(node);
	}
}

static void opalfs_pending_copy(struct rb_node *old, struct rb_node *new)
{
	pending_from_node(new)->subtree_last = pending_from_node(old)->subtree_last;
}

/* Original: pend_rotate. */
static void opalfs_pending_rotate(struct rb_node *old, struct rb_node *new)
{
	opalfs_pending_copy(old, new);
	pending_from_node(old)->subtree_last =
		opalfs_pending_recompute(pending_from_node(old));
}

static const struct rb_augment_callbacks opalfs_pending_callbacks = {
	.propagate = opalfs_pending_propagate,
	.copy = opalfs_pending_copy,
	.rotate = opalfs_pending_rotate,
};

static void opalfs_insert_pending(struct opalfs_inode_info *info,
				 struct opalfs_pending_write *pending)
{
	struct rb_node **link = &info->pending.rb_node;
	struct rb_node *parent = NULL;

	pending->subtree_last = pending->last;
	while (*link) {
		struct opalfs_pending_write *current_pending;

		parent = *link;
		current_pending = pending_from_node(parent);
		if (current_pending->subtree_last < pending->last)
			current_pending->subtree_last = pending->last;
		if (pending->start < current_pending->start)
			link = &parent->rb_left;
		else
			link = &parent->rb_right;
	}
	rb_link_node(&pending->node, parent, link);
	rb_insert_augmented(&pending->node, &info->pending,
			    &opalfs_pending_callbacks);
	info->pending_count++;
}

/* Original: pend_erase. */
static void opalfs_erase_pending(struct opalfs_inode_info *info,
				struct opalfs_pending_write *pending)
{
	rb_erase_augmented(&pending->node, &info->pending,
			   &opalfs_pending_callbacks);
	RB_CLEAR_NODE(&pending->node);
	info->pending_count--;
}

/* Original: pend_collect. Collect overlapping inclusive intervals. */
static void opalfs_collect_pending(struct rb_node *node, u64 start, u64 last,
				   struct list_head *collected)
{
	while (node) {
		struct opalfs_pending_write *pending = pending_from_node(node);

		if (pending->subtree_last < start)
			break;
		if (node->rb_left)
			opalfs_collect_pending(node->rb_left, start, last, collected);
		if (pending->start > last)
			break;
		if (pending->last >= start)
			list_add_tail(&pending->collected, collected);
		node = node->rb_right;
	}
}

/* Original: opalfs_policy_check. Use the observed classic-BPF masks. */
static int opalfs_validate_policy(struct sock_filter *filter, unsigned int len)
{
	unsigned int i;

	for (i = 0; i < len; i++) {
		u16 code = filter[i].code;

		if ((code & 7) == 1) {
			if ((code & 0xc0) == 0x80)
				return -EINVAL;
		} else if ((code & 7) == 0) {
			u16 mode = code & 0xe0;

			if (mode == 0x20 || mode == 0x40 || mode == 0x80)
				return -EINVAL;
		}
	}
	return 0;
}

static void opalfs_flush_one(struct opalfs_inode_info *info,
			     struct opalfs_pending_write *pending)
{
	struct opalfs_extent *extent = pending->extent;
	u64 start = extent->start;
	u64 length = extent->length;
	u64 generation = extent->generation;
	u32 result = 0;

	if (extent->policy_magic == OPALFS_POLICY_MAGIC && extent->policy) {
		struct opalfs_range context = {
			.start = pending->start,
			.length = pending->last - pending->start + 1,
		};

		result = bpf_prog_run_pin_on_cpu(extent->policy, &context);
	}
	info->stats.start = start;
	info->stats.length = length;
	info->stats.generation = generation;
	info->stats.policy_result = result;
	info->stats.flush_count++;
}

static void opalfs_flush_work(struct work_struct *work)
{
	struct opalfs_pending_write *pending =
		container_of(to_delayed_work(work), struct opalfs_pending_write, work);
	struct opalfs_inode_info *info = pending->owner;

	mutex_lock(&info->lock);
	if (!pending->discarded) {
		opalfs_erase_pending(info, pending);
		opalfs_flush_one(info, pending);
	}
	mutex_unlock(&info->lock);
	iput(&info->vfs_inode);
	kfree(pending);
}

static ssize_t opalfs_read_iter(struct kiocb *iocb, struct iov_iter *to)
{
	struct inode *inode = file_inode(iocb->ki_filp);
	struct opalfs_inode_info *info = opalfs_inode(inode);
	struct opalfs_extent *extent;
	u8 buffer[OPALFS_EXTENT_DATA_SIZE] = { 0 };
	u64 pos = iocb->ki_pos;
	size_t length, copied;

	if (iocb->ki_pos < 0)
		return -EINVAL;
	mutex_lock(&info->lock);
	if (inode->i_size <= iocb->ki_pos) {
		mutex_unlock(&info->lock);
		return 0;
	}
	length = min_t(u64, inode->i_size - pos, iov_iter_count(to));
	length = min_t(size_t, length, sizeof(buffer));
	extent = opalfs_find_extent(info, pos);
	if (extent) {
		length = min_t(u64, length, extent->start + extent->length - pos);
		memcpy(buffer, extent->data + (pos - extent->start), length);
	} else {
		extent = opalfs_find_next_extent(info, pos);
		if (extent)
			length = min_t(u64, length, extent->start - pos);
		memset(buffer, 0, length);
	}
	mutex_unlock(&info->lock);
	if (!length)
		return 0;
	copied = copy_to_iter(buffer, length, to);
	if (!copied)
		return -EFAULT;
	iocb->ki_pos += copied;
	return copied;
}

static ssize_t opalfs_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct inode *inode = file_inode(iocb->ki_filp);
	struct opalfs_inode_info *info = opalfs_inode(inode);
	struct opalfs_mount_info *mount = inode->i_sb->s_fs_info;
	struct opalfs_pending_write *pending;
	struct opalfs_extent *extent, *next;
	u8 buffer[OPALFS_EXTENT_DATA_SIZE] = { 0 };
	size_t requested, copied, length;
	u64 pos, end;
	ssize_t error;

	requested = iov_iter_count(from);
	if (!requested)
		return 0;
	copied = copy_from_iter(buffer, min(requested, sizeof(buffer)), from);
	if (!copied)
		return -EFAULT;
	pending = kzalloc(sizeof(*pending), GFP_KERNEL);
	if (!pending) {
		iov_iter_revert(from, copied);
		return -ENOMEM;
	}
	mutex_lock(&info->lock);
	pos = (iocb->ki_flags & IOCB_APPEND) ? inode->i_size : iocb->ki_pos;
	error = -EFBIG;
	if ((s64)pos < 0 || pos + copied > OPALFS_MAX_FILE_SIZE)
		goto fail;
	error = -EBUSY;
	if (info->pending_count >= OPALFS_MAX_PENDING)
		goto fail;

	extent = opalfs_find_extent(info, pos);
	length = copied;
	if (extent) {
		length = min_t(u64, length, extent->start + extent->length - pos);
	} else {
		next = opalfs_find_next_extent(info, pos);
		error = -ENOSPC;
		if (info->extent_count >= OPALFS_MAX_EXTENTS)
			goto fail;
		if (next)
			length = min_t(u64, length, next->start - pos);
		error = -ENOMEM;
		extent = kmem_cache_zalloc(opalfs_extent_cache, GFP_KERNEL);
		if (!extent)
			goto fail;
		extent->start = pos;
		extent->length = length;
		extent->generation = ++info->generation;
		if (info->policy) {
			extent->policy = info->policy;
			extent->policy_magic = OPALFS_POLICY_MAGIC;
		}
		opalfs_insert_extent(info, extent);
	}

	memcpy(extent->data + (pos - extent->start), buffer, length);
	end = pos + length;
	pending->start = pos;
	pending->last = end - 1;
	pending->owner = info;
	pending->extent = extent;
	INIT_DELAYED_WORK(&pending->work, opalfs_flush_work);
	ihold(inode);
	opalfs_insert_pending(info, pending);
	queue_delayed_work(system_wq, &pending->work,
			   msecs_to_jiffies(mount->flush_delay_ms));
	if (end > inode->i_size)
		inode->i_size = end;
	inode_set_mtime_to_ts(inode, inode_set_ctime_current(inode));
	mutex_unlock(&info->lock);
	iocb->ki_pos = end;
	if (copied > length)
		iov_iter_revert(from, copied - length);
	return length;

fail:
	mutex_unlock(&info->lock);
	kfree(pending);
	iov_iter_revert(from, copied);
	return error;
}

static bool opalfs_valid_range(const struct opalfs_range *range)
{
	return range->length && range->start < OPALFS_MAX_FILE_SIZE &&
	       range->length <= OPALFS_MAX_FILE_SIZE - range->start;
}

static void opalfs_free_cancelled(struct list_head *cancelled)
{
	struct opalfs_pending_write *pending, *tmp;

	list_for_each_entry_safe(pending, tmp, cancelled, collected) {
		list_del(&pending->collected);
		iput(&pending->owner->vfs_inode);
		kfree(pending);
	}
}

static long opalfs_discard_range(struct opalfs_inode_info *info,
				const struct opalfs_range *range)
{
	LIST_HEAD(collected);
	LIST_HEAD(cancelled);
	struct opalfs_pending_write *pending, *tmp;
	struct rb_node *node, *next;
	u64 last = range->start + range->length - 1;
	long removed = 0;

	mutex_lock(&info->lock);
	opalfs_collect_pending(info->pending.rb_node, range->start, last,
			       &collected);
	list_for_each_entry_safe(pending, tmp, &collected, collected) {
		list_del(&pending->collected);
		opalfs_erase_pending(info, pending);
		if (cancel_delayed_work(&pending->work))
			list_add_tail(&pending->collected, &cancelled);
		else
			pending->discarded = true;
	}
	for (node = rb_first(&info->extents); node; node = next) {
		struct opalfs_extent *extent = extent_from_node(node);

		next = rb_next(node);
		if (extent->start > last)
			break;
		if (extent->start >= range->start &&
		    extent->start + extent->length - 1 <= last) {
			rb_erase(node, &info->extents);
			info->extent_count--;
			kmem_cache_free(opalfs_extent_cache, extent);
			removed++;
		}
	}
	mutex_unlock(&info->lock);
	opalfs_free_cancelled(&cancelled);
	return removed;
}

static long opalfs_flush_range(struct opalfs_inode_info *info,
			      const struct opalfs_range *range)
{
	LIST_HEAD(collected);
	LIST_HEAD(cancelled);
	struct opalfs_pending_write *pending, *tmp;
	u64 last = range->start + range->length - 1;
	long flushed = 0;

	mutex_lock(&info->lock);
	opalfs_collect_pending(info->pending.rb_node, range->start, last,
			       &collected);
	list_for_each_entry_safe(pending, tmp, &collected, collected) {
		list_del(&pending->collected);
		if (cancel_delayed_work(&pending->work)) {
			opalfs_erase_pending(info, pending);
			opalfs_flush_one(info, pending);
			list_add_tail(&pending->collected, &cancelled);
			flushed++;
		}
	}
	mutex_unlock(&info->lock);
	opalfs_free_cancelled(&cancelled);
	return flushed;
}

static long opalfs_set_policy(struct opalfs_inode_info *info, void __user *arg)
{
	struct sock_fprog filter = { 0 };
	struct bpf_prog *policy = NULL;
	int error;

	if (copy_from_user(&filter, arg, sizeof(filter)))
		return -EFAULT;
	error = bpf_prog_create_from_user(&policy, &filter,
					  opalfs_validate_policy, false);
	if (error)
		return error;
	mutex_lock(&info->lock);
	if (info->policy) {
		mutex_unlock(&info->lock);
		bpf_prog_destroy(policy);
		return -EBUSY;
	}
	info->policy = policy;
	mutex_unlock(&info->lock);
	return 0;
}

static long opalfs_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct opalfs_inode_info *info = opalfs_inode(file_inode(file));
	void __user *user_arg = (void __user *)arg;
	struct opalfs_range range;
	struct opalfs_flush_stats stats;

	switch (cmd) {
	case OPALFS_IOC_SET_POLICY:
		return opalfs_set_policy(info, user_arg);
	case OPALFS_IOC_DISCARD:
		if (!(file->f_mode & FMODE_WRITE))
			return -EBADF;
		fallthrough;
	case OPALFS_IOC_FLUSH:
		if (copy_from_user(&range, user_arg, sizeof(range)))
			return -EFAULT;
		if (!opalfs_valid_range(&range))
			return -EINVAL;
		if (cmd == OPALFS_IOC_DISCARD)
			return opalfs_discard_range(info, &range);
		return opalfs_flush_range(info, &range);
	case OPALFS_IOC_STATS:
		mutex_lock(&info->lock);
		stats = info->stats;
		mutex_unlock(&info->lock);
		return copy_to_user(user_arg, &stats, sizeof(stats)) ? -EFAULT : 0;
	default:
		return -ENOTTY;
	}
}

static int opalfs_fiemap(struct inode *inode, struct fiemap_extent_info *fieinfo,
			u64 start, u64 length)
{
	struct opalfs_inode_info *info = opalfs_inode(inode);
	struct opalfs_mount_info *mount = inode->i_sb->s_fs_info;
	struct rb_node *node;
	int error;

	error = fiemap_prep(inode, fieinfo, start, &length, 0);
	if (error)
		return error;
	mutex_lock(&info->lock);
	for (node = rb_first(&info->extents); node; node = rb_next(node)) {
		struct opalfs_extent *extent = extent_from_node(node);
		u32 flags = FIEMAP_EXTENT_NOT_ALIGNED | FIEMAP_EXTENT_DATA_INLINE;

		if (extent->start + extent->length <= start)
			continue;
		if (extent->start >= start + length)
			break;
		if (!rb_next(node))
			flags |= FIEMAP_EXTENT_LAST;
		error = fiemap_fill_next_extent(fieinfo, extent->start,
					       mount->cookie ^ (u64)(unsigned long)extent->data,
					       extent->length, flags);
		if (error)
			break;
	}
	mutex_unlock(&info->lock);
	return error < 0 ? error : 0;
}

static int opalfs_setattr(struct mnt_idmap *idmap, struct dentry *dentry,
			  struct iattr *attr)
{
	if (attr->ia_valid & ATTR_SIZE)
		return -EOPNOTSUPP;
	return simple_setattr(idmap, dentry, attr);
}

static void opalfs_inode_init_once(void *object)
{
	struct opalfs_inode_info *info = object;

	mutex_init(&info->lock);
	inode_init_once(&info->vfs_inode);
}

static struct inode *opalfs_alloc_inode(struct super_block *sb)
{
	struct opalfs_inode_info *info = alloc_inode_sb(sb, opalfs_inode_cache,
						      GFP_KERNEL);

	if (!info)
		return NULL;
	info->extents = RB_ROOT;
	info->pending = RB_ROOT;
	info->extent_count = 0;
	info->pending_count = 0;
	info->generation = 0;
	info->policy = NULL;
	memset(&info->stats, 0, sizeof(info->stats));
	return &info->vfs_inode;
}

static void opalfs_free_inode(struct inode *inode)
{
	kmem_cache_free(opalfs_inode_cache, opalfs_inode(inode));
}

static void opalfs_evict_inode(struct inode *inode)
{
	struct opalfs_inode_info *info = opalfs_inode(inode);
	struct opalfs_extent *extent, *tmp;

	BUG_ON(info->pending_count != 0);
	rbtree_postorder_for_each_entry_safe(extent, tmp, &info->extents, node)
		kmem_cache_free(opalfs_extent_cache, extent);
	info->extents = RB_ROOT;
	if (info->policy)
		bpf_prog_destroy(info->policy);
	info->policy = NULL;
	truncate_inode_pages_final(inode->i_mapping);
	clear_inode(inode);
}

static int opalfs_statfs(struct dentry *dentry, struct kstatfs *buf)
{
	struct opalfs_mount_info *mount = dentry->d_sb->s_fs_info;
	int error = simple_statfs(dentry, buf);

	memcpy(&buf->f_fsid, &mount->cookie, sizeof(mount->cookie));
	return error;
}

static int opalfs_create(struct mnt_idmap *idmap, struct inode *dir,
			 struct dentry *dentry, umode_t mode, bool excl)
{
	struct inode *inode = new_inode(dir->i_sb);

	if (!inode)
		return -ENOSPC;
	inode->i_ino = get_next_ino();
	inode_init_owner(&nop_mnt_idmap, inode, dir, (mode & 07777) | S_IFREG);
	simple_inode_init_ts(inode);
	inode->i_op = &opalfs_file_iops;
	inode->i_fop = &opalfs_file_ops;
	d_instantiate(dentry, inode);
	dget(dentry);
	inode_set_mtime_to_ts(dir, inode_set_ctime_current(dir));
	return 0;
}

static int opalfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	struct inode *root;

	sb->s_maxbytes = OPALFS_MAX_FILE_SIZE;
	sb->s_blocksize = 4096;
	sb->s_blocksize_bits = 12;
	sb->s_magic = OPALFS_MAGIC;
	sb->s_op = &opalfs_sops;
	sb->s_time_gran = 1;
	root = new_inode(sb);
	if (root) {
		root->i_ino = get_next_ino();
		inode_init_owner(&nop_mnt_idmap, root, NULL, S_IFDIR | 01777);
		simple_inode_init_ts(root);
		root->i_op = &opalfs_dir_iops;
		root->i_fop = &simple_dir_operations;
		inc_nlink(root);
	}
	sb->s_root = d_make_root(root);
	return sb->s_root ? 0 : -ENOMEM;
}

static int opalfs_get_tree(struct fs_context *fc)
{
	return get_tree_nodev(fc, opalfs_fill_super);
}

static void opalfs_free_fc(struct fs_context *fc)
{
	kfree(fc->s_fs_info);
}

static const struct fs_parameter_spec opalfs_fs_parameters[] = {
	fsparam_u32("flush_delay_ms", 0),
	{}
};

static int opalfs_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct opalfs_mount_info *mount = fc->s_fs_info;
	struct fs_parse_result result = { 0 };
	int opt = fs_parse(fc, opalfs_fs_parameters, param, &result);

	if (opt < 0)
		return opt;
	if (opt == 0) {
		if (result.uint_32 < 1 || result.uint_32 > 1000) {
			errorf(fc, "flush_delay_ms must be 1-1000");
			return -EINVAL;
		}
		mount->flush_delay_ms = result.uint_32;
	}
	return 0;
}

static int opalfs_init_fs_context(struct fs_context *fc)
{
	struct opalfs_mount_info *mount = kzalloc(sizeof(*mount), GFP_KERNEL);

	if (!mount)
		return -ENOMEM;
	mount->cookie = get_random_u64();
	mount->flush_delay_ms = OPALFS_DEFAULT_DELAY;
	fc->s_fs_info = mount;
	fc->ops = &opalfs_context_ops;
	return 0;
}

static void opalfs_kill_sb(struct super_block *sb)
{
	struct opalfs_mount_info *mount = sb->s_fs_info;

	kill_litter_super(sb);
	kfree(mount);
}

/* Table contents are inferred from the recovered callbacks. */
static const struct fs_context_operations opalfs_context_ops = {
	.free = opalfs_free_fc,
	.parse_param = opalfs_parse_param,
	.get_tree = opalfs_get_tree,
};

static const struct super_operations opalfs_sops = {
	.alloc_inode = opalfs_alloc_inode,
	.free_inode = opalfs_free_inode,
	.evict_inode = opalfs_evict_inode,
	.statfs = opalfs_statfs,
};

static const struct inode_operations opalfs_dir_iops = {
	.lookup = simple_lookup,
	.create = opalfs_create,
	.unlink = simple_unlink,
};

static const struct inode_operations opalfs_file_iops = {
	.setattr = opalfs_setattr,
	.fiemap = opalfs_fiemap,
};

static const struct file_operations opalfs_file_ops = {
	.owner = THIS_MODULE,
	.read_iter = opalfs_read_iter,
	.write_iter = opalfs_write_iter,
	.unlocked_ioctl = opalfs_ioctl,
	.llseek = generic_file_llseek,
};

static struct file_system_type opalfs_fs_type = {
	.owner = THIS_MODULE,
	.name = "opalfs",
	.init_fs_context = opalfs_init_fs_context,
	.parameters = opalfs_fs_parameters,
	.kill_sb = opalfs_kill_sb,
};

static int __init opalfs_init(void)
{
	int error;

	opalfs_inode_cache = kmem_cache_create("opalfs_inode",
					      sizeof(struct opalfs_inode_info), 0,
					      SLAB_ACCOUNT, opalfs_inode_init_once);
	if (!opalfs_inode_cache)
		return -ENOMEM;
	opalfs_extent_cache = kmem_cache_create("opalfs_extent",
					       sizeof(struct opalfs_extent), 0,
					       SLAB_NO_MERGE, NULL);
	if (!opalfs_extent_cache) {
		error = -ENOMEM;
		goto destroy_inode_cache;
	}
	error = register_filesystem(&opalfs_fs_type);
	if (!error)
		return 0;
	kmem_cache_destroy(opalfs_extent_cache);
destroy_inode_cache:
	kmem_cache_destroy(opalfs_inode_cache);
	return error;
}

/* No cleanup_module was present in the export. */
module_init(opalfs_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("OpalFS reconstructed from decompiled source");
