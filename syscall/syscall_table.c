/*
 * Project Tsukasa — Flat POSIX-numbered syscall table (SPEC-C01)
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#include <stdint.h>
#include <stddef.h>

#ifdef __x86_64__

#include "syscall.h"
#include "../fs/vfs.h"
#include "../include/errno.h"
#include "../include/kprintf.h"
#include "../include/signal_abi.h"
#include "../include/syscall_regs.h"
#include "../include/vfs_abi.h"
#include "../mm/pagecache.h"
#include "../mm/pmm.h"
#include "../mm/slab.h"
#include "../mm/vm_space.h"
#include "../mm/vmm_x64.h"
#include "../proc/process.h"
#include "../loader/elf64.h"
#include "../ipc/shm.h"
#include "../ipc/unix_socket.h"
#include "../sys/futex.h"
#include "../sys/panic.h"
#include "../sys/time.h"
#include "../drv/acpi.h"
#include "../drv/ioapic.h"
#include "../drv/irq.h"
#include "../drv/pit.h"
#include "../drv/fb.h"
#include "../drv/blockdev.h"
#include "../dev/pci.h"
#include "../include/kutils.h"
#include "../arch/x86_64/cpu/gdt.h"
#include "../arch/x86_64/cpu/idt.h"
#include "../include/smp.h"
#include "../include/lapic.h"

#define SYSCALL_TABLE_SIZE 351

typedef long (*syscall_fn_t)(long, long, long, long, long, long);

static int user_ok(long ptr, long len, int need_write)
{
    if (len < 0)
        return 0;
    return vmm_validate_user_ptr((const void *)(uintptr_t)ptr, (size_t)len, need_write);
}

static int user_str_ok_len(long ptr, size_t max_len)
{
    uintptr_t p = (uintptr_t)ptr;
    if (!p || max_len == 0)
        return 0;
    for (size_t len = 0; len < max_len; len++) {
        if (p + len < p)
            return 0;
        if (!vmm_validate_user_ptr((const void *)(p + len), 1, 0))
            return 0;
        if (*(const char *)(p + len) == '\0')
            return 1;
    }
    return 0;
}

static int user_str_ok(long ptr)
{
    return user_str_ok_len(ptr, VFS_PATH_MAX);
}

static int user_str_copy(long ptr, char *dst, size_t cap)
{
    uintptr_t src = (uintptr_t)ptr;

    if (!dst || cap == 0 || !user_str_ok(ptr))
        return -EFAULT;

    for (size_t i = 0; i < cap; i++) {
        if (src + i < src || !user_ok((long)(src + i), 1, 0))
            return -EFAULT;
        dst[i] = *(const char *)(src + i);
        if (dst[i] == '\0')
            return 0;
    }
    return -ENAMETOOLONG;
}

static long sys_futex(long uaddr, long op, long val,
                      long timeout_ptr, long uaddr2, long val3)
{
    (void)uaddr2;
    if (uaddr & 3)
        return -EINVAL;
    if (!user_ok(uaddr, 4, 0))
        return -EFAULT;

    int cmd = (int)(op & FUTEX_CMD_MASK);
    if (cmd == FUTEX_WAIT || cmd == FUTEX_WAIT_BITSET) {
        int has_to = 0;
        uint64_t mono_dl = 0;
        if (timeout_ptr) {
            if (!user_ok(timeout_ptr, (long)sizeof(struct tsk_timespec), 0))
                return -EFAULT;
            struct tsk_timespec ts = *(const struct tsk_timespec *)(uintptr_t)timeout_ptr;
            if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
                return -EINVAL;
            has_to = 1;
            uint64_t ns = (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
            if (cmd == FUTEX_WAIT_BITSET) {
                if (op & FUTEX_CLOCK_REALTIME) {
                    uint64_t mono_now = time_monotonic_ns();
                    int64_t rt_now = time_realtime_ns();
                    int64_t diff = (int64_t)ns - rt_now;
                    mono_dl = (diff > 0) ? (mono_now + (uint64_t)diff) : mono_now;
                } else {
                    mono_dl = ns;
                }
            } else {
                uint64_t mono_now = time_monotonic_ns();
                mono_dl = (ns > UINT64_MAX - mono_now) ? UINT64_MAX : (mono_now + ns);
            }
        }
        uint32_t bitset = (cmd == FUTEX_WAIT_BITSET) ? (uint32_t)val3 : FUTEX_BITSET_MATCH_ANY;
        return kernel_futex_wait_ex((volatile uint32_t *)(uintptr_t)uaddr,
                                    (uint32_t)val, has_to, mono_dl, bitset);
    }
    if (cmd == FUTEX_WAKE || cmd == FUTEX_WAKE_BITSET) {
        uint32_t bitset = (cmd == FUTEX_WAKE_BITSET) ? (uint32_t)val3 : FUTEX_BITSET_MATCH_ANY;
        return kernel_futex_wake_ex((volatile uint32_t *)(uintptr_t)uaddr,
                                    (int)val, bitset);
    }
    return -ENOSYS;
}

/* Legacy handlers return (uintptr_t)-1 on error with no errno detail. */
static long ret_errno(uintptr_t r)
{
    if (r == (uintptr_t)-1)
        return -EINVAL;
    return (long)r;
}

static long mux_fs(long cmd, long a, long b, long c)
{
    return ret_errno(syscall_handler(SYS_FS, (uintptr_t)cmd, (uintptr_t)a,
                                     (uintptr_t)b, (uintptr_t)c, 0));
}

static long mux_sys(long cmd, long a, long b, long c)
{
    return ret_errno(syscall_handler(SYS_SYSTEM, (uintptr_t)cmd, (uintptr_t)a,
                                     (uintptr_t)b, (uintptr_t)c, 0));
}

static long sys_read(long fd, long buf, long count, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!user_ok(buf, count, 1)) return -EFAULT;
    if (vfs_fd_has_mode((int)fd, VFS_MODE_READ) != 0) return -EBADF;
    if (count == 0) return 0;
    return mux_fs(FS_CMD_READ, fd, buf, count);
}

static long sys_write(long fd, long buf, long count, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!user_ok(buf, count, 0)) return -EFAULT;
    if (vfs_fd_has_mode((int)fd, VFS_MODE_WRITE) != 0) return -EBADF;
    if (count == 0) return 0;
    return mux_fs(FS_CMD_WRITE, fd, buf, count);
}

_Static_assert(sizeof(vfs_stat_t) == sizeof(struct tsukasa_stat),
               "vfs_stat_t and struct tsukasa_stat must match in size");

static long sys_open(long path, long flags, long mode, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    char name[VFS_PATH_MAX];
    int rc = user_str_copy(path, name, sizeof(name));
    if (rc)
        return rc;
    int r = vfs_open_flags_mode(name, (int)flags, (int)mode);
    return (r == -1) ? -ENOENT : (long)r;
}

static long sys_openat(long dirfd, long path, long flags, long mode,
                       long a5, long a6)
{
    (void)a5; (void)a6;
    char path_copy[VFS_PATH_MAX];
    int rc = user_str_copy(path, path_copy, sizeof(path_copy));
    if (rc != 0)
        return rc;
    return vfs_openat(dirfd, path_copy, (unsigned long)flags, (int)mode);
}

static long sys_close(long fd, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (fd < 0 || fd >= 256)
        return -EBADF;
    return mux_fs(FS_CMD_CLOSE, fd, 0, 0);
}

static long copy_stat_to_user(long st_ptr, const vfs_stat_t *kst)
{
    uint8_t *dst = (uint8_t *)(uintptr_t)st_ptr;
    const uint8_t *src = (const uint8_t *)kst;
    for (size_t i = 0; i < sizeof(struct tsukasa_stat); i++)
        dst[i] = src[i];
    return 0;
}

static long sys_stat(long path, long st, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    if (!user_ok(st, (long)sizeof(struct tsukasa_stat), 1)) return -EFAULT;
    vfs_stat_t kst;
    int r = vfs_stat((const char *)(uintptr_t)path, &kst);
    if (r != 0)
        return (r < -1) ? (long)r : -ENOENT;
    return copy_stat_to_user(st, &kst);
}

static long sys_fstat(long fd, long st, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_ok(st, (long)sizeof(struct tsukasa_stat), 1)) return -EFAULT;
    vfs_stat_t kst;
    int r = vfs_fstat((int)fd, &kst);
    if (r != 0)
        return (r < -1) ? (long)r : -EBADF;
    return copy_stat_to_user(st, &kst);
}

static long sys_lstat(long path, long st, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    if (!user_ok(st, (long)sizeof(struct tsukasa_stat), 1)) return -EFAULT;
    vfs_stat_t kst;
    int r = vfs_lstat((const char *)(uintptr_t)path, &kst);
    if (r != 0)
        return (r < -1) ? (long)r : -ENOENT;
    return copy_stat_to_user(st, &kst);
}

/* Linux x86_64 newfstatat(2) output layout used by mlibc. */
typedef struct linux_x86_64_stat {
    uint64_t st_dev;
    uint64_t st_ino;
    uint64_t st_nlink;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t pad0;
    uint64_t st_rdev;
    int64_t st_size;
    int64_t st_blksize;
    int64_t st_blocks;
    struct { int64_t tv_sec; int64_t tv_nsec; } st_atim;
    struct { int64_t tv_sec; int64_t tv_nsec; } st_mtim;
    struct { int64_t tv_sec; int64_t tv_nsec; } st_ctim;
    int64_t unused[3];
} linux_x86_64_stat_t;

_Static_assert(sizeof(linux_x86_64_stat_t) == 144, "Linux x86_64 stat ABI size");
_Static_assert(offsetof(linux_x86_64_stat_t, st_mode) == 24, "Linux stat st_mode offset");
_Static_assert(offsetof(linux_x86_64_stat_t, st_rdev) == 40, "Linux stat st_rdev offset");
_Static_assert(offsetof(linux_x86_64_stat_t, st_atim) == 72, "Linux stat st_atim offset");
_Static_assert(offsetof(linux_x86_64_stat_t, unused) == 120, "Linux stat unused offset");

#define TSK_AT_FDCWD             (-100L)
#define TSK_AT_SYMLINK_NOFOLLOW  0x100L
#define TSK_AT_EMPTY_PATH        0x1000L

static long copy_linux_stat_to_user(long st_ptr, const vfs_stat_t *kst)
{
    linux_x86_64_stat_t out = {0};
    uint8_t *dst = (uint8_t *)(uintptr_t)st_ptr;
    const uint8_t *src = (const uint8_t *)&out;

    out.st_dev = kst->st_dev;
    out.st_ino = kst->st_ino;
    out.st_nlink = kst->st_nlink;
    out.st_mode = kst->st_mode;
    out.st_uid = kst->st_uid;
    out.st_gid = kst->st_gid;
    out.st_rdev = kst->st_rdev;
    out.st_size = (int64_t)kst->st_size;
    out.st_blksize = (int64_t)kst->st_blksize;
    out.st_blocks = (int64_t)kst->st_blocks;
    out.st_atim.tv_sec = kst->st_atime;
    out.st_mtim.tv_sec = kst->st_mtime;
    out.st_ctim.tv_sec = kst->st_ctime;

    for (size_t i = 0; i < sizeof(out); i++)
        dst[i] = src[i];
    return 0;
}

