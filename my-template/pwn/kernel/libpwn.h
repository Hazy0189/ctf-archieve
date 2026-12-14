#ifndef LIBPWN_H
#define LIBPWN_H

/* Small helpers shared by most kernel-pwn exploits. */
#define _GNU_SOURCE

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KERNEL_TEXT_BASE 0xffffffff81000000UL
#define KADDR(addr, base) ((size_t)(addr) - KERNEL_TEXT_BASE + (size_t)(base))

#define GREEN "\033[1;32m"
#define BLUE  "\033[1;34m"
#define RED   "\033[1;31m"
#define RESET "\033[0m"

#define log_success(fmt, ...) printf(GREEN "[+] " fmt RESET "\n", ##__VA_ARGS__)
#define log_info(fmt, ...)    printf(BLUE  "[*] " fmt RESET "\n", ##__VA_ARGS__)
#define log_error(fmt, ...)   fprintf(stderr, RED "[-] " fmt RESET "\n", ##__VA_ARGS__)

static inline void die(const char *msg)
{
    perror(msg);
    exit(EXIT_FAILURE);
}

static inline void dump_hex(const void *buf, size_t size)
{
    const unsigned long *p = buf;

    for (size_t i = 0; i < size / sizeof(*p); i++)
        printf("[%03zu] 0x%016lx\n", i, p[i]);
}

static inline void ppause(void)
{
    log_info("Press Enter to continue");
    (void)getchar();
}

#endif /* LIBPWN_H */