#define TSK_UTIME_NOW  ((1L << 30) - 1)
#define TSK_UTIME_OMIT ((1L << 30) - 2)

static long sys_utimensat(long dirfd, long path, long times, long flags, long a5, long a6)
{
    (void)a5;
    (void)a6;
    struct tsk_timespec ts[2] = {{0, TSK_UTIME_NOW}, {0, TSK_UTIME_NOW}};
    if (times) {
        if (!user_ok(times, sizeof(ts), 0))
            return -EFAULT;
        k_memcpy(ts, (const void *)(uintptr_t)times, sizeof(ts));
        for (int i = 0; i < 2; i++) {
            int64_t ns = ts[i].tv_nsec;
            if (ns != TSK_UTIME_NOW && ns != TSK_UTIME_OMIT &&
                (ns < 0 || ns >= 1000000000))
                return -EINVAL;
        }
        /* Linux short-circuits before any pathname or descriptor lookup. */
        if (ts[0].tv_nsec == TSK_UTIME_OMIT && ts[1].tv_nsec == TSK_UTIME_OMIT)
            return 0;
    }

    int fd = (int)(uint32_t)dirfd;
    char name[VFS_PATH_MAX];
    if (flags & ~(TSK_AT_SYMLINK_NOFOLLOW | TSK_AT_EMPTY_PATH))
        return -EINVAL;
    if (path) {
        int rc = user_str_copy(path, name, sizeof(name));
        if (rc)
            return rc;
        if (!name[0] && !(flags & TSK_AT_EMPTY_PATH))
            return -ENOENT;
    } else if (fd == TSK_AT_FDCWD) {
        return -EFAULT;
    } else if (flags) {
        return -EINVAL;
    }

    /* Valid fractions round down to the VFS second. Never multiply an
     * arbitrary user-supplied second count into a narrower ns range. */
    int64_t now = time_realtime_ns() / 1000000000LL;
    vfs_times_t update = {
        .atime = ts[0].tv_nsec == TSK_UTIME_NOW ? now : ts[0].tv_sec,
        .mtime = ts[1].tv_nsec == TSK_UTIME_NOW ? now : ts[1].tv_sec,
        .ctime = now,
        .omit_atime = ts[0].tv_nsec == TSK_UTIME_OMIT,
        .omit_mtime = ts[1].tv_nsec == TSK_UTIME_OMIT,
        .both_now = ts[0].tv_nsec == TSK_UTIME_NOW && ts[1].tv_nsec == TSK_UTIME_NOW,
    };
    return vfs_utimensat(fd, path ? name : NULL, !(flags & TSK_AT_SYMLINK_NOFOLLOW), &update);
}

static long sys_newfstatat(long dirfd, long path, long st, long flags,
                           long a5, long a6)
{
    (void)a5;
    (void)a6;

    if (flags & ~(TSK_AT_SYMLINK_NOFOLLOW | TSK_AT_EMPTY_PATH))
        return -EINVAL;
    if (!user_ok(st, (long)sizeof(linux_x86_64_stat_t), 1))
        return -EFAULT;

    int kdirfd = (int)(uint32_t)dirfd;
    char user_path[VFS_PATH_MAX] = {0};
    if (path) {
        int result = user_str_copy(path, user_path, sizeof(user_path));
        if (result != 0)
            return result;
    } else if (!(flags & TSK_AT_EMPTY_PATH)) {
        return -EFAULT;
    }

    vfs_stat_t kst = {0};
    int rc;
    if (!user_path[0]) {
        if (!(flags & TSK_AT_EMPTY_PATH))
            return -ENOENT;
        if (kdirfd == TSK_AT_FDCWD)
            rc = vfs_stat(".", &kst);
        else if (kdirfd < 0 || kdirfd >= PROCESS_MAX_OPEN_FILES)
            return -EBADF;
        else
            rc = vfs_fstat(kdirfd, &kst);
    } else {
        rc = vfs_fstatat(kdirfd, user_path, !(flags & TSK_AT_SYMLINK_NOFOLLOW), &kst);
    }

    if (rc != 0)
        return (rc < -1) ? (long)rc : -ENOENT;
    return copy_linux_stat_to_user(st, &kst);
}

static long sys_access(long path, long mode, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return (long)vfs_access((const char *)(uintptr_t)path, (int)mode);
}

static long sys_poll(long fds, long nfds, long timeout, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (nfds < 0 || nfds > 256) return -EINVAL;
    if (nfds > 0 && !user_ok(fds, nfds * (long)sizeof(struct tsukasa_pollfd), 1)) return -EFAULT;
    return mux_fs(FS_CMD_POLL, fds, nfds, timeout);
}

static long sys_select(long nfds, long rp, long wp, long ep, long tvp, long a6)
{
    (void)a6;
    if (nfds < 0 || nfds > 256)
        return -EINVAL;

    size_t set_bytes = (nfds > 0) ? ((size_t)nfds + 7) / 8 : 0;
    if (rp && set_bytes > 0 && !user_ok(rp, (long)set_bytes, 1)) return -EFAULT;
    if (wp && set_bytes > 0 && !user_ok(wp, (long)set_bytes, 1)) return -EFAULT;
    if (ep && set_bytes > 0 && !user_ok(ep, (long)set_bytes, 1)) return -EFAULT;

    int timeout_ms = -1;
    if (tvp) {
        if (!user_ok(tvp, (long)sizeof(struct timeval), 0))
            return -EFAULT;
        const struct timeval *tv = (const struct timeval *)(uintptr_t)tvp;
        if (tv->tv_sec < 0 || tv->tv_usec < 0 || tv->tv_usec >= 1000000)
            return -EINVAL;
        int64_t ms = (int64_t)tv->tv_sec * 1000LL + (tv->tv_usec + 999) / 1000;
        if (ms > 0x7FFFFFFF)
            timeout_ms = 0x7FFFFFFF;
        else
            timeout_ms = (int)ms;
    }

    if (nfds == 0) {
        int r = vfs_poll(NULL, 0, timeout_ms);
        return (r < 0) ? r : 0;
    }

    uint8_t in_r[32] = {0}, in_w[32] = {0}, in_e[32] = {0};
    uint8_t out_r[32] = {0}, out_w[32] = {0}, out_e[32] = {0};

    if (rp) {
        const uint8_t *src = (const uint8_t *)(uintptr_t)rp;
        for (size_t i = 0; i < set_bytes; i++) in_r[i] = src[i];
    }
    if (wp) {
        const uint8_t *src = (const uint8_t *)(uintptr_t)wp;
        for (size_t i = 0; i < set_bytes; i++) in_w[i] = src[i];
    }
    if (ep) {
        const uint8_t *src = (const uint8_t *)(uintptr_t)ep;
        for (size_t i = 0; i < set_bytes; i++) in_e[i] = src[i];
    }

    vfs_pollfd_t pfds[256];
    size_t count = 0;
    for (int fd = 0; fd < nfds; fd++) {
        int r_bit = rp && (in_r[fd / 8] & (1U << (fd % 8)));
        int w_bit = wp && (in_w[fd / 8] & (1U << (fd % 8)));
        int e_bit = ep && (in_e[fd / 8] & (1U << (fd % 8)));
        if (r_bit || w_bit || e_bit) {
            pfds[count].fd = fd;
            pfds[count].events = 0;
            if (r_bit) pfds[count].events |= VFS_POLLIN;
            if (w_bit) pfds[count].events |= VFS_POLLOUT;
            if (e_bit) pfds[count].events |= VFS_POLLERR | VFS_POLLHUP;
            pfds[count].revents = 0;
            count++;
        }
    }

    int ret = vfs_poll(pfds, count, timeout_ms);
    if (ret < 0)
        return ret;

    int total_ready = 0;
    for (size_t i = 0; i < count; i++) {
        int fd = pfds[i].fd;
        int16_t rev = pfds[i].revents;
        if (rp && (in_r[fd / 8] & (1U << (fd % 8))) && (rev & (VFS_POLLIN | VFS_POLLERR | VFS_POLLHUP))) {
            out_r[fd / 8] |= (1U << (fd % 8));
            total_ready++;
        }
        if (wp && (in_w[fd / 8] & (1U << (fd % 8))) && (rev & (VFS_POLLOUT | VFS_POLLERR | VFS_POLLHUP))) {
            out_w[fd / 8] |= (1U << (fd % 8));
            total_ready++;
        }
        if (ep && (in_e[fd / 8] & (1U << (fd % 8))) && (rev & (VFS_POLLERR | VFS_POLLHUP))) {
            out_e[fd / 8] |= (1U << (fd % 8));
            total_ready++;
        }
    }

    if (rp) {
        uint8_t *dst = (uint8_t *)(uintptr_t)rp;
        for (size_t i = 0; i < set_bytes; i++) dst[i] = out_r[i];
    }
    if (wp) {
        uint8_t *dst = (uint8_t *)(uintptr_t)wp;
        for (size_t i = 0; i < set_bytes; i++) dst[i] = out_w[i];
    }
    if (ep) {
        uint8_t *dst = (uint8_t *)(uintptr_t)ep;
        for (size_t i = 0; i < set_bytes; i++) dst[i] = out_e[i];
    }

    return total_ready;
}

static long sys_epoll_create1(long flags, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (flags & ~EPOLL_CLOEXEC)
        return -EINVAL;
    int fd = vfs_epoll_create1((int)flags);
    return (long)fd;
}

static long sys_epoll_ctl(long epfd, long op, long fd, long event_ptr, long a5, long a6)
{
    (void)a5; (void)a6;
    uint32_t events = 0;
    uint64_t data = 0;
    if (op == EPOLL_CTL_ADD || op == EPOLL_CTL_MOD) {
        if (!event_ptr)
            return -EFAULT;
        if (!user_ok(event_ptr, (long)sizeof(epoll_event_t), 0))
            return -EFAULT;
        const epoll_event_t *ev = (const epoll_event_t *)(uintptr_t)event_ptr;
        events = ev->events;
        data = ev->data.u64;
    }
    int r = vfs_epoll_ctl((int)epfd, (int)op, (int)fd, events, data);
    return (long)r;
}

static long sys_epoll_wait(long epfd, long events_ptr, long maxevents, long timeout, long a5, long a6)
{
    (void)a5; (void)a6;
    if (maxevents <= 0 || maxevents > 256)
        return -EINVAL;
    if (!events_ptr)
        return -EFAULT;
    if (!user_ok(events_ptr, maxevents * (long)sizeof(epoll_event_t), 1))
        return -EFAULT;
    int r = vfs_epoll_wait((int)epfd, (epoll_event_t *)(uintptr_t)events_ptr, (int)maxevents, (int)timeout);
    return (long)r;
}

static long sys_lseek(long fd, long off, long whence, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_SEEK, fd, off, whence);
}

static long sys_mmap(long addr, long length, long prot, long flags, long fd, long off)
{
    vfs_mmap_request_t req;
    req.addr = (void *)(uintptr_t)addr;
    req.length = (size_t)length;
    req.prot = (int)prot;
    req.flags = (int)flags;
    req.fd = (int)fd;
    req.offset = (size_t)off;
    return ret_errno(syscall_handler(SYS_FS, FS_CMD_MMAP, (uintptr_t)&req, 0, 0, 0));
}

static long sys_munmap(long addr, long length, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_MUNMAP, addr, length, 0);
}

static long sys_msync(long addr, long length, long flags, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    return (long)vfs_msync((void *)(uintptr_t)addr, (size_t)length, (int)flags);
}

static long sys_mprotect(long addr, long length, long prot, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    process_t *cur = process_current();
    vm_space_t *vs = process_vm_space(cur);
    if (!cur || !vs || !vs->owns_pml4)
        return -ENOMEM;
    if (addr == 0 || !paging_is_page_aligned_uintptr((uintptr_t)addr))
        return -EINVAL;
    if (length < 0)
        return -EINVAL;
    if (length == 0)
        return 0;
    if ((prot & ~(VFS_PROT_READ | VFS_PROT_WRITE | VFS_PROT_EXEC)) != 0)
        return -EINVAL;

    uintptr_t page_mask = (uintptr_t)PAGE_SIZE - 1;
    size_t ulen = (size_t)length;
    if (ulen > SIZE_MAX - page_mask)
        return -ENOMEM;
    size_t span = (ulen + page_mask) & ~page_mask;
    if (!paging_range_is_user((uintptr_t)addr, span))
        return -ENOMEM;

    uint32_t vma_prot = 0;
    if (prot & VFS_PROT_READ)  vma_prot |= VMA_PROT_READ;
    if (prot & VFS_PROT_WRITE) vma_prot |= VMA_PROT_WRITE;
    if (prot & VFS_PROT_EXEC)  vma_prot |= VMA_PROT_EXEC;

    vm_space_mmap_write_lock(vs);
    int rc = vma_protect_range(vs, (uintptr_t)addr, span, vma_prot);
    vm_space_mmap_write_unlock(vs);
    return (long)rc;
}

static long sys_brk(long addr, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *cur = process_current();
    vm_space_t *vs = process_vm_space(cur);
    if (!cur || !vs || !vs->owns_pml4)
        return -ENOMEM;

    uintptr_t cur_brk = 0;
    (void)vm_space_brk(vs, (uintptr_t)addr, &cur_brk);
    return (long)cur_brk;
}

static long sys_ioctl(long fd, long req, long arg, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    switch ((unsigned long)req) {
    case VFS_FBIOGET_VSCREENINFO:
        if (!user_ok(arg, (long)sizeof(vfs_fb_var_screeninfo_t), 1))
            return -EFAULT;
        break;
    case VFS_FBIOGET_FSCREENINFO:
        if (!user_ok(arg, (long)sizeof(vfs_fb_fix_screeninfo_t), 1))
            return -EFAULT;
        break;
    case 0x1268UL: /* BLKSSZGET */
        if (!user_ok(arg, (long)sizeof(int), 1))
            return -EFAULT;
        break;
    case 0x80081272UL: /* BLKGETSIZE64 */
        if (!user_ok(arg, (long)sizeof(uint64_t), 1))
            return -EFAULT;
        break;
    case VFS_TCGETS:
        if (!user_ok(arg, (long)sizeof(struct tsk_termios), 1))
            return -EFAULT;
        break;
    case VFS_TCSETS:
    case VFS_TCSETSW:
    case VFS_TCSETSF:
        if (!user_ok(arg, (long)sizeof(struct tsk_termios), 0))
            return -EFAULT;
        break;
    case VFS_TIOCGPGRP:
    case VFS_FIONREAD:
    case VFS_KDGETMODE:
        if (!user_ok(arg, (long)sizeof(int), 1))
            return -EFAULT;
        break;
    case VFS_TIOCSPGRP:
    case VFS_TIOCSPTLCK:
        if (!user_ok(arg, (long)sizeof(int), 0))
            return -EFAULT;
        break;
    case VFS_KDSETMODE:
        if ((uintptr_t)arg > 0xFFFFu && !user_ok(arg, (long)sizeof(int), 0))
            return -EFAULT;
        break;
    case VFS_TIOCGWINSZ:
        if (!user_ok(arg, (long)sizeof(struct tsk_winsize), 1))
            return -EFAULT;
        break;
    case VFS_TIOCSWINSZ:
        if (!user_ok(arg, (long)sizeof(struct tsk_winsize), 0))
            return -EFAULT;
        break;
    case VFS_TIOCGPTN:
        if (!user_ok(arg, (long)sizeof(unsigned int), 1))
            return -EFAULT;
        break;
    case VFS_VT_GETSTATE:
        if (!user_ok(arg, (long)sizeof(struct vfs_vt_stat), 1))
            return -EFAULT;
        break;
    default:
        break;
    }
    return (long)vfs_ioctl((int)fd, (unsigned long)req, (void *)(uintptr_t)arg);
}

static long sys_pipe(long fds, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_ok(fds, 2 * (long)sizeof(int), 1)) return -EFAULT;
    return mux_fs(FS_CMD_PIPE, fds, 0, 0);
}

static long sys_sched_yield(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_yield();
    return 0;
}

static long sys_dup(long fd, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_DUP, fd, 0, 0);
}

static long sys_dup2(long oldfd, long newfd, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_DUP2, oldfd, newfd, 0);
}

static long sys_nanosleep(long ms, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (ms < 0)
        return -EINVAL;
    if (ms == 0)
        return 0;
    return process_sleep_ms((uint64_t)ms);
}

static long sys_getpid(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *cur = process_current();
    if (!cur)
        return -1;
    return (long)(cur->tgid ? cur->tgid : cur->pid);
}

static long sys_gettid(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_current_pid();
}

static long sys_clone(long flags, long child_stack, long ptid, long ctid, long tls, long a6)
{
    (void)a6;
    if ((flags & PROCESS_CLONE_PARENT_SETTID) &&
        (!ptid || !user_ok(ptid, (long)sizeof(int), 1)))
        return -EFAULT;
    if ((flags & (PROCESS_CLONE_CHILD_SETTID | PROCESS_CLONE_CHILD_CLEARTID)) &&
        (!ctid || !user_ok(ctid, (long)sizeof(int), 1)))
        return -EFAULT;
    syscall_frame_t *sf = process_current_syscall_frame();
    if (!sf)
        return -ENOSYS;
    return (long)process_clone_current(sf,
                                       (uint64_t)flags,
                                       (uint64_t)child_stack,
                                       (int *)(uintptr_t)ptid,
                                       (int *)(uintptr_t)ctid,
                                       (uint64_t)tls);
}

static long sys_arch_prctl(long code, long addr, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (code == PROCESS_ARCH_GET_FS || code == PROCESS_ARCH_GET_GS) {
        if (!addr || !user_ok(addr, (long)sizeof(uint64_t), 1))
            return -EFAULT;
    }
    return process_arch_prctl((int)code, (uint64_t)addr);
}

static long sys_set_tid_address(long tidptr, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return process_set_tid_address((int *)(uintptr_t)tidptr);
}

static long sys_exit_group(long code, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_exit_group((int)code);
    return 0;
}

static long sys_getppid(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *cur = process_current();
    return cur ? (long)cur->ppid : 0;
}

static long sys_exit(long code, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_exit((int)code);
    return 0;
}

static long sys_wait4(long pid, long status, long options, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (status && !user_ok(status, (long)sizeof(int), 1)) return -EFAULT;
    return (long)process_waitpid(process_current_pid(), (int)pid, (int)options,
                                 (int *)(uintptr_t)status);
}

static int validate_user_strv(long arr_ptr, int max_items)
{
    if (!arr_ptr)
        return 1;
    uintptr_t cur = (uintptr_t)arr_ptr;
    for (int i = 0; i <= max_items; i++) {
        if (!user_ok((long)cur, (long)sizeof(uintptr_t), 0))
            return 0;
        uintptr_t elem = *(const uintptr_t *)cur;
        if (elem == 0)
            return 1;
        if (i == max_items)
            return 0;
        if (!user_str_ok_len((long)elem, 4096))
            return 0;
        cur += sizeof(uintptr_t);
    }
    return 0;
}

static long sys_fork(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    syscall_frame_t *sf = process_current_syscall_frame();
    if (!sf)
        return -ENOSYS;
    return (long)process_fork_current(sf);
}

static long sys_execve(long path, long argv, long envp, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path))
        return -EFAULT;
    if (!validate_user_strv(argv, 64))
        return -EFAULT;
    if (!validate_user_strv(envp, 64))
        return -EFAULT;
    syscall_frame_t *sf = process_current_syscall_frame();
    if (!sf)
        return -ENOSYS;
    return (long)elf64_execve_current((const char *)(uintptr_t)path,
                                      (char *const *)(uintptr_t)argv,
                                      (char *const *)(uintptr_t)envp,
                                      sf);
}

static long sys_kill(long pid, long sig, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_kill_posix((int)pid, (int)sig);
}

static long sys_setpgid(long pid, long pgid, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_setpgid((int)pid, (int)pgid);
}

static long sys_getpgrp(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_getpgrp();
}

static long sys_setsid(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_setsid();
}

static long sys_getpgid(long pid, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_getpgid_posix((int)pid);
}

static long sys_getsid(long pid, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_getsid((int)pid);
}

static long sys_fcntl(long fd, long cmd, long arg, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_FCNTL, fd, cmd, arg);
}

static long sys_uname(long buf, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    struct utsname {
        char sysname[65], nodename[65], release[65];
        char version[65], machine[65], domainname[65];
    };
    _Static_assert(sizeof(struct utsname) == 6 * 65, "x86_64 uname ABI");
    static const struct utsname identity = {
        .sysname = "Tsukasa",
        .nodename = "localhost",
        .release = "1.0",
        .version = "Tsukasa 1.0-alpha",
        .machine = "x86_64",
    };
    if (!user_ok(buf, sizeof(identity), 1))
        return -EFAULT;
    *(struct utsname *)(uintptr_t)buf = identity;
    return 0;
}

static long sys_getcwd(long buf, long size, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_ok(buf, size, 1)) return -EFAULT;
    return mux_fs(FS_CMD_GETCWD, buf, size, 0);
}

static long sys_chdir(long path, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return mux_fs(FS_CMD_CHDIR, path, 0, 0);
}

static long sys_rename(long oldpath, long newpath, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(oldpath) || !user_str_ok(newpath)) return -EFAULT;
    return mux_fs(FS_CMD_RENAME, oldpath, newpath, 0);
}

static long sys_mkdir(long path, long mode, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return mux_fs(FS_CMD_MKDIR, path, mode, 0);
}

static long sys_rmdir(long path, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return mux_fs(FS_CMD_RMDIR, path, 0, 0);
}

static long sys_unlink(long path, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return mux_fs(FS_CMD_UNLINK, path, 0, 0);
}

static long sys_flock(long fd, long op, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)vfs_flock((int)fd, (int)op);
}

static long sys_truncate(long path, long length, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    if (length < 0) return -EINVAL;
    return (long)vfs_truncate((const char *)(uintptr_t)path, (size_t)length);
}

static long sys_ftruncate(long fd, long length, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (length < 0) return -EINVAL;
    return (long)vfs_ftruncate((int)fd, (size_t)length);
}

static long sys_symlink(long target, long linkpath, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(target) || !user_str_ok(linkpath)) return -EFAULT;
    return (long)vfs_symlink((const char *)(uintptr_t)target,
                             (const char *)(uintptr_t)linkpath);
}

static long sys_readlinkat(long dirfd, long path, long buf, long bufsiz,
                           long a5, long a6)
{
    (void)a5; (void)a6;
    char name[VFS_PATH_MAX], target[VFS_PATH_MAX];
    int fd = (int)(uint32_t)dirfd;
    int size = (int)(uint32_t)bufsiz;
    if (size <= 0)
        return -EINVAL;
    int rc = user_str_copy(path, name, sizeof(name));
    if (rc != 0)
        return rc;
    if (!user_ok(buf, size, 1))
        return -EFAULT;

    /* Backends may append a terminator. Only copy the link bytes to userland. */
    size_t cap = (size_t)size < sizeof(target) ? (size_t)size : sizeof(target);
    rc = vfs_readlinkat(fd, name, target, cap);
    if (rc <= 0)
        return rc;
    if ((size_t)rc > cap)
        return -EIO;
    if ((size_t)rc == cap && cap < (size_t)size)
        return -ENAMETOOLONG;
    if (!user_ok(buf, rc, 1))
        return -EFAULT;
    k_memcpy((void *)(uintptr_t)buf, target, (size_t)rc);
    return rc;
}

static long sys_readlink(long path, long buf, long bufsiz, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    return sys_readlinkat(TSK_AT_FDCWD, path, buf, bufsiz, 0, 0);
}

static long sys_chmod(long path, long mode, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return (long)vfs_chmod((const char *)(uintptr_t)path, (uint32_t)mode);
}

static long sys_fchmod(long fd, long mode, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)vfs_fchmod((int)fd, (uint32_t)mode);
}

static long sys_chown(long path, long uid, long gid, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    return (long)vfs_chown((const char *)(uintptr_t)path, (uint32_t)uid, (uint32_t)gid);
}

static long sys_fchown(long fd, long uid, long gid, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    return (long)vfs_fchown((int)fd, (uint32_t)uid, (uint32_t)gid);
}

static long sys_umask(long mask, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)vfs_umask((uint32_t)mask);
}

static long sys_mount(long source, long target, long fstype, long flags, long data, long a6)
{
    (void)data; (void)a6;
    if (source && !user_str_ok(source)) return -EFAULT;
    if (!user_str_ok(target) || !user_str_ok(fstype)) return -EFAULT;
    return (long)vfs_mount((const char *)(uintptr_t)source,
                           (const char *)(uintptr_t)target,
                           (const char *)(uintptr_t)fstype,
                           (unsigned long)flags);
}

static long sys_umount2(long target, long flags, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(target)) return -EFAULT;
    return (long)vfs_umount2((const char *)(uintptr_t)target, (int)flags);
}

static long sys_getdents64(long fd, long dirp, long count, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (count <= 0) return -EINVAL;
    if (!user_ok(dirp, count, 1)) return -EFAULT;
    return vfs_getdents64((int)fd, (void *)(uintptr_t)dirp, (size_t)count);
}

static int is_leap_year(int year)
{
    if ((year % 4) != 0) return 0;
    if ((year % 100) != 0) return 1;
    return (year % 400) == 0;
}

static int month_days(int year, int month)
{
    static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (month == 2)
        return is_leap_year(year) ? 29 : 28;
    if (month < 1 || month > 12)
        return 30;
    return days[month - 1];
}

static long sys_time(long tloc, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    struct tsukasa_time rt;
    long r = mux_sys(SYSTEM_CMD_TIME_GET, (long)(uintptr_t)&rt, 0, 0);
    if (r != 0)
        return -EINVAL;

    int64_t days = 0;
    for (int y = 1970; y < (int)rt.year; y++)
        days += is_leap_year(y) ? 366 : 365;
    for (int m = 1; m < (int)rt.month; m++)
        days += month_days((int)rt.year, m);
    days += (int64_t)rt.day - 1;

    int64_t epoch = days * 86400;
    epoch += (int64_t)rt.hour * 3600;
    epoch += (int64_t)rt.min * 60;
    epoch += (int64_t)rt.sec;

    if (tloc) {
        if (!user_ok(tloc, (long)sizeof(int64_t), 1))
            return -EFAULT;
        *(int64_t *)(uintptr_t)tloc = epoch;
    }
    return (long)epoch;
}

static long sys_clock_gettime(long clk_id, long tp_ptr, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!tp_ptr || !user_ok(tp_ptr, (long)sizeof(struct tsk_timespec), 1))
        return -EFAULT;
    struct tsk_timespec *tp = (struct tsk_timespec *)(uintptr_t)tp_ptr;
    if (clk_id == TSK_CLOCK_MONOTONIC || clk_id == TSK_CLOCK_MONOTONIC_RAW ||
        clk_id == TSK_CLOCK_BOOTTIME) {
        uint64_t ns = time_monotonic_ns();
        tp->tv_sec = (int64_t)(ns / 1000000000ULL);
        tp->tv_nsec = (int64_t)(ns % 1000000000ULL);
        return 0;
    }
    if (clk_id == TSK_CLOCK_REALTIME) {
        int64_t ns = time_realtime_ns();
        if (ns < 0)
            ns = 0;
        tp->tv_sec = ns / 1000000000LL;
        tp->tv_nsec = ns % 1000000000LL;
        return 0;
    }
    return -EINVAL;
}

static long sys_clock_getres(long clk_id, long res_ptr, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    uint64_t res = time_clock_res_ns((int)clk_id);
    if (res == 0)
        return -EINVAL;
    if (res_ptr) {
        if (!user_ok(res_ptr, (long)sizeof(struct tsk_timespec), 1))
            return -EFAULT;
        struct tsk_timespec *rp = (struct tsk_timespec *)(uintptr_t)res_ptr;
        rp->tv_sec = (int64_t)(res / 1000000000ULL);
        rp->tv_nsec = (int64_t)(res % 1000000000ULL);
    }
    return 0;
}

static long sys_clock_settime(long clk_id, long tp_ptr, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (clk_id != TSK_CLOCK_REALTIME)
        return -EINVAL;
    if (!tp_ptr || !user_ok(tp_ptr, (long)sizeof(struct tsk_timespec), 0))
        return -EFAULT;
    const struct tsk_timespec *tp = (const struct tsk_timespec *)(uintptr_t)tp_ptr;
    if (tp->tv_sec < 0 || tp->tv_nsec < 0 || tp->tv_nsec >= 1000000000L)
        return -EINVAL;
    int64_t ns = tp->tv_sec * 1000000000LL + tp->tv_nsec;
    return (time_set_realtime_ns(ns) == 0) ? 0 : -EINVAL;
}

static long sys_timerfd_create(long clockid, long flags, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)vfs_timerfd_create((int)clockid, (int)flags);
}

static long sys_timerfd_settime(long fd, long flags, long new_ptr, long old_ptr, long a5, long a6)
{
    (void)a5; (void)a6;
    if (!new_ptr || !user_ok(new_ptr, (long)sizeof(struct tsk_itimerspec), 0))
        return -EFAULT;
    if (old_ptr && !user_ok(old_ptr, (long)sizeof(struct tsk_itimerspec), 1))
        return -EFAULT;
    return (long)vfs_timerfd_settime((int)fd, (int)flags,
                                     (const struct tsk_itimerspec *)(uintptr_t)new_ptr,
                                     (struct tsk_itimerspec *)(uintptr_t)old_ptr);
}

static long sys_timerfd_gettime(long fd, long cur_ptr, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (!cur_ptr || !user_ok(cur_ptr, (long)sizeof(struct tsk_itimerspec), 1))
        return -EFAULT;
    return (long)vfs_timerfd_gettime((int)fd,
                                     (struct tsk_itimerspec *)(uintptr_t)cur_ptr);
}

static long sys_fsync(long fd, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)vfs_sync_fd((int)fd);
}

static long sys_sync(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    vfs_sync_all();
    return 0;
}

static long sys_reboot(long magic1, long magic2, long cmd, long a4, long a5, long a6)
{
    (void)magic1; (void)magic2; (void)a4; (void)a5; (void)a6;
    if (cmd == 0x4321fedc || cmd == 1) {
        vfs_shutdown();
        acpi_power_off();
    } else if (cmd == 0x01234567 || cmd == 2) {
        vfs_shutdown();
        k_reboot();
    }
    return 0;
}



static long sys_rt_sigaction(long sig, long act, long oldact, long sigsetsize, long a5, long a6)
{
    (void)a5; (void)a6;
    if (sigsetsize != 0 && sigsetsize != (long)sizeof(uint64_t))
        return -EINVAL;
    if (act && !user_ok(act, (long)sizeof(struct tsukasa_sigaction), 0))
        return -EFAULT;
    if (oldact && !user_ok(oldact, (long)sizeof(struct tsukasa_sigaction), 1))
        return -EFAULT;
    return (long)process_sigaction(process_current_pid(), (int)sig,
                                   (const struct tsukasa_sigaction *)(uintptr_t)act,
                                   (struct tsukasa_sigaction *)(uintptr_t)oldact);
}

static long sys_rt_sigprocmask(long how, long set, long oldset, long sigsetsize, long a5, long a6)
{
    uint64_t kset = 0;
    (void)a5; (void)a6;
    if (sigsetsize != 0 && sigsetsize != (long)sizeof(uint64_t))
        return -EINVAL;
    if (set) {
        if (!user_ok(set, (long)sizeof(uint64_t), 0))
            return -EFAULT;
        kset = *(const uint64_t *)(uintptr_t)set;
    }
    if (oldset && !user_ok(oldset, (long)sizeof(uint64_t), 1))
        return -EFAULT;
    if (!set) {
        uint64_t cur_mask = 0;
        int rc = process_signal_mask(process_current_pid(), 0 /* SIG_BLOCK */, 0, &cur_mask);
        if (rc == 0 && oldset)
            *(uint64_t *)(uintptr_t)oldset = cur_mask;
        return (long)rc;
    }
    return (long)process_signal_mask(process_current_pid(), (int)how, kset,
                                     (uint64_t *)(uintptr_t)oldset);
}

static long sys_rt_sigreturn(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *cur = process_current();
    if (!cur || !cur->active_syscall_regs)
        return -EFAULT;
    return process_rt_sigreturn((syscall_regs_t *)cur->active_syscall_regs);
}

static long sys_rt_sigpending(long set, long sigsetsize, long a3, long a4, long a5, long a6)
{
    (void)a3; (void)a4; (void)a5; (void)a6;
    if (sigsetsize != 0 && sigsetsize != (long)sizeof(uint64_t))
        return -EINVAL;
    if (!user_ok(set, (long)sizeof(uint64_t), 1))
        return -EFAULT;
    return (long)process_signal_pending(process_current_pid(),
                                        (uint64_t *)(uintptr_t)set);
}

static long sys_list(long dir, long names, long max, long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!user_str_ok(dir)) return -EFAULT;
    if (max <= 0) return -EINVAL;
    if (!user_ok(names, max * (long)VFS_NAME_MAX, 1)) return -EFAULT;
    return mux_fs(FS_CMD_LIST, dir, names, max);
}

static long sys_fsize(long fd, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_SIZE, fd, 0, 0);
}

static long sys_ftell(long fd, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return mux_fs(FS_CMD_TELL, fd, 0, 0);
}

static long sys_exists(long path, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    struct tsukasa_stat st;
    if (!user_str_ok(path)) return -EFAULT;
    return (syscall_handler(SYS_FS, FS_CMD_STAT, (uintptr_t)path,
                            (uintptr_t)&st, 0, 0) == 0) ? 1 : 0;
}

static long sys_spawn(long path, long args, long envp, long flags, long a5, long a6)
{
    (void)envp; (void)flags; (void)a5; (void)a6;
    if (!user_str_ok(path)) return -EFAULT;
    if (args && !user_str_ok_len(args, 512)) return -EFAULT;
    return mux_sys(SYSTEM_CMD_SPAWN, path, args, 0);
}

static long sys_spawn_ex(long req_ptr, long a2, long a3, long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!user_ok(req_ptr, sizeof(struct tsukasa_spawn_request), 0))
        return -EFAULT;
    const struct tsukasa_spawn_request *req =
        (const struct tsukasa_spawn_request *)(uintptr_t)req_ptr;
    if (!user_str_ok((long)(uintptr_t)req->path))
        return -EFAULT;
    if (req->args && !user_str_ok_len((long)(uintptr_t)req->args, 512))
        return -EFAULT;
    return mux_sys(SYSTEM_CMD_SPAWN_EX, req_ptr, 0, 0);
}

#include "../include/socket_defs.h"

static long copy_unix_addr(long addr, long addrlen, char *out)
{
    const struct tsk_sockaddr_un *ua;
    long plen;

    if (addrlen < 3 || addrlen > (long)sizeof(struct tsk_sockaddr_un))
        return -EINVAL;
    if (!user_ok(addr, addrlen, 0))
        return -EFAULT;
    ua = (const struct tsk_sockaddr_un *)(uintptr_t)addr;
    if (ua->sun_family != TSK_AF_UNIX)
        return -EAFNOSUPPORT;
    plen = addrlen - 2;
    if (plen >= TSK_UNIX_PATH_MAX)
        plen = TSK_UNIX_PATH_MAX - 1;
    for (long i = 0; i < plen; i++)
        out[i] = ua->sun_path[i];
    out[plen] = '\0';
    if (out[0] == '\0')
        return -EINVAL;
    return 0;
}

static long sys_socket(long domain, long type, long protocol,
                       long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (domain != TSK_AF_UNIX)
        return -EAFNOSUPPORT;
    if (type != TSK_SOCK_STREAM || protocol != 0)
        return -EINVAL;
    return vfs_socket_create();
}

static long sys_bind(long fd, long addr, long addrlen,
                     long a4, long a5, long a6)
{
    char path[TSK_UNIX_PATH_MAX];
    long rc;
    (void)a4; (void)a5; (void)a6;
    rc = copy_unix_addr(addr, addrlen, path);
    if (rc != 0)
        return rc;
    return vfs_socket_bind((int)fd, path);
}

static long sys_listen(long fd, long backlog, long a3,
                       long a4, long a5, long a6)
{
    (void)backlog; (void)a3; (void)a4; (void)a5; (void)a6;
    /* Backlog is fixed at UNIX_BACKLOG kernel-side; the argument is accepted for API shape and ignored, like... */
    return vfs_socket_listen((int)fd);
}

static long sys_connect(long fd, long addr, long addrlen,
                        long a4, long a5, long a6)
{
    char path[TSK_UNIX_PATH_MAX];
    long rc;
    (void)a4; (void)a5; (void)a6;
    rc = copy_unix_addr(addr, addrlen, path);
    if (rc != 0)
        return rc;
    return vfs_socket_connect((int)fd, path);
}

static long sys_accept(long fd, long addr, long addrlen,
                       long a4, long a5, long a6)
{
    (void)a4; (void)a5; (void)a6;
    if (!addr)
        return vfs_socket_accept((int)fd);

    /* An unnamed UNIX peer has only a family, with no path terminator. */
    const uint16_t family = TSK_AF_UNIX;
    const uint32_t actual = sizeof(family);
    uint32_t capacity;
    if (!user_ok(addrlen, sizeof(capacity), 1))
        return -EFAULT;
    k_memcpy(&capacity, (const void *)(uintptr_t)addrlen, sizeof(capacity));
    uint32_t copied = capacity < actual ? capacity : actual;
    if (copied && !user_ok(addr, copied, 1))
        return -EFAULT;

    long ret = vfs_socket_accept((int)fd);
    if (ret < 0)
        return ret;
    /* accept may have blocked while another thread changed the mappings. */
    if (!user_ok(addrlen, sizeof(actual), 1) || (copied && !user_ok(addr, copied, 1))) {
        vfs_close((int)ret);
        return -EFAULT;
    }
    if (copied)
        k_memcpy((void *)(uintptr_t)addr, &family, copied);
    k_memcpy((void *)(uintptr_t)addrlen, &actual, sizeof(actual));
    return ret;
}

static long sys_sendto(long fd, long buf, long len, long flags,
                       long dest_addr, long addrlen)
{
    (void)flags; (void)dest_addr; (void)addrlen;
    if (len < 0)
        return -EINVAL;
    if (vfs_fd_has_mode((int)fd, VFS_MODE_WRITE) != 0)
        return -EBADF;
    if (len == 0)
        return 0;
    if (!user_ok(buf, len, 0))
        return -EFAULT;
    size_t wr = vfs_write((int)fd, (const void *)(uintptr_t)buf, (size_t)len);
    if ((long)wr < 0)
        return (long)wr;
    if (wr == 0 && len > 0)
        return -EPIPE;
    return (long)wr;
}

static long sys_recvfrom(long fd, long buf, long len, long flags,
                         long src_addr, long addrlen)
{
    (void)flags; (void)src_addr; (void)addrlen;
    if (len < 0)
        return -EINVAL;
    if (vfs_fd_has_mode((int)fd, VFS_MODE_READ) != 0)
        return -EBADF;
    if (len == 0)
        return 0;
    if (!user_ok(buf, len, 1))
        return -EFAULT;
    size_t rd = vfs_read((int)fd, (void *)(uintptr_t)buf, (size_t)len);
    return (long)rd;
}

static long sys_shm_create(long size, long a2, long a3,
                           long a4, long a5, long a6)
{
    int id;
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (size <= 0)
        return -EINVAL;
    id = shm_create((size_t)size);
    return (id < 0) ? -ENOMEM : (long)id;
}

static long sys_shm_attach(long id, long a2, long a3,
                           long a4, long a5, long a6)
{
    void *p;
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (id <= 0)
        return -EINVAL;
    p = shm_attach((int)id);
    return p ? (long)(uintptr_t)p : -ENOMEM;
}

static long sys_shm_detach(long addr, long a2, long a3,
                           long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    /* shm_detach only matches an attachment this process actually owns (keyed by pid + virt addr), so a bogus... */
    return (shm_detach((void *)(uintptr_t)addr) == 0) ? 0 : -EINVAL;
}

static long sys_shm_destroy(long id, long a2, long a3,
                            long a4, long a5, long a6)
{
    (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (id <= 0)
        return -EINVAL;
    return (shm_destroy((int)id) == 0) ? 0 : -EINVAL;
}

static long sys_ticks(long a1, long a2, long a3, long a4, long a5, long a6)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return (long)process_ticks();
}

static long sys_netcall(long cmd, long a1, long a2, long a3, long a4, long a5)
{
    (void)a5;
    switch (cmd) {
    case SYSTEM_CMD_NET_INIT:
    case SYSTEM_CMD_NET_IS_INIT:
    case SYSTEM_CMD_NET_HAS_IP:
    case SYSTEM_CMD_NET_DHCP:
    case SYSTEM_CMD_NET_TCP_CLOSE:
    case SYSTEM_CMD_NET_POLL:
        break;
    case SYSTEM_CMD_NET_GET_LINK:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_link_info), 1))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_GET_MAC:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_mac), 1))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_GET_IP:
    case SYSTEM_CMD_NET_GET_GATEWAY:
    case SYSTEM_CMD_NET_GET_DNS:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_ipv4), 1))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_GET_STATS:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_stats), 1))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_DNS_LOOKUP: {
        const struct tsukasa_net_dns_req *req =
            (const struct tsukasa_net_dns_req *)(uintptr_t)a1;
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_dns_req), 0))
            return -EFAULT;
        if (!user_str_ok((long)(uintptr_t)req->name))
            return -EFAULT;
        if (!user_ok((long)(uintptr_t)req->out_ip,
                     (long)sizeof(struct tsukasa_net_ipv4), 1))
            return -EFAULT;
        break;
    }
    case SYSTEM_CMD_NET_PING:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_ping_req), 0))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_TCP_CONNECT:
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_tcp_connect_req), 0))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_TCP_SEND:
        if (a2 > 0 && !user_ok(a1, a2, 0))
            return -EFAULT;
        break;
    case SYSTEM_CMD_NET_TCP_RECV: {
        const struct tsukasa_net_tcp_recv_req *req =
            (const struct tsukasa_net_tcp_recv_req *)(uintptr_t)a1;
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_tcp_recv_req), 0))
            return -EFAULT;
        if (req->max_len > 0 &&
            !user_ok((long)(uintptr_t)req->buffer, (long)req->max_len, 1))
            return -EFAULT;
        break;
    }
    case SYSTEM_CMD_NET_UDP_SEND: {
        const struct tsukasa_net_udp_send_req *req =
            (const struct tsukasa_net_udp_send_req *)(uintptr_t)a1;
        if (!user_ok(a1, (long)sizeof(struct tsukasa_net_udp_send_req), 0))
            return -EFAULT;
        if (req->length > 0 &&
            !user_ok((long)(uintptr_t)req->buffer, (long)req->length, 0))
            return -EFAULT;
        break;
    }
    default:
        return -EINVAL;
    }

    uintptr_t r = syscall_handler(SYS_SYSTEM, (uintptr_t)cmd, (uintptr_t)a1,
                                  (uintptr_t)a2, (uintptr_t)a3, (uintptr_t)a4);
    return (long)r;
}

static const syscall_fn_t syscall_table[SYSCALL_TABLE_SIZE] = {
    [0] = sys_read,
    [1] = sys_write,
    [2] = sys_open,
    [3] = sys_close,
    [4] = sys_stat,
    [5] = sys_fstat,
    [6] = sys_lstat,
    [7] = sys_poll,
    [8] = sys_lseek,
    [9] = sys_mmap,
    [10] = sys_mprotect,
    [11] = sys_munmap,
    [12] = sys_brk,
    [13] = sys_rt_sigaction,
    [14] = sys_rt_sigprocmask,
    [15] = sys_rt_sigreturn,
    [16] = sys_ioctl,
    [21] = sys_access,
    [22] = sys_pipe,
    [23] = sys_select,
    [24] = sys_sched_yield,
    [26] = sys_msync,
    [29] = sys_shm_create,
    [30] = sys_shm_attach,
    [31] = sys_shm_destroy,
    [32] = sys_dup,
    [33] = sys_dup2,
    [35] = sys_nanosleep,
    [39] = sys_getpid,
    [41] = sys_socket,
    [42] = sys_connect,
    [43] = sys_accept,
    [44] = sys_sendto,
    [45] = sys_recvfrom,
    [49] = sys_bind,
    [50] = sys_listen,
    [56] = sys_clone,
    [57] = sys_fork,
    [59] = sys_execve,
    [60] = sys_exit,
    [61] = sys_wait4,
    [62] = sys_kill,
    [63] = sys_uname,
    [67] = sys_shm_detach,
    [72] = sys_fcntl,
    [73] = sys_flock,
    [74] = sys_fsync,
    [76] = sys_truncate,
    [77] = sys_ftruncate,
    [79] = sys_getcwd,
    [80] = sys_chdir,
    [82] = sys_rename,
    [83] = sys_mkdir,
    [84] = sys_rmdir,
    [87] = sys_unlink,
    [88] = sys_symlink,
    [89] = sys_readlink,
    [90] = sys_chmod,
    [91] = sys_fchmod,
    [92] = sys_chown,
    [93] = sys_fchown,
    [95] = sys_umask,
    [109] = sys_setpgid,
    [110] = sys_getppid,
    [111] = sys_getpgrp,
    [112] = sys_setsid,
    [121] = sys_getpgid,
    [124] = sys_getsid,
    [127] = sys_rt_sigpending,
    [158] = sys_arch_prctl,
    [162] = sys_sync,
    [165] = sys_mount,
    [166] = sys_umount2,
    [169] = sys_reboot,
    [186] = sys_gettid,
    [201] = sys_time,
    [202] = sys_futex,
    [217] = sys_getdents64,
    [218] = sys_set_tid_address,
    [227] = sys_clock_settime,
    [228] = sys_clock_gettime,
    [229] = sys_clock_getres,
    [231] = sys_exit_group,
    [232] = sys_epoll_wait,
    [233] = sys_epoll_ctl,
    [257] = sys_openat,
    [262] = sys_newfstatat,
    [267] = sys_readlinkat,
    [280] = sys_utimensat,
    [283] = sys_timerfd_create,
    [286] = sys_timerfd_settime,
    [287] = sys_timerfd_gettime,
    [291] = sys_epoll_create1,
    [300] = sys_list,
    [301] = sys_fsize,
    [302] = sys_ftell,
    [303] = sys_exists,
    [310] = sys_shm_create,
    [311] = sys_shm_attach,
    [312] = sys_shm_detach,
    [313] = sys_shm_destroy,
    [317] = sys_spawn,
    [318] = sys_spawn_ex,
    [320] = sys_ticks,
    [330] = sys_netcall,
};

static volatile uint64_t g_ring3_syscall_if_on;
static volatile uint64_t g_ring3_syscall_if_off;

long syscall_dispatch(long nr, long a1, long a2, long a3, long a4, long a5, long a6)
{
    process_t *cur = process_current();
    vm_space_t *vs = process_vm_space(cur);
    if (vs && vs->owns_pml4) {
        uint64_t rf = 0;
        __asm__ volatile ("pushfq; popq %0" : "=r"(rf));
        if (rf & (1ULL << 9))
            __atomic_fetch_add(&g_ring3_syscall_if_on, 1ULL, __ATOMIC_RELAXED);
        else
            __atomic_fetch_add(&g_ring3_syscall_if_off, 1ULL, __ATOMIC_RELAXED);
    }
    if (nr < 0 || nr >= SYSCALL_TABLE_SIZE || !syscall_table[nr])
        return -ENOSYS;
    return syscall_table[nr](a1, a2, a3, a4, a5, a6);
}

int syscall_entry_dispatch(syscall_regs_t *regs)
{
    process_t *cur = process_current();
    void *prev_regs = NULL;
    int use_iretq = 0;
    long ret;

    if (cur) {
        prev_regs = cur->active_syscall_regs;
        cur->active_syscall_regs = regs;
        cur->sigreturn_pending_iretq = 0;
    }

    ret = syscall_dispatch((long)regs->rax, (long)regs->rdi, (long)regs->rsi,
                           (long)regs->rdx, (long)regs->r10, (long)regs->r8,
                           (long)regs->r9);

    if (cur) {
        cur->active_syscall_regs = prev_regs;
        use_iretq = cur->sigreturn_pending_iretq ? 1 : 0;
        cur->sigreturn_pending_iretq = 0;
    }

    regs->rax = (uint64_t)ret;
    signal_deliver_syscall_exit(regs, &use_iretq);
    return use_iretq;
}

/* Called from isr_x64_syscall (int 0x80, DPL=3). */
void syscall_gate_x64(interrupt_frame_t *f)
{
    f->rax = (uint64_t)syscall_dispatch((long)f->rax,
                                        (long)f->rdi, (long)f->rsi,
                                        (long)f->rdx, (long)f->r10,
                                        (long)f->r8, (long)f->r9);
}

#include "../loader/elf64.h"

static void selftest_dummy_irq_cb(uint8_t vec, void *ctx)
{
    (void)vec;
    (void)ctx;
}

static int is_wc_leaf_pte(uint64_t fl, size_t page_size)
{
    if ((fl & VMM_X64_PTE_PRESENT) == 0)
        return 0;
    if (fl & (VMM_X64_PTE_CACHE_DISABLE | VMM_X64_PTE_WRITE_THROUGH))
        return 0;
    if (page_size > (size_t)PAGE_SIZE)
        return (fl & VMM_X64_PDE_PS) != 0 && (fl & VMM_X64_PDE_PAT) != 0;
    return (fl & VMM_X64_PTE_PAT) != 0;
}

static void c01_test_entry(void)
{
    char kbuf[8];

    if (syscall_dispatch(999, 0, 0, 0, 0, 0, 0) == -ENOSYS)
        kprintf("[parity][C01] unknown nr -ENOSYS PASS\n");
    else
        kprintf("[parity][C01] unknown nr -ENOSYS FAIL\n");

    if (syscall_dispatch(1, 1, (long)(uintptr_t)kbuf, 2, 0, 0, 0) == -EFAULT)
        kprintf("[parity][C01] bad user ptr -EFAULT PASS\n");
    else
        kprintf("[parity][C01] bad user ptr -EFAULT FAIL\n");

    /* Test: poll with 0 fds and 50ms timeout blocks and returns 0 */
    uint64_t poll_t0 = pit_ticks_ms();
    int poll_r = vfs_poll(NULL, 0, 50);
    uint64_t poll_t1 = pit_ticks_ms();
    if (poll_r == 0 && (poll_t1 - poll_t0) >= 30)
        kprintf("[parity][C01] poll 0-fd timeout PASS\n");
    else
        kprintf("[parity][C01] poll 0-fd timeout FAIL (r=%d dt=%llu)\n",
                poll_r, (unsigned long long)(poll_t1 - poll_t0));

    /* Test: poll error cases (-EFAULT on NULL fds with nfds > 0, -EINVAL on nfds > 256) */
    int poll_efault = vfs_poll(NULL, 1, 10);
    int poll_einval = vfs_poll(NULL, 300, 10);
    if (poll_efault == -EFAULT && poll_einval == -EINVAL)
        kprintf("[parity][C01] poll error codes PASS\n");
    else
        kprintf("[parity][C01] poll error codes FAIL (efault=%d einval=%d)\n",
                poll_efault, poll_einval);

    /* Test: pipe + poll readiness */
    int pfd[2];
    if (vfs_pipe(pfd) == 0) {
        vfs_pollfd_t p_in = { .fd = pfd[0], .events = VFS_POLLIN, .revents = 0 };
        int r_empty = vfs_poll(&p_in, 1, 10);
        char ch = 'P';
        vfs_write(pfd[1], &ch, 1);
        int r_data = vfs_poll(&p_in, 1, 50);
        char out_ch = 0;
        vfs_read(pfd[0], &out_ch, 1);
        vfs_close(pfd[0]);
        vfs_close(pfd[1]);
        if (r_empty == 0 && r_data == 1 && (p_in.revents & VFS_POLLIN) && out_ch == 'P')
            kprintf("[parity][C01] poll pipe PASS\n");
        else
            kprintf("[parity][C01] poll pipe FAIL (empty=%d data=%d rev=0x%x)\n",
                    r_empty, r_data, (unsigned)p_in.revents);
    }

    /* Test: epoll round-trip (create, ctl-add, wait, close unregister) */
    if (vfs_pipe(pfd) == 0) {
        int epfd = vfs_epoll_create1(0);
        if (epfd >= 0) {
            int ctl_self = vfs_epoll_ctl(epfd, EPOLL_CTL_ADD, epfd, EPOLLIN, 0);
            int ctl_bad = vfs_epoll_ctl(999, EPOLL_CTL_ADD, pfd[0], EPOLLIN, 0);
            int ctl_add = vfs_epoll_ctl(epfd, EPOLL_CTL_ADD, pfd[0], EPOLLIN, 0x12345ULL);
            epoll_event_t out_ev[2];
            int w_empty = vfs_epoll_wait(epfd, out_ev, 2, 10);
            char c = 'E';
            vfs_write(pfd[1], &c, 1);
            int w_data = vfs_epoll_wait(epfd, out_ev, 2, 50);

            /* Test closing monitored fd: should be removed automatically */
            vfs_close(pfd[0]);
            int w_closed = vfs_epoll_wait(epfd, out_ev, 2, 0);

            vfs_close(epfd);
            vfs_close(pfd[1]);
            if (ctl_self == -EINVAL && ctl_bad == -EBADF && ctl_add == 0 &&
                w_empty == 0 && w_data == 1 && w_closed == 0 &&
                (out_ev[0].events & EPOLLIN) && out_ev[0].data.u64 == 0x12345ULL)
                kprintf("[parity][C01] epoll round-trip PASS\n");
            else
                kprintf("[parity][C01] epoll round-trip FAIL (self=%d bad=%d add=%d empty=%d data=%d closed=%d)\n",
                        ctl_self, ctl_bad, ctl_add, w_empty, w_data, w_closed);
        }
    }

    /* elf64_spawn is a single-slot handoff; retry while another spawn (e.g. */
    int pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn("/bin/hello.elf", "hello-elf");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[parity][C01] elf64 ring3 write FAIL (spawn)\n");
        process_exit(0);
    }
    int status = -1;
    /* wait_status packs the exit code in bits 8-15 (see process.c). */
    int code = (process_waitpid(process_current_pid(), pid, 0, &status) == pid)
                   ? ((status >> 8) & 0xFF) : -1;
    if (code == 42)
        kprintf("[parity][C01] elf64 ring3 write PASS code=%d\n", code);
    else
        kprintf("[parity][C01] elf64 ring3 write FAIL code=%d status=0x%x\n",
                code, (unsigned)status);

    pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn("/bin/hello_sc.elf", "hello-syscall");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[guide02] SYSCALL ring3 write FAIL (spawn)\n");
        process_exit(0);
    }
    status = -1;
    code = (process_waitpid(process_current_pid(), pid, 0, &status) == pid)
               ? ((status >> 8) & 0xFF) : -1;
    if (code == 42)
        kprintf("[guide02] SYSCALL/SYSRET ring3 write PASS code=%d\n", code);
    else
        kprintf("[guide02] SYSCALL/SYSRET ring3 write FAIL code=%d status=0x%x\n",
                code, (unsigned)status);

    pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn("/bin/hellosdk.elf", "hello-sdk");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[guide05] sdk hello FAIL (spawn)\n");
        process_exit(0);
    }
    status = -1;
    code = (process_waitpid(process_current_pid(), pid, 0, &status) == pid)
               ? ((status >> 8) & 0xFF) : -1;
    if (code == 42)
        kprintf("[guide05] sdk hello (crt0/main/argv) PASS code=%d\n", code);
    else
        kprintf("[guide05] sdk hello (crt0/main/argv) FAIL code=%d status=0x%x\n",
                code, (unsigned)status);

    pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn_cmdline("/bin/argvchk.elf",
                                  "argvchk alpha beta gamma", "argvchk");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[guide05] argv round-trip FAIL (spawn)\n");
        process_exit(0);
    }
    status = -1;
    code = (process_waitpid(process_current_pid(), pid, 0, &status) == pid)
               ? ((status >> 8) & 0xFF) : -1;
    if (code == 42)
        kprintf("[guide05] argv round-trip PASS code=%d\n", code);
    else
        kprintf("[guide05] argv round-trip FAIL code=%d status=0x%x\n",
                code, (unsigned)status);

    pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn("/bin/echo.elf", "echo-sdk");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[guide05] migrated echo FAIL (spawn)\n");
        process_exit(0);
    }
    status = -1;
    code = (process_waitpid(process_current_pid(), pid, 0, &status) == pid)
               ? ((status >> 8) & 0xFF) : -1;
    if (code == 0)
        kprintf("[guide05] migrated echo loads PASS code=%d\n", code);
    else
        kprintf("[guide05] migrated echo loads FAIL code=%d status=0x%x\n",
                code, (unsigned)status);

    {
        int ist_ok = (idt_get_gate_ist_x64(2u) == 1u &&
                      idt_get_gate_ist_x64(8u) == 1u &&
                      idt_get_gate_ist_x64(14u) == 0u);
        uint32_t cpus = smp_cpu_count();
        uint64_t bsp_ist1 = tss_get_ist1_x64(0u);
        if (bsp_ist1 == 0 || (bsp_ist1 & 0xFULL) != 0)
            ist_ok = 0;
        for (uint32_t c = 1; c < cpus; c++) {
            uint64_t ap_ist1 = tss_get_ist1_x64(c);
            if (ap_ist1 == 0 || (ap_ist1 & 0xFULL) != 0 || ap_ist1 == bsp_ist1)
                ist_ok = 0;
        }
        if (ist_ok)
            kprintf("[selftest] ist1 setup PASS cpus=%u\n", cpus);
        else
            kprintf("[selftest] ist1 setup FAIL cpus=%u nmi=%u df=%u pf=%u\n",
                    cpus,
                    (unsigned)idt_get_gate_ist_x64(2u),
                    (unsigned)idt_get_gate_ist_x64(8u),
                    (unsigned)idt_get_gate_ist_x64(14u));
    }

    pid = -1;
    for (int i = 0; i < 200 && pid < 0; i++) {
        pid = elf64_spawn("/bin/fault.elf", "fault-victim");
        if (pid < 0)
            process_yield();
    }
    if (pid < 0) {
        kprintf("[selftest] ring3 fault-isolation FAIL (spawn)\n");
    } else {
        status = -1;
        int wr = process_waitpid(process_current_pid(), pid, 0, &status);
        if (wr == pid && (status & 0x7F) == PROCESS_SIGSEGV)
            kprintf("[selftest] ring3 fault-isolation PASS sig=%d\n", status & 0x7F);
        else
            kprintf("[selftest] ring3 fault-isolation FAIL pid=%d wr=%d status=0x%x\n",
                    pid, wr, (unsigned)status);
    }

    {
        process_t *self = process_current();
        uint64_t ticks0 = self ? self->ticks : 0;
        uint64_t t0 = pit_ticks_ms();
        long bad_rc = syscall_dispatch(35, -1, 0, 0, 0, 0, 0);
        long rc = syscall_dispatch(35, 120, 0, 0, 0, 0, 0);
        uint64_t dt_ms = pit_ticks_ms() - t0;
        uint64_t proc_dt = (self ? self->ticks : 0) - ticks0;
        if (bad_rc == -EINVAL && rc == 0 && dt_ms >= 100ULL && proc_dt <= 3ULL)
            kprintf("[selftest] nanosleep blocking PASS dt_ms=%llu proc_dt=%llu\n",
                    (unsigned long long)dt_ms, (unsigned long long)proc_dt);
        else
            kprintf("[selftest] nanosleep blocking FAIL bad=%ld rc=%ld dt_ms=%llu proc_dt=%llu\n",
                    bad_rc, rc, (unsigned long long)dt_ms, (unsigned long long)proc_dt);
    }

    {
        uint64_t on_cnt = __atomic_load_n(&g_ring3_syscall_if_on, __ATOMIC_RELAXED);
        uint64_t off_cnt = __atomic_load_n(&g_ring3_syscall_if_off, __ATOMIC_RELAXED);
        if (on_cnt > 0ULL && off_cnt == 0ULL)
            kprintf("[selftest] ring3 syscall IF=1 PASS on=%llu\n", (unsigned long long)on_cnt);
        else
            kprintf("[selftest] ring3 syscall IF=1 FAIL on=%llu off=%llu\n",
                    (unsigned long long)on_cnt, (unsigned long long)off_cnt);
    }

    {
        int fd = vfs_open_flags("/proc/stat", VFS_O_RDONLY);
        char sbuf[256];
        size_t rd = 0;
        int ok = 0;
        if (fd >= 0) {
            rd = vfs_read(fd, sbuf, sizeof(sbuf) - 1);
            vfs_close(fd);
            if (rd > 0 && rd < sizeof(sbuf)) {
                sbuf[rd] = '\0';
                if (k_strstr(sbuf, "cpu ") && k_strstr(sbuf, "cpu0 "))
                    ok = 1;
            }
        }
        if (ok)
            kprintf("[selftest] procfs /proc/stat PASS bytes=%llu\n", (unsigned long long)rd);
        else
            kprintf("[selftest] procfs /proc/stat FAIL fd=%d rd=%llu\n",
                    fd, (unsigned long long)rd);
    }

    /* Vanilla binds before initializing the compositor and entering its event loop. */
    int desktop_ready = 0;
    uint64_t wait_start_ms = pit_ticks_ms();
    while ((pit_ticks_ms() - wait_start_ms) < 15000ULL) {
        if (unix_listener_has_accepted("/tmp/vanilla.sock") &&
            fb_last_user_mmap_pte_flags() != 0) {
            desktop_ready = 1;
            break;
        }
        process_sleep_ms(20);
    }
    kprintf("[selftest] desktop client accept %s\n", desktop_ready ? "PASS" : "FAIL");

    {
        uint8_t ta = idt_get_gate_type_attr_x64(IDT_VEC_YIELD);
        uint64_t pit0 = pit_ticks();
        uint64_t sched0 = process_ticks();
        for (int i = 0; i < 500; i++)
            process_yield();
        uint64_t pit_dt = pit_ticks() - pit0;
        uint64_t sched_dt = process_ticks() - sched0;
        if ((ta & 0x60u) == 0u && pit_dt < 100ULL && sched_dt < 100ULL)
            kprintf("[selftest] yield vector PASS ta=0x%02x pit_dt=%llu sched_dt=%llu\n",
                    (unsigned)ta, (unsigned long long)pit_dt, (unsigned long long)sched_dt);
        else
            kprintf("[selftest] yield vector FAIL ta=0x%02x pit_dt=%llu sched_dt=%llu\n",
                    (unsigned)ta, (unsigned long long)pit_dt, (unsigned long long)sched_dt);
    }

    {
        uint32_t cpus = smp_cpu_count();
        uint64_t pat = vmm_x64_read_pat_cpu();
        int pat_ok = (vmm_x64_pat_supported() == 1 && pat == VMM_X64_PAT_VALUE);
        uint32_t bad_cpu = 0u;
        uint64_t bad_pat = pat;
        for (uint32_t c = 0; c < cpus; c++) {
            cpu_state_t *cs = smp_get_cpu(c);
            if (!cs || cs->pat_msr != VMM_X64_PAT_VALUE) {
                if (pat_ok) {
                    bad_cpu = c;
                    bad_pat = cs ? cs->pat_msr : 0ULL;
                }
                pat_ok = 0;
            }
        }
        if (pat_ok)
            kprintf("[selftest] pat msr PASS cpus=%u pat=0x%08x%08x\n",
                    cpus, (uint32_t)(pat >> 32), (uint32_t)pat);
        else
            kprintf("[selftest] pat msr FAIL cpus=%u sup=%d bad_cpu=%u pat=0x%08x%08x\n",
                    cpus, vmm_x64_pat_supported(), bad_cpu,
                    (uint32_t)(bad_pat >> 32), (uint32_t)bad_pat);
    }

    {
        uint32_t cpus = smp_cpu_count();
        int nxe_ok = (vmm_x64_nxe_supported() == 1 && vmm_x64_nxe_enabled() == 1);
        uint32_t bad_cpu = 0u;
        uint64_t bad_efer = 0ULL;
        for (uint32_t c = 0; c < cpus; c++) {
            cpu_state_t *cs = smp_get_cpu(c);
            if (!cs || (cs->efer_msr & (1ULL << 11)) == 0) {
                if (nxe_ok) {
                    bad_cpu = c;
                    bad_efer = cs ? cs->efer_msr : 0ULL;
                }
                nxe_ok = 0;
            }
        }
        if (nxe_ok)
            kprintf("[selftest] efer nxe PASS cpus=%u\n", cpus);
        else
            kprintf("[selftest] efer nxe FAIL cpus=%u sup=%d en=%d bad_cpu=%u efer=0x%08x%08x\n",
                    cpus, vmm_x64_nxe_supported(), vmm_x64_nxe_enabled(), bad_cpu,
                    (uint32_t)(bad_efer >> 32), (uint32_t)bad_efer);
    }

    if (fb_info.addr && fb_byte_size() > 0) {
        uintptr_t first_va = (uintptr_t)fb_info.addr & ~(uintptr_t)(PAGE_SIZE - 1);
        uintptr_t last_va = ((uintptr_t)fb_info.addr + fb_byte_size() - 1) & ~(uintptr_t)(PAGE_SIZE - 1);
        uint64_t pa1 = 0, fl1 = 0, pa2 = 0, fl2 = 0;
        size_t sz1 = 0, sz2 = 0;
        uint64_t kpml4 = vmm_get_kernel_pml4();
        int q1 = vmm_query_page_ex(kpml4, first_va, &pa1, &fl1, &sz1);
        int q2 = vmm_query_page_ex(kpml4, last_va, &pa2, &fl2, &sz2);
        if (q1 == 0 && q2 == 0 && is_wc_leaf_pte(fl1, sz1) && is_wc_leaf_pte(fl2, sz2))
            kprintf("[selftest] fb kernel wc PASS first=0x%08x%08x(%uK) last=0x%08x%08x(%uK)\n",
                    (uint32_t)(fl1 >> 32), (uint32_t)fl1, (unsigned)(sz1 >> 10),
                    (uint32_t)(fl2 >> 32), (uint32_t)fl2, (unsigned)(sz2 >> 10));
        else
            kprintf("[selftest] fb kernel wc FAIL q1=%d fl1=0x%08x%08x(%uK) q2=%d fl2=0x%08x%08x(%uK)\n",
                    q1, (uint32_t)(fl1 >> 32), (uint32_t)fl1, (unsigned)(sz1 >> 10),
                    q2, (uint32_t)(fl2 >> 32), (uint32_t)fl2, (unsigned)(sz2 >> 10));
    }

    {
        uint64_t ufl = fb_last_user_mmap_pte_flags();
        int u_ok = (ufl != 0 &&
                    (ufl & VMM_X64_PTE_PRESENT) != 0 &&
                    (ufl & VMM_X64_PTE_USER) != 0 &&
                    (ufl & VMM_X64_PTE_WRITABLE) != 0 &&
                    (ufl & VMM_X64_PTE_PAT) != 0 &&
                    (ufl & (VMM_X64_PTE_CACHE_DISABLE | VMM_X64_PTE_WRITE_THROUGH)) == 0);
        if (u_ok)
            kprintf("[selftest] fb user wc PASS flags=0x%08x%08x\n",
                    (uint32_t)(ufl >> 32), (uint32_t)ufl);
        else
            kprintf("[selftest] fb user wc FAIL flags=0x%08x%08x\n",
                    (uint32_t)(ufl >> 32), (uint32_t)ufl);
    }

    {
        int ok = (acpi_available() == 1 && acpi_get_ioapic_count() >= 1);
        kprintf("[selftest] acpi %s ioapics=%d mcfg=%d\n",
                ok ? "PASS" : "FAIL", acpi_get_ioapic_count(), acpi_get_mcfg_count());
    }

    {
        int ok = (ioapic_active() == 1);
        kprintf("[selftest] ioapic %s active=%d\n", ok ? "PASS" : "FAIL", ioapic_active());
    }

    {
        int v1 = irq_alloc_vector();
        int v4 = irq_alloc_vectors(4);
        int bad_cnt = irq_alloc_vectors(3);
        int bad_sys = irq_register_vector_handler(0x80u, selftest_dummy_irq_cb, NULL);
        int reg_ok = (v1 >= 0x50)
            ? irq_register_vector_handler((uint8_t)v1, selftest_dummy_irq_cb, NULL)
            : -1;
        int ok = (v1 >= 0x50 && v1 <= 0xEF && v1 != 0x80 &&
                  v4 >= 0x50 && v4 + 3 <= 0xEF && (v4 & 3) == 0 &&
                  !(v4 <= 0x80 && v4 + 3 >= 0x80) &&
                  bad_cnt == -1 && bad_sys == -1 && reg_ok == 0);
        if (v1 >= 0) {
            irq_unregister_vector_handler((uint8_t)v1);
            irq_free_vector((uint8_t)v1);
        }
        if (v4 >= 0) {
            for (int i = 0; i < 4; i++)
                irq_free_vector((uint8_t)(v4 + i));
        }
        int v_reuse = irq_alloc_vector();
        if (v_reuse != v1)
            ok = 0;
        if (v_reuse >= 0)
            irq_free_vector((uint8_t)v_reuse);
        kprintf("[selftest] irq alloc %s v1=0x%x v4=0x%x reuse=0x%x\n",
                ok ? "PASS" : "FAIL", v1, v4, v_reuse);
    }

    {
        int ndevs = pci_device_count();
        int bars_found = 0;
        int caps_found = 0;
        int bad_bar = -1;
        for (int i = 0; i < ndevs; i++) {
            const pci_device_info_t *d = pci_device_at(i);
            if (!d)
                continue;
            if (i == 0) {
                uint64_t b = 0, s = 0;
                int mm = 0;
                bad_bar = pci_get_bar(d, -1, &b, &s, &mm);
                if (bad_bar == 0)
                    break;
                bad_bar = pci_get_bar(d, 6, &b, &s, &mm);
                if (bad_bar == 0)
                    break;
            }
            for (int bar = 0; bar < 6; bar++) {
                uint64_t base = 0, size = 0;
                int is_mmio = 0;
                if (pci_get_bar(d, bar, &base, &size, &is_mmio) == 0 && size > 0)
                    bars_found++;
            }
            if (pci_find_capability(d, PCI_CAP_ID_MSI) ||
                pci_find_capability(d, PCI_CAP_ID_MSIX) ||
                pci_find_capability(d, 0x01u) ||
                pci_find_capability(d, 0x10u)) {
                caps_found++;
            }
        }
        int ok = (ndevs > 0 && bars_found > 0 && bad_bar == -1);
        kprintf("[selftest] pci cap/bar %s devs=%d bars=%d caps=%d ecam=%d\n",
                ok ? "PASS" : "FAIL", ndevs, bars_found, caps_found, pci_ecam_active());
    }

    blockdev_run_irq_selftests();
    vm_space_run_selftests();

    if (smp_cpu_count() > 1) {
        vm_space_t tlb_sp;
        if (vm_space_create(&tlb_sp) == 0) {
            uint32_t me = smp_this_cpu_id();
            uint32_t other = (me == 0) ? 1u : 0u;
            uint64_t before = vmm_tlb_shootdown_ipi_count();
            tlb_sp.active_cpus = (1ULL << me) | (1ULL << other);
            vmm_tlb_shootdown(&tlb_sp, (uintptr_t)VM_SPACE_ANON_BASE, 1);
            tlb_sp.active_cpus = 0;
            uint64_t after = vmm_tlb_shootdown_ipi_count();
            vm_space_destroy(&tlb_sp);
            if (after > before)
                kprintf("[selftest] smp tlb shootdown PASS ipis=%llu\n",
                        (unsigned long long)(after - before));
            else
                kprintf("[selftest] smp tlb shootdown FAIL before=%llu after=%llu\n",
                        (unsigned long long)before, (unsigned long long)after);
        } else {
            kprintf("[selftest] smp tlb shootdown FAIL (vm_space_create)\n");
        }
    }

    {
        uint64_t t0 = time_monotonic_ns();
        uint64_t t1 = time_monotonic_ns();
        for (volatile uint32_t s = 0; s < 50000u; s++)
            __asm__ volatile ("pause");
        uint64_t t2 = time_monotonic_ns();
        int ok = (time_is_ready() == 1 && t1 >= t0 && t2 > t0);
        kprintf("[selftest] hires_clock %s src=%s tsc_hz=%llu dt_ns=%llu\n",
                ok ? "PASS" : "FAIL",
                time_clocksource_name(),
                (unsigned long long)time_tsc_hz(),
                (unsigned long long)(t2 - t0));
    }

    {
        uint32_t fpu_sz = fpu_save_size();
        int fpu_ok = (fpu_sz >= 512u && fpu_sz <= 1024u);
        kprintf("[selftest] fpu_state %s xsave=%d size=%u\n",
                fpu_ok ? "PASS" : "FAIL", fpu_xsave_enabled(), (unsigned)fpu_sz);
    }

    {
        uint32_t cpus = smp_cpu_count();
        int lapic_ok = (lapic_timer_active() == 1);
        for (uint32_t c = 0; c < cpus; c++) {
            cpu_state_t *cs = smp_get_cpu(c);
            if (cs && cs->online && lapic_timer_ticks_cpu(c) == 0ULL)
                lapic_ok = 0;
        }
        kprintf("[selftest] smp_lapic_timers %s cpus=%u active=%d bsp_ticks=%llu\n",
                lapic_ok ? "PASS" : "FAIL",
                cpus, lapic_timer_active(),
                (unsigned long long)lapic_timer_ticks_cpu(0));
    }

    kprintf("[selftest] ALL DONE\n");
    acpi_power_off();
}

void syscall_table_run_selftests(void)
{
    if (!process_spawn_kernel("c01-test", c01_test_entry))
        kprintf("[parity][C01] WARN: failed to spawn c01-test\n");
}

#endif /* __x86_64__ */
