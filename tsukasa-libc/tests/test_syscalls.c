/*
 * Project Tsukasa — Syscall Wrappers and Errno Verification Suite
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

#include <sys/types.h>
#include <sys/syscall.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/select.h>
#include <sys/epoll.h>
#include <sys/shm.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/timerfd.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../../scripts/test/tsk_test.h"

static uintptr_t s_entry_rsp;

static int real_main(int argc, char **argv, char **envp) __attribute__((used));

__attribute__((naked)) int main(void)
{
    __asm__ volatile (
        "movq %%rsp, %0\n\t"
        "jmp real_main\n\t"
        : "=m"(s_entry_rsp)
    );
}

static int wait_child_ok(pid_t pid)
{
    int status = 0;
    for (int i = 0; i < 1000; i++) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) {
            return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
        }
        usleep(5000);
    }
    return -1;
}

typedef struct test_linux_x86_64_stat {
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
} test_linux_x86_64_stat_t;

_Static_assert(sizeof(test_linux_x86_64_stat_t) == 144, "Linux x86_64 stat ABI size");
_Static_assert(offsetof(test_linux_x86_64_stat_t, st_mode) == 24, "Linux stat st_mode offset");
_Static_assert(offsetof(test_linux_x86_64_stat_t, st_rdev) == 40, "Linux stat st_rdev offset");
_Static_assert(offsetof(test_linux_x86_64_stat_t, st_atim) == 72, "Linux stat st_atim offset");
_Static_assert(offsetof(test_linux_x86_64_stat_t, unused) == 120, "Linux stat unused offset");

static long linux_readlinkat(int fd, const char *path, char *buf, int size)
{
    return __syscall4(267, fd, (intptr_t)path, (intptr_t)buf, size);
}

static int test_readlinkat(void)
{
    const char *link = "/tmp/ts_readlinkat";
    const char *bad = (const char *)(uintptr_t)0xFFFFFFFF80000000ULL;
    char buf[16];
    if (symlink("missing", link) != 0) {
        TSK_TEST_FAIL("syscalls", "readlinkat", "symlink setup failed");
        return 1;
    }

    memset(buf, '!', sizeof(buf));
    int ok = linux_readlinkat(999, link, buf, sizeof(buf)) == 7 &&
             memcmp(buf, "missing!", 8) == 0 &&
             linux_readlinkat(-100, link, buf + 8, 3) == 3 &&
             memcmp(buf + 8, "mis!", 4) == 0 &&
             linux_readlinkat(-100, link, buf, 0) == -EINVAL &&
             linux_readlinkat(-100, bad, buf, sizeof(buf)) == -EFAULT &&
             linux_readlinkat(-100, link, (char *)bad, sizeof(buf)) == -EFAULT &&
             linux_readlinkat(999, "child", buf, sizeof(buf)) == -EBADF &&
             linux_readlinkat(-100, "/tmp", buf, sizeof(buf)) == -EINVAL;
    int dir = open("/tmp", O_RDONLY | O_DIRECTORY);
    int file = open("/bin/tsh", O_RDONLY);
    char cwd[256];
    if (dir < 0 || file < 0 ||
        linux_readlinkat(dir, "ts_readlinkat", buf, sizeof(buf)) != 7 ||
        memcmp(buf, "missing!", 8) != 0 ||
        linux_readlinkat(dir, "", buf, sizeof(buf)) != -ENOENT ||
        linux_readlinkat(file, "", buf, sizeof(buf)) != -ENOENT ||
        linux_readlinkat(-100, "", buf, sizeof(buf)) != -ENOENT ||
        linux_readlinkat(999, "", buf, sizeof(buf)) != -EBADF ||
        linux_readlinkat(file, "child", buf, sizeof(buf)) != -ENOTDIR ||
        !getcwd(cwd, sizeof(cwd)) || chdir("/tmp") != 0) {
        ok = 0;
    } else {
        if (linux_readlinkat(-100, "ts_readlinkat", buf, sizeof(buf)) != 7)
            ok = 0;
        if (chdir(cwd) != 0)
            ok = 0;
    }
    if (dir >= 0)
        close(dir);
    if (file >= 0)
        close(file);
    if (unlink(link) != 0 || !ok) {
        TSK_TEST_FAIL("syscalls", "readlinkat", "link bytes, bounds or errno mismatch");
        return 1;
    }
    TSK_TEST_PASS("syscalls", "readlinkat");
    return 0;
}

static int test_readlinkat_directory(void)
{
    const char *root = "/tmp/rl-dir";
    const char *moved = "/tmp/rl-moved";
    const char *target = ".././missing";
    char buf[32], native[32];
    memset(buf, '!', sizeof(buf));
    memset(native, '!', sizeof(native));
    if (mkdir(root, 0755) || mkdir("/tmp/rl-dir/sub", 0755) ||
        symlink(target, "/tmp/rl-dir/sub/link") ||
        symlink("/tmp/rl-dir/sub", "/tmp/rl-dir/absolute") ||
        symlink("sub", "/tmp/rl-dir/via") || symlink("loop", "/tmp/rl-dir/loop"))
        return 0;

    int dir = open(root, O_RDONLY | O_DIRECTORY);
    int copy = dup(dir);
    int ok = dir >= 0 && copy >= 0 &&
             readlink("/tmp/rl-dir/sub/link", native, sizeof(native)) == 12 &&
             memcmp(native, ".././missing!", 13) == 0 &&
             linux_readlinkat(dir, "via/link", buf, 12) == 12 &&
             memcmp(buf, native, sizeof(buf)) == 0 &&
             linux_readlinkat(copy, "sub/../absolute/link", buf, sizeof(buf)) == 12 &&
             memcmp(buf, native, sizeof(buf)) == 0 &&
             linux_readlinkat(dir, "absolute", buf, sizeof(buf)) == 15 &&
             memcmp(buf, "/tmp/rl-dir/sub!", 16) == 0 &&
             linux_readlinkat(dir, "loop/link", buf, sizeof(buf)) == -ELOOP &&
             linux_readlinkat(dir, "sub", buf, sizeof(buf)) == -EINVAL &&
             linux_readlinkat(dir, "missing", buf, sizeof(buf)) == -ENOENT;
    if (dir >= 0)
        close(dir);

    memset(buf, '!', sizeof(buf));
    ok = ok && linux_readlinkat(dir, "via/link", buf, sizeof(buf)) == -EBADF &&
         linux_readlinkat(dir, "", buf, sizeof(buf)) == -EBADF &&
         rename(root, moved) == 0 && mkdir(root, 0755) == 0 &&
         linux_readlinkat(copy, "via/link", buf, 5) == 5 &&
         memcmp(buf, ".././!", 6) == 0 &&
         linux_readlinkat(copy, "sub/link", buf, sizeof(buf)) == 12 &&
         memcmp(buf, native, sizeof(buf)) == 0;
    if (copy >= 0)
        close(copy);
    return ok && unlink("/tmp/rl-moved/sub/link") == 0 &&
           unlink("/tmp/rl-moved/absolute") == 0 && unlink("/tmp/rl-moved/via") == 0 &&
           unlink("/tmp/rl-moved/loop") == 0 && rmdir("/tmp/rl-moved/sub") == 0 &&
           rmdir(moved) == 0 && rmdir(root) == 0;
}

static long linux_newfstatat(int dir, const char *path, test_linux_x86_64_stat_t *st, int flags)
{
    return __syscall4(262, dir, (intptr_t)path, (intptr_t)st, flags);
}

static int same_metadata(const test_linux_x86_64_stat_t *st, const struct stat *native)
{
    return st->st_dev == native->st_dev && st->st_ino == native->st_ino &&
           st->st_mode == native->st_mode && st->st_nlink == native->st_nlink &&
           st->st_uid == (uint32_t)native->st_uid && st->st_gid == (uint32_t)native->st_gid &&
           st->st_size == native->st_size && st->st_blocks == (int64_t)native->st_blocks;
}

static int test_newfstatat_directory(void)
{
    enum { NOFOLLOW = 0x100, EMPTY = 0x1000 };
    const char *base = "/tmp/stat-base";
    const char *moved = "/tmp/stat-moved";
    const char *file = "/tmp/stat-base/sub/file";
    const char *link = "/tmp/stat-base/link";
    struct stat native;
    test_linux_x86_64_stat_t st;

    if (mkdir(base, 0755) || mkdir("/tmp/stat-base/sub", 0755))
        return 0;
    int dir = open(base, O_RDONLY | O_DIRECTORY);
    int fd = open(file, O_CREAT | O_EXCL | O_RDWR, 0600);
    int ok = dir >= 0 && fd >= 0 && write(fd, "data", 4) == 4 &&
             symlink("sub/file", link) == 0 &&
             stat(file, &native) == 0 &&
             linux_newfstatat(dir, "sub/../sub/file", &st, 0) == 0 &&
             same_metadata(&st, &native) &&
             linux_newfstatat(dir, "link", &st, 0) == 0 && same_metadata(&st, &native) &&
             fstat(fd, &native) == 0 &&
             linux_newfstatat(fd, "", &st, EMPTY | NOFOLLOW) == 0 &&
             same_metadata(&st, &native) &&
             lstat(link, &native) == 0 &&
             linux_newfstatat(dir, "link", &st, NOFOLLOW) == 0 &&
             same_metadata(&st, &native);
    if (fd >= 0)
        close(fd);

    int copy = dup(dir);
    if (dir >= 0)
        close(dir);
    ok = ok && copy >= 0 && linux_newfstatat(dir, "link", &st, 0) == -EBADF &&
         linux_newfstatat(dir, "", &st, EMPTY) == -EBADF &&
         rename(base, moved) == 0 && mkdir(base, 0755) == 0 &&
         linux_newfstatat(copy, "link", &st, 0) == 0 && st.st_size == 4 &&
         unlink("/tmp/stat-moved/sub/file") == 0 &&
         linux_newfstatat(copy, "link", &st, 0) == -ENOENT &&
         linux_newfstatat(copy, "link", &st, NOFOLLOW) == 0 &&
         same_metadata(&st, &native);
    if (copy >= 0)
        close(copy);
    return ok && unlink("/tmp/stat-moved/link") == 0 &&
           rmdir("/tmp/stat-moved/sub") == 0 && rmdir(moved) == 0 && rmdir(base) == 0;
}

static int test_newfstatat_abi(void)
{
    enum {
        TEST_AT_FDCWD = -100,
        TEST_AT_SYMLINK_NOFOLLOW = 0x100,
        TEST_AT_EMPTY_PATH = 0x1000
    };
    const char *file_path = "/tmp/ts_nfa_file";
    const char *link_path = "/tmp/ts_nfa_link";
    const char *dir_path = "/tmp/ts_nfa_dir";
    const char *failure = "setup failed";
    int file_fd = -1;
    int dir_fd = -1;
    int cwd_changed = 0;
    char saved_cwd[256];
    test_linux_x86_64_stat_t st;

    unlink(link_path);
    unlink(file_path);
    rmdir(dir_path);

    file_fd = open(file_path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (file_fd < 0)
        goto fail;
    if (write(file_fd, "stat262", 7) != 7) {
        failure = "file write failed";
        goto fail;
    }

    memset(&st, 0xA5, sizeof(st));
    if (__syscall4(262, 999, (int64_t)(uintptr_t)file_path,
                   (int64_t)(uintptr_t)&st, 0) != 0) {
        failure = "absolute path ignored dirfd / stat failed";
        goto fail;
    }
    if ((st.st_mode & S_IFMT) != S_IFREG || st.st_size != 7 ||
        st.st_nlink == 0 || st.pad0 != 0 ||
        st.st_atim.tv_nsec != 0 || st.st_mtim.tv_nsec != 0 ||
        st.st_ctim.tv_nsec != 0 || st.unused[0] != 0 ||
        st.unused[1] != 0 || st.unused[2] != 0) {
        failure = "144-byte result fields or zero padding mismatch";
        goto fail;
    }

    if (symlink(file_path, link_path) != 0) {
        failure = "symlink setup failed";
        goto fail;
    }
    if (__syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)link_path,
                   (int64_t)(uintptr_t)&st, TEST_AT_SYMLINK_NOFOLLOW) != 0 ||
        (st.st_mode & S_IFMT) != S_IFLNK) {
        failure = "AT_SYMLINK_NOFOLLOW did not stat link";
        goto fail;
    }
    if (__syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)link_path,
                   (int64_t)(uintptr_t)&st, 0) != 0 ||
        (st.st_mode & S_IFMT) != S_IFREG) {
        failure = "default symlink following failed";
        goto fail;
    }

    if (!getcwd(saved_cwd, sizeof(saved_cwd)) || chdir("/tmp") != 0) {
        failure = "relative path cwd setup failed";
        goto fail;
    }
    cwd_changed = 1;
    if (__syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)"ts_nfa_file",
                   (int64_t)(uintptr_t)&st, 0) != 0 || st.st_size != 7) {
        failure = "AT_FDCWD relative lookup failed";
        goto fail;
    }
    if (chdir(saved_cwd) != 0) {
        failure = "cwd restore failed";
        goto fail;
    }
    cwd_changed = 0;

    memset(&st, 0, sizeof(st));
    if (__syscall4(262, file_fd, (int64_t)(uintptr_t)"",
                   (int64_t)(uintptr_t)&st, TEST_AT_EMPTY_PATH) != 0 ||
        (st.st_mode & S_IFMT) != S_IFREG || st.st_size != 7) {
        failure = "AT_EMPTY_PATH descriptor lookup failed";
        goto fail;
    }
    if (__syscall4(262, file_fd, 0, (int64_t)(uintptr_t)&st,
                   TEST_AT_EMPTY_PATH) != 0 || st.st_size != 7) {
        failure = "null AT_EMPTY_PATH descriptor lookup failed";
        goto fail;
    }
    if (__syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)"",
                   (int64_t)(uintptr_t)&st, TEST_AT_EMPTY_PATH) != 0 ||
        (st.st_mode & S_IFMT) != S_IFDIR) {
        failure = "AT_EMPTY_PATH cwd lookup failed";
        goto fail;
    }

    if (__syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)"",
                   (int64_t)(uintptr_t)&st, 0) != -ENOENT ||
        __syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)file_path,
                   (int64_t)(uintptr_t)&st, 0x4000) != -EINVAL ||
        __syscall4(262, TEST_AT_FDCWD,
                   (int64_t)(uintptr_t)0xFFFFFFFF80000000ULL,
                   (int64_t)(uintptr_t)&st, 0) != -EFAULT ||
        __syscall4(262, TEST_AT_FDCWD, (int64_t)(uintptr_t)file_path,
                   (int64_t)(uintptr_t)0xFFFFFFFF80000000ULL, 0) != -EFAULT ||
        __syscall4(262, TEST_AT_FDCWD, 0, (int64_t)(uintptr_t)&st, 0) != -EFAULT) {
        failure = "invalid path, output pointer, or flags accepted";
        goto fail;
    }

    if (mkdir(dir_path, 0755) != 0) {
        failure = "directory setup failed";
        goto fail;
    }
    dir_fd = open(dir_path, O_RDONLY | O_DIRECTORY);
    if (dir_fd < 0 ||
        __syscall4(262, dir_fd, (int64_t)(uintptr_t)"child",
                   (int64_t)(uintptr_t)&st, 0) != -ENOENT ||
        __syscall4(262, file_fd, (int64_t)(uintptr_t)"child",
                   (int64_t)(uintptr_t)&st, 0) != -ENOTDIR ||
        __syscall4(262, 999, (int64_t)(uintptr_t)"child",
                   (int64_t)(uintptr_t)&st, 0) != -EBADF) {
        failure = "dirfd error distinction failed";
        goto fail;
    }

    close(dir_fd);
    close(file_fd);
    unlink(link_path);
    unlink(file_path);
    rmdir(dir_path);
    TSK_TEST_PASS("syscalls", "newfstatat_abi");
    return 0;

fail:
    if (cwd_changed)
        (void)chdir(saved_cwd);
    if (dir_fd >= 0)
        close(dir_fd);
    if (file_fd >= 0)
        close(file_fd);
    unlink(link_path);
    unlink(file_path);
    rmdir(dir_path);
    TSK_TEST_FAIL("syscalls", "newfstatat_abi", failure);
    return 1;
}

enum {
    STRESS_CYCLES = 3,
    STRESS_CHUNK = 4096,
    STRESS_BLOCKS = 512,
    STRESS_BYTES = STRESS_BLOCKS * STRESS_CHUNK
};

static void fill_vfs_stress_block(unsigned char *buf, size_t block_index, int cycle)
{
    buf[0] = (unsigned char)(block_index & 0xffu);
    buf[1] = (unsigned char)((block_index >> 8) & 0xffu);
    buf[2] = (unsigned char)cycle;
    for (size_t i = 3; i < STRESS_CHUNK; i++)
        buf[i] = (unsigned char)((i * 31u + block_index * 13u + (size_t)cycle * 17u) & 0xffu);
}

static int verify_vfs_stress_readback(int fd, int cycle, size_t *failed_block,
                                      const char **failure_stage)
{
    unsigned char expected[STRESS_CHUNK];
    unsigned char actual[STRESS_CHUNK];

    if (lseek(fd, 0, SEEK_SET) != 0) {
        *failure_stage = "payload seek failed";
        return 0;
    }

    for (size_t block = 0; block < STRESS_BLOCKS; block++) {
        ssize_t n = read(fd, actual, sizeof(actual));
        if (n != (ssize_t)sizeof(actual)) {
            *failed_block = block;
            *failure_stage = "short payload read";
            return 0;
        }
        fill_vfs_stress_block(expected, block, cycle);
        if (memcmp(actual, expected, sizeof(actual)) != 0) {
            *failed_block = block;
            *failure_stage = "payload block mismatch";
            return 0;
        }
    }
    return 1;
}

static int run_worker_flock(void)
{
    for (int i = 3; i < 256; i++)
        close(i);
    int fd = open("/tmp/flock_test.dat", O_RDWR);
    if (fd < 0)
        return 1;
    errno = 0;
    if (flock(fd, LOCK_EX | LOCK_NB) != -1 || errno != EAGAIN) {
        close(fd);
        return 2;
    }
    int rfd = open("/tmp/flock_ready", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (rfd >= 0)
        close(rfd);
    if (flock(fd, LOCK_EX) != 0) {
        close(fd);
        return 3;
    }
    lseek(fd, 0, SEEK_SET);
    if (write(fd, "CHILD_OK", 8) != 8) {
        flock(fd, LOCK_UN);
        close(fd);
        return 4;
    }
    flock(fd, LOCK_UN);
    close(fd);
    return 0;
}

static int run_worker_vfs(const char *tag)
{
    char p1[64], p2[64], buf[32];
    snprintf(p1, sizeof(p1), "/tmp/conc_%s_a.txt", tag);
    snprintf(p2, sizeof(p2), "/tmp/conc_%s_b.txt", tag);

    for (int i = 0; i < 40; i++) {
        int fd = open(p1, O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd < 0)
            return 1;
        if (write(fd, "DATA", 4) != 4) {
            close(fd);
            return 2;
        }
        close(fd);
        if (rename(p1, p2) != 0)
            return 3;
        fd = open(p2, O_RDONLY);
        if (fd < 0)
            return 4;
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 4) != 4 || memcmp(buf, "DATA", 4) != 0) {
            close(fd);
            return 5;
        }
        close(fd);
        if (unlink(p2) != 0)
            return 6;
    }
    return 0;
}

static volatile sig_atomic_t g_sigusr1_seen;
static volatile sig_atomic_t g_sigusr1_signo;
static volatile sig_atomic_t g_sigusr1_masked_in_handler;
static volatile sig_atomic_t g_sigusr2_seen;
static volatile sig_atomic_t g_sigint_seen;
static volatile sig_atomic_t g_sigchld_seen;
static volatile sig_atomic_t g_sigpipe_seen;

static void sig_usr1_info_handler(int sig, siginfo_t *info, void *puc)
{
    sigset_t cur_mask = 0;
    uint64_t stack_probe = 0;
    uint64_t sp_val = (uint64_t)(uintptr_t)&stack_probe;
    (void)sp_val;

    /* Clobber all XMM registers inside the signal handler to test FXSAVE/FXRSTOR. */
    __asm__ volatile (
        "mov $0x1111222233334444, %%rax\n\t"
        "movq %%rax, %%xmm0\n\t"
        "movq %%rax, %%xmm1\n\t"
        "movq %%rax, %%xmm2\n\t"
        "movq %%rax, %%xmm3\n\t"
        "movq %%rax, %%xmm4\n\t"
        "movq %%rax, %%xmm5\n\t"
        "movq %%rax, %%xmm6\n\t"
        "movq %%rax, %%xmm7\n\t"
        "movq %%rax, %%xmm8\n\t"
        "movq %%rax, %%xmm9\n\t"
        "movq %%rax, %%xmm10\n\t"
        "movq %%rax, %%xmm11\n\t"
        "movq %%rax, %%xmm12\n\t"
        "movq %%rax, %%xmm13\n\t"
        "movq %%rax, %%xmm14\n\t"
        "movq %%rax, %%xmm15\n\t"
        : : : "rax",
              "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
              "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"
    );

    if (sigprocmask(SIG_BLOCK, NULL, &cur_mask) == 0 && sigismember(&cur_mask, SIGUSR1) == 1)
        g_sigusr1_masked_in_handler = 1;
    if (info && info->si_signo == sig && puc != NULL)
        g_sigusr1_signo = sig;
    g_sigusr1_seen++;
}

static void sig_usr2_handler(int sig)
{
    (void)sig;
    g_sigusr2_seen++;
    if (g_sigusr2_seen == 1)
        raise(SIGUSR2); /* Allowed recursively under SA_NODEFER */
}

static void sig_int_handler(int sig)
{
    (void)sig;
    g_sigint_seen++;
}

static void sig_chld_handler(int sig)
{
    (void)sig;
    g_sigchld_seen++;
}

static void sig_pipe_handler(int sig)
{
    (void)sig;
    g_sigpipe_seen++;
}

static int run_worker_exit0(void)
{
    return 0;
}

static int run_worker_block_sigkill(void)
{
    sigset_t m;
    sigfillset(&m);
    sigprocmask(SIG_SETMASK, &m, NULL);
    for (int i = 0; i < 400; i++)
        usleep(10000);
    return 99;
}

static int run_worker_sig_ping(const char *pid_str)
{
    pid_t target = (pid_t)atoi(pid_str);
    usleep(20000);
    if (target > 0)
        kill(target, SIGUSR1);
    return 0;
}

static int run_worker_pipe_echo(void)
{
    for (int i = 3; i < 256; i++)
        close(i);
    char buf[64];
    size_t total = 0;
    for (;;) {
        ssize_t n = read(0, buf + total, sizeof(buf) - total);
        if (n < 0)
            return 2;
        if (n == 0)
            break;
        total += (size_t)n;
        if (total == sizeof(buf))
            break;
    }
    if (total == 0)
        return 3;
    if (write(1, buf, total) != (ssize_t)total)
        return 4;
    close(1);
    return 0;
}

static int run_worker_delayed_write(void)
{
    for (int i = 3; i < 256; i++)
        close(i);
    usleep(30000);
    if (write(1, "WAKE", 4) != 4)
        return 2;
    close(1);
    return 0;
}

static int run_worker_sigpipe_dfl(void)
{
    for (int i = 3; i < 256; i++)
        close(i);
    int pfd[2];
    if (pipe(pfd) != 0)
        return 2;
    close(pfd[0]);
    write(pfd[1], "X", 1); /* Must terminate process with SIGPIPE */
    close(pfd[1]);
    return 3;
}

static int run_worker_mprotect_segv(void)
{
    volatile uint32_t *p = (volatile uint32_t *)mmap(NULL, 4096,
                                                     PROT_READ | PROT_WRITE,
                                                     MAP_PRIVATE | MAP_ANONYMOUS,
                                                     -1, 0);
    if (p == MAP_FAILED)
        return 1;
    *p = 0x11223344u;
    if (mprotect((void *)p, 4096, PROT_READ) != 0)
        return 2;
    if (*p != 0x11223344u)
        return 3;
    *p = 0x55667788u; /* Must trigger Ring-3 #PF -> SIGSEGV */
    return 4;
}

__attribute__((noinline))
static int stack_autogrow_probe(int depth, uint8_t expected)
{
    volatile uint8_t buf[262144];
    buf[0] = (uint8_t)(expected + (uint8_t)depth);
    buf[sizeof(buf) / 2] = (uint8_t)(expected ^ (uint8_t)depth);
    buf[sizeof(buf) - 1] = (uint8_t)(expected + 7u);
    int rc = 0;
    if (depth > 1)
        rc = stack_autogrow_probe(depth - 1, expected);
    if (rc != 0)
        return rc;
    if (buf[0] != (uint8_t)(expected + (uint8_t)depth) ||
        buf[sizeof(buf) / 2] != (uint8_t)(expected ^ (uint8_t)depth) ||
        buf[sizeof(buf) - 1] != (uint8_t)(expected + 7u))
        return -1;
    return 0;
}

static int run_worker_pty_job(const char *pts_path)
{
    if (setsid() != getpid())
        return 1;
    errno = 0;
    if (setsid() != -1 || errno != EPERM)
        return 2;
    if (getsid(0) != getpid() || getpgrp() != getpid() || getpgid(0) != getpid())
        return 3;

    int sfd = open(pts_path, O_RDWR);
    if (sfd < 0)
        return 4;
    if (ioctl(sfd, TIOCSCTTY, 0) != 0) {
        close(sfd);
        return 5;
    }
    if (tcgetpgrp(sfd) != getpid()) {
        close(sfd);
        return 6;
    }

    if (write(sfd, "READY\n", 6) != 6) {
        close(sfd);
        return 7;
    }

    for (int i = 0; i < 600; i++) {
        usleep(10000);
        char c = 0;
        struct pollfd pfd = { .fd = sfd, .events = POLLIN, .revents = 0 };
        if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
            if (read(sfd, &c, 1) == 1 && c == 'P')
                (void)write(sfd, "ALIVE\n", 6);
        }
    }
    close(sfd);
    return 0;
}

typedef struct t37_tls {
    void *self;
    uint64_t magic;
    int seen_tid;
    int seen_pid;
    unsigned long seen_fs;
    void *seen_fs0;
    int pipe_wr;
    int dup_fd;
    volatile int ok;
} t37_tls_t;

static int t37_thread_fn(void *arg)
{
    t37_tls_t *tls = (t37_tls_t *)arg;
    void *fs0 = NULL;
    unsigned long got_fs = 0;
    int my_tid = (int)gettid();
    int my_pid = (int)getpid();
    int ok = 1;

    __asm__ volatile ("movq %%fs:0, %0" : "=r"(fs0));
    if (arch_prctl(ARCH_GET_FS, (unsigned long)&got_fs) != 0)
        ok = 0;
    if (fs0 != (void *)tls || got_fs != (unsigned long)(uintptr_t)tls)
        ok = 0;
    if (write(tls->pipe_wr, "OK", 2) != 2)
        ok = 0;
    if (close(tls->dup_fd) != 0)
        ok = 0;

    tls->seen_tid = my_tid;
    tls->seen_pid = my_pid;
    tls->seen_fs = got_fs;
    tls->seen_fs0 = fs0;
    __atomic_store_n(&tls->ok, ok, __ATOMIC_RELEASE);
    return 0;
}

static int t37_exitgrp_worker(void *arg)
{
    (void)arg;
    exit_group(42);
    return 1;
}

static volatile uint32_t g_t38_lock;
static volatile uint64_t g_t38_counter;

static void t38_lock_acquire(volatile uint32_t *lk)
{
    uint32_t expected = 0u;
    if (__atomic_compare_exchange_n(lk, &expected, 1u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
    for (;;) {
        uint32_t cur = __atomic_load_n(lk, __ATOMIC_RELAXED);
        if (cur == 2u ||
            (cur != 0u && __atomic_compare_exchange_n(lk, &cur, 2u, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))) {
            (void)tsk_futex(lk, FUTEX_WAIT, 2u, NULL, NULL, 0u);
        }
        expected = 0u;
        if (__atomic_compare_exchange_n(lk, &expected, 2u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
            return;
    }
}

static void t38_lock_release(volatile uint32_t *lk)
{
    if (__atomic_exchange_n(lk, 0u, __ATOMIC_RELEASE) == 2u)
        (void)tsk_futex(lk, FUTEX_WAKE, 1u, NULL, NULL, 0u);
}

static int t38_worker_fn(void *arg)
{
    int iters = (int)(intptr_t)arg;
    for (int i = 0; i < iters; i++) {
        t38_lock_acquire(&g_t38_lock);
        g_t38_counter++;
        t38_lock_release(&g_t38_lock);
    }
    return 0;
}

typedef struct t39_bitset_ctx {
    volatile uint32_t word;
    volatile int started;
    volatile int wait_rc;
    volatile int wait_errno;
} t39_bitset_ctx_t;

static int t39_bitset_worker(void *arg)
{
    t39_bitset_ctx_t *ctx = (t39_bitset_ctx_t *)arg;
    __atomic_store_n(&ctx->started, 1, __ATOMIC_RELEASE);
    errno = 0;
    long rc = tsk_futex(&ctx->word, FUTEX_WAIT_BITSET, 0u, NULL, NULL, 0x04u);
    ctx->wait_errno = errno;
    __atomic_store_n(&ctx->wait_rc, (int)rc, __ATOMIC_RELEASE);
    return 0;
}

typedef struct t41_fpu_ctx {
    int id;
    volatile double result;
    volatile int ok;
} t41_fpu_ctx_t;

static double t41_calc_ref(int id)
{
    double v = (id == 0) ? 1.25 : 3.5;
    double mul = (id == 0) ? 1.000001 : 0.999997;
    double add = (id == 0) ? 0.5 : 1.25;
    for (int i = 0; i < 300; i++) {
        v = v * mul + add;
    }
    return v;
}

static int t41_fpu_worker(void *arg)
{
    t41_fpu_ctx_t *ctx = (t41_fpu_ctx_t *)arg;
    double v = (ctx->id == 0) ? 1.25 : 3.5;
    double mul = (ctx->id == 0) ? 1.000001 : 0.999997;
    double add = (ctx->id == 0) ? 0.5 : 1.25;
    uint64_t expected_xmm = (ctx->id == 0) ? 0x1122334455667788ULL : 0xCAFEBABEDEADBEEFULL;
    int ok = 1;

    __asm__ volatile ("movq %0, %%xmm7" : : "r"(expected_xmm) : "memory");
    for (int i = 0; i < 300; i++) {
        v = v * mul + add;
        if ((i % 10) == 0) {
            uint64_t got_xmm = 0;
            sched_yield();
            __asm__ volatile ("movq %%xmm7, %0" : "=r"(got_xmm) : : "memory");
            if (got_xmm != expected_xmm)
                ok = 0;
        }
    }
    double ref = t41_calc_ref(ctx->id);
    double diff = v - ref;
    if (diff < 0.0)
        diff = -diff;
    if (diff > 1e-9)
        ok = 0;
    ctx->result = v;
    __atomic_store_n(&ctx->ok, ok, __ATOMIC_RELEASE);
    return 0;
}

static void join_clone_ctid(volatile int *ctid)
{
    for (;;) {
        int val = __atomic_load_n(ctid, __ATOMIC_ACQUIRE);
        if (val == 0)
            break;
        (void)tsk_futex((volatile uint32_t *)ctid, FUTEX_WAIT, (uint32_t)val, NULL, NULL, 0u);
    }
}

static long linux_openat(int dir, const char *path, int flags)
{
    return __syscall4(257, dir, (intptr_t)path, flags, 0600);
}

static int openat_reads_marker(int dir, const char *path)
{
    int fd = linux_openat(dir, path, 0);
    if (fd < 0)
        return 0;
    char byte;
    int ok = read(fd, &byte, 1) == 1 && byte == 'o';
    return close(fd) == 0 && ok;
}

typedef struct openat_thread_ctx {
    int dirfd;
    volatile int ok;
} openat_thread_ctx_t;

static int openat_thread_worker(void *arg)
{
    openat_thread_ctx_t *ctx = (openat_thread_ctx_t *)arg;
    int ok = 1;

    for (int i = 0; i < 32; i++) {
        test_linux_x86_64_stat_t st;
        char buf[4];
        if (linux_readlinkat(ctx->dirfd, "link", buf, sizeof(buf)) != 4 ||
            memcmp(buf, "file", 4) != 0 || !openat_reads_marker(ctx->dirfd, "file") ||
            linux_newfstatat(ctx->dirfd, "file", &st, 0) != 0 || st.st_size != 1) {
            ok = 0;
            break;
        }
    }
    __atomic_store_n(&ctx->ok, ok, __ATOMIC_RELEASE);
    return 0;
}

static int openat_shared_files(int dir)
{
    void *stack = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (stack == MAP_FAILED)
        return 0;
    openat_thread_ctx_t ctx = { .dirfd = dir };
    int ptid = 0, ctid = 0;
    int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD |
                CLONE_PARENT_SETTID | CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID;
    int tid = tsk_clone(openat_thread_worker, (char *)stack + 16384, flags,
                        &ctx, &ptid, NULL, &ctid);
    int ok = tid > 0 && tid == ptid;
    for (int i = 0; ok && i < 32; i++) {
        const char *a = "/tmp/at-moved/sub";
        const char *b = "/tmp/at-moved/other";
        int copy = dup(dir);
        ok = copy >= 0 && rename(i % 2 ? b : a, i % 2 ? a : b) == 0 &&
             openat_reads_marker(copy, "file");
        if (copy >= 0)
            close(copy);
    }
    if (tid > 0)
        join_clone_ctid(&ctid);
    munmap(stack, 16384);
    return ok && __atomic_load_n(&ctx.ok, __ATOMIC_ACQUIRE);
}

/* Exercise the inherited description with a different effective uid.
 * Only the disposable worker copy changes ownership and execution mode. */
static int openat_permissions(int dir)
{
    const char *worker = "/tmp/at-worker";
    int src = open("/bin/TSYSC.ELF", O_RDONLY);
    int dst = open(worker, O_WRONLY | O_CREAT | O_EXCL, 0700);
    int ok = src >= 0 && dst >= 0;
    char buf[4096];
    while (ok) {
        ssize_t n = read(src, buf, sizeof(buf));
        if (!n)
            break;
        ok = n > 0 && write(dst, buf, n) == n;
    }
    if (src >= 0)
        close(src);
    if (dst < 0)
        return 0;
    close(dst);
    ok = ok && chown(worker, 42, 42) == 0 && chmod(worker, 04755) == 0;
    pid_t pid = ok ? fork() : -1;
    if (pid == 0) {
        char number[16];
        sprintf(number, "%d", dir);
        char *const args[] = { (char *)worker, "--openat-access", number, NULL };
        execve(worker, args, NULL);
        _exit(99);
    }
    int status;
    ok = pid > 0 && waitpid(pid, &status, 0) == pid &&
         WIFEXITED(status) && WEXITSTATUS(status) == 0;
    return unlink(worker) == 0 && ok;
}

enum {
    LINUX_DIRECTORY = 0x10000,
    LINUX_NOFOLLOW = 0x20000,
    LINUX_CLOEXEC = 0x80000,
    LINUX_PATH = 0x200000,
    EMPTY_PATH = 0x1000
};

/* Run in the existing unprivileged exec worker. The final object need not
 * be readable or searchable, but each intermediate component must be. */
static int path_only_access(int dir)
{
    int file = linux_openat(dir, "file", LINUX_PATH);
    int priv = open("/tmp/at-moved/sub/private", O_PATH | O_DIRECTORY);
    struct stat st;
    int ok = file >= 0 && priv >= 0 && fstat(file, &st) == 0 && S_ISREG(st.st_mode) &&
             linux_openat(priv, "child", LINUX_PATH) == -EACCES &&
             linux_openat(dir, "private/child", LINUX_PATH) == -EACCES &&
             open("/tmp/at-moved/sub/private/child", O_PATH) == -1 && errno == EACCES;
    return ok && close(file) == 0 && close(priv) == 0;
}

/* The setuid worker owns its executable but neither root-owned test object. */
static int utimensat_access(int dir)
{
    const struct timespec explicit[2] = {{100, 0}, {200, 0}};
    const struct timespec now[2] = {{0, UTIME_NOW}, {0, UTIME_NOW}};
    const struct timespec mixed[2] = {{0, UTIME_NOW}, {0, UTIME_OMIT}};
    struct stat st;
    return utimensat(dir, "private/child", NULL, 0) == -1 && errno == EACCES &&
           utimensat(dir, "file", NULL, 0) == -1 && errno == EACCES &&
           utimensat(dir, "file", explicit, 0) == -1 && errno == EPERM &&
           utimensat(dir, "writable", NULL, 0) == 0 &&
           utimensat(dir, "writable", now, 0) == 0 &&
           utimensat(dir, "writable", mixed, 0) == -1 && errno == EPERM &&
           utimensat(dir, "writable", explicit, 0) == -1 && errno == EPERM &&
           utimensat(AT_FDCWD, "/tmp/at-worker", explicit, 0) == 0 &&
           stat("/tmp/at-worker", &st) == 0 && st.st_atime == 100 && st.st_mtime == 200;
}

static const char *test_utimensat(void)
{
    const char *base = "/tmp/ts-time";
    const char *moved = "/tmp/ts-time-moved";
    const char *file = "/tmp/ts-time-moved/file";
    const char *link = "/tmp/ts-time-moved/link";
    const char *bad = (const char *)(uintptr_t)0xffffffff80000000ULL;
    const struct timespec explicit[2] = {{-3, 999999999}, {5000000000LL, 1}};
    const struct timespec extremes[2] = {{INT64_MIN, 0}, {INT64_MAX, 0}};
    const struct timespec omit[2] = {{INT64_MIN, UTIME_OMIT}, {INT64_MAX, UTIME_OMIT}};
    const struct timespec mixed[2] = {{INT64_MAX, UTIME_NOW}, {INT64_MIN, UTIME_OMIT}};
    struct timespec invalid[2] = {{123, 0}, {456, 1000000000}};
    struct timespec before, after;
    struct stat st;
    test_linux_x86_64_stat_t meta;

    if (mkdir(base, 0700) != 0)
        return "mkdir";
    int dir = open(base, O_DIRECTORY | O_PATH);
    int fd = openat(dir, "file", O_CREAT | O_EXCL | O_RDWR, 0600);
    int copy = dup(dir);
    if (dir < 0 || fd < 0 || copy < 0 || close(dir) != 0 ||
        utimensat(dir, "file", NULL, 0) != -1 || errno != EBADF ||
        rename(base, moved) != 0 || mkdir(base, 0700) != 0 || symlink("file", link) != 0)
        return "directory descriptor setup";
    if (utimensat(copy, "link", explicit, 0) != 0 || fstat(fd, &st) != 0 ||
        st.st_atime != -3 || st.st_mtime != 5000000000LL ||
        utimensat(999, link, extremes, AT_SYMLINK_NOFOLLOW) != 0 ||
        lstat(link, &st) != 0 || st.st_atime != INT64_MIN || st.st_mtime != INT64_MAX ||
        linux_newfstatat(copy, "file", &meta, 0) != 0 || meta.st_atim.tv_sec != -3 ||
        meta.st_mtim.tv_sec != 5000000000LL || meta.st_atim.tv_nsec || meta.st_mtim.tv_nsec)
        return "follow, no-follow or whole-second conversion";
    if (__syscall4(SYS_utimensat, AT_FDCWD, 0, 0, 0) != -EFAULT ||
        __syscall4(SYS_utimensat, fd, 0, 0, AT_SYMLINK_NOFOLLOW) != -EINVAL ||
        utimensat(fd, NULL, NULL, 0) != -1 || errno != EINVAL ||
        utimensat(copy, bad, NULL, 0) != -1 || errno != EFAULT ||
        utimensat(copy, "file", (const struct timespec *)bad, 0) != -1 || errno != EFAULT ||
        utimensat(copy, "file", NULL, 0x40000000) != -1 || errno != EINVAL ||
        utimensat(fd, "file", NULL, 0) != -1 || errno != ENOTDIR ||
        utimensat(copy, "", NULL, 0) != -1 || errno != ENOENT ||
        utimensat(copy, "file", invalid, 0) != -1 || errno != EINVAL)
        return "bad pointer, flags, descriptor, path or nanoseconds";
    invalid[0].tv_nsec = -1;
    invalid[1].tv_nsec = 0;
    if (futimens(fd, invalid) != -1 || errno != EINVAL ||
        utimensat(copy, "missing", omit, 0) != 0 || futimens(fd, omit) != 0 ||
        fstat(fd, &st) != 0 || st.st_atime != -3 || st.st_mtime != 5000000000LL ||
        st.st_ctime != meta.st_ctim.tv_sec)
        return "invalid or omitted times changed metadata";
    if (clock_gettime(CLOCK_REALTIME, &before) != 0 ||
        utimensat(AT_FDCWD, file, mixed, 0) != 0 || fstat(fd, &st) != 0 ||
        clock_gettime(CLOCK_REALTIME, &after) != 0 || st.st_atime < before.tv_sec ||
        st.st_atime > after.tv_sec || st.st_mtime != 5000000000LL || st.st_ctime != st.st_atime)
        return "NOW and OMIT";
    int pathfd = open(file, O_PATH);
    if (pathfd < 0 || futimens(pathfd, explicit) != -1 || errno != EBADF ||
        utimensat(pathfd, "", extremes, AT_EMPTY_PATH) != 0 ||
        fstat(fd, &st) != 0 || st.st_atime != INT64_MIN || st.st_mtime != INT64_MAX ||
        close(pathfd) != 0 || unlink(file) != 0 ||
        utimensat(copy, "link", NULL, 0) != -1 || errno != ENOENT ||
        utimensat(copy, "link", explicit, AT_SYMLINK_NOFOLLOW) != 0 ||
        lstat(link, &st) != 0 || st.st_atime != -3 || st.st_mtime != 5000000000LL)
        return "path descriptor or dangling link";
    if (futimens(fd, NULL) != 0 || fstat(fd, &st) != 0 ||
        clock_gettime(CLOCK_REALTIME, &after) != 0 || st.st_atime < before.tv_sec ||
        st.st_atime > after.tv_sec || st.st_atime != st.st_mtime || st.st_mtime != st.st_ctime ||
        close(fd) != 0 || futimens(fd, NULL) != -1 || errno != EBADF)
        return "unlinked or closed descriptor";
    if (close(copy) != 0 || unlink(link) != 0 || rmdir(base) != 0 || rmdir(moved) != 0)
        return "cleanup";
    return NULL;
}

static const char *test_path_only(void)
{
    const char *root = "/tmp/ts-path";
    const char *moved = "/tmp/ts-path-moved";
    const char *bad = (const char *)(uintptr_t)0xffffffff80000000ULL;
    struct stat orig, st;
    test_linux_x86_64_stat_t meta;
    char buf[64] = {0};
    if (mkdir(root, 0700) != 0)
        return "mkdir";
    int dir = open(root, O_PATH | O_DIRECTORY | O_CLOEXEC);
    int data = openat(dir, "file", O_CREAT | O_EXCL | O_RDWR, 0600);
    if (dir < 0 || data < 0 || write(data, "o", 1) != 1 || fstat(data, &orig) != 0 ||
        close(data) != 0 || symlink("file", "/tmp/ts-path/link") != 0)
        return "directory-relative creation";
    int copy = dup(dir);
    if (copy < 0 || fcntl(dir, F_GETFD, 0) != FD_CLOEXEC || fcntl(copy, F_GETFD, 0) != 0 ||
        close(dir) != 0 || linux_openat(dir, "file", LINUX_PATH) != -EBADF ||
        rename(root, moved) != 0 || mkdir(root, 0700) != 0 || !openat_reads_marker(copy, "file") ||
        linux_readlinkat(copy, "link", buf, sizeof(buf)) != 4 || memcmp(buf, "file", 4) ||
        linux_newfstatat(copy, "link", &meta, 0) != 0 || !same_metadata(&meta, &orig))
        return "renamed directory duplicate";

    int fd = openat(copy, "link", O_PATH | O_TRUNC | O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0 || fcntl(fd, F_GETFL) != O_PATH ||
        linux_openat(copy, "missing", LINUX_PATH | 0x40) != -ENOENT ||
        linux_openat(copy, "file", LINUX_PATH | LINUX_DIRECTORY) != -ENOTDIR ||
        linux_openat(copy, "link", LINUX_PATH | LINUX_DIRECTORY | LINUX_NOFOLLOW) != -ENOTDIR ||
        linux_openat(fd, "child", LINUX_PATH) != -ENOTDIR ||
        linux_openat(copy, bad, LINUX_PATH) != -EFAULT || open(bad, O_PATH) != -1 || errno != EFAULT)
        return "ignored flags, path validation or type checks";
    if (rename("/tmp/ts-path-moved/file", "/tmp/ts-path-moved/renamed") != 0 ||
        fstat(fd, &st) != 0 || st.st_ino != orig.st_ino || st.st_size != 1 ||
        linux_newfstatat(fd, "", &meta, EMPTY_PATH) != 0 || !same_metadata(&meta, &orig) ||
        linux_newfstatat(fd, "", (void *)bad, EMPTY_PATH) != -EFAULT ||
        linux_readlinkat(fd, "", buf, sizeof(buf)) != -ENOENT)
        return "renamed target metadata";

    struct pollfd pfd = { .fd = fd, .events = POLLIN | POLLOUT };
    int avail;
    if (read(fd, buf, 1) != -1 || errno != EBADF || write(fd, "x", 1) != -1 || errno != EBADF ||
        lseek(fd, 0, SEEK_SET) != -1 || errno != EBADF || fsync(fd) != -1 || errno != EBADF ||
        ftruncate(fd, 0) != -1 || errno != EBADF || getdents64(copy, buf, sizeof(buf)) != -1 ||
        errno != EBADF || mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0) != MAP_FAILED || errno != EBADF)
        return "data operation on a path descriptor";
    if (__syscall6(SYS_sendto, fd, (long)buf, 1, 0, 0, 0) != -EBADF ||
        __syscall6(SYS_recvfrom, fd, (long)buf, 1, 0, 0, 0) != -EBADF)
        return "socket I/O on a path descriptor";
    if (fcntl(fd, F_SETFL, O_APPEND) != -1 || errno != EBADF ||
        fchmod(fd, 0) != -1 || errno != EBADF || fchown(fd, 42, 42) != -1 || errno != EBADF ||
        flock(fd, LOCK_EX | LOCK_NB) != -1 || errno != EBADF ||
        ioctl(fd, FIONREAD, &avail) != -1 || errno != EBADF ||
        poll(&pfd, 1, 0) != 1 || pfd.revents != POLLNVAL || close(fd) != 0)
        return "control operation on a path descriptor";

    /* The renamed target left a dangling link. Replace the original name
     * and verify the duplicate still names the old link itself. */
    int link = linux_openat(copy, "link", LINUX_PATH | LINUX_NOFOLLOW | LINUX_CLOEXEC);
    int alias = fcntl(link, F_DUPFD_CLOEXEC, 0);
    if (link < 0 || alias < 0 || fcntl(link, F_GETFD, 0) != FD_CLOEXEC ||
        fcntl(alias, F_GETFD, 0) != FD_CLOEXEC || close(link) != 0 ||
        linux_readlinkat(link, "", buf, sizeof(buf)) != -EBADF ||
        lstat("/tmp/ts-path-moved/link", &orig) != 0 ||
        rename("/tmp/ts-path-moved/link", "/tmp/ts-path-moved/old") != 0 ||
        symlink("other", "/tmp/ts-path-moved/link") != 0)
        return "link duplication and replacement";
    memset(buf, '!', sizeof(buf));
    if (fstat(alias, &st) != 0 || !S_ISLNK(st.st_mode) || st.st_ino != orig.st_ino ||
        linux_newfstatat(alias, NULL, &meta, EMPTY_PATH) != 0 || !same_metadata(&meta, &orig) ||
        linux_readlinkat(alias, "", (char *)bad, 1) != -EFAULT ||
        linux_readlinkat(alias, "", buf, 3) != 3 || memcmp(buf, "fil!", 4) ||
        linux_readlinkat(alias, "", buf, sizeof(buf)) != 4 || memcmp(buf, "file!", 5))
        return "link metadata and empty-path reads";
    if (unlink("/tmp/ts-path-moved/old") != 0 ||
        linux_readlinkat(alias, "", buf, sizeof(buf)) != 4 || memcmp(buf, "file", 4) ||
        fstat(alias, &st) != 0 || st.st_ino != orig.st_ino)
        return "unlinked link identity";
    if (close(alias) != 0 || close(copy) != 0 || unlink("/tmp/ts-path-moved/link") != 0 ||
        unlink("/tmp/ts-path-moved/renamed") != 0 ||
        rmdir(root) != 0 || rmdir(moved) != 0)
        return "cleanup";
    return NULL;
}

static int test_openat_directory(void)
{
    enum { CREATE = 0x40 | 0x80 | 2, NOFOLLOW = 0x20000 };
    const char *root = "/tmp/at-root";
    const char *nested = "/tmp/at-root/sub";
    const char *moved = "/tmp/at-moved";
    int proc = open("/proc", O_RDONLY | O_DIRECTORY);
    if (proc < 0)
        return 0;
    int ok = linux_openat(proc, "stat", 1) == -EROFS;
    close(proc);
    ok = ok && mkdir(root, 0755) == 0 && mkdir(nested, 0755) == 0;
    int dir = open(root, O_RDONLY | O_DIRECTORY);
    int child = linux_openat(dir, "sub", 0x10000);
    int fd = linux_openat(dir, "sub/file", CREATE);
    ok = ok && dir >= 0 && child >= 0 && fd >= 0 && write(fd, "o", 1) == 1 &&
         linux_openat(fd, "file", 0) == -ENOTDIR;
    if (fd >= 0)
        close(fd);
    ok = ok && symlink("file", "/tmp/at-root/sub/link") == 0 &&
         symlink("loop", "/tmp/at-root/sub/loop") == 0 &&
         linux_openat(child, "loop", 0) == -ELOOP &&
         unlink("/tmp/at-root/sub/loop") == 0 &&
         openat_reads_marker(dir, "sub/link") && openat_reads_marker(child, "../sub/file") &&
         linux_openat(child, "link", NOFOLLOW) == -ELOOP &&
         linux_openat(child, "link", CREATE) == -EEXIST &&
         linux_openat(child, "missing", 0) == -ENOENT &&
         linux_openat(child, "file/child", 0) == -ENOTDIR &&
         linux_openat(child, "file/", 0) == -ENOTDIR &&
         linux_openat(child, (const char *)(uintptr_t)0xffffffff80000000ULL, 0) == -EFAULT;
    int copy = dup(child);
    if (child >= 0)
        close(child);
    ok = ok && copy >= 0 && linux_openat(child, "file", 0) == -EBADF &&
         rename(root, moved) == 0 && mkdir(root, 0755) == 0 && mkdir(nested, 0755) == 0 &&
         openat_reads_marker(dir, "sub/file") && openat_reads_marker(copy, "file") &&
         openat_shared_files(copy) &&
         mkdir("/tmp/at-moved/sub/private", 0700) == 0 &&
         mkdir("/tmp/at-moved/sub/writable", 0700) == 0 &&
         chmod("/tmp/at-moved/sub/writable", 0777) == 0 && openat_permissions(copy) &&
         rmdir("/tmp/at-moved/sub/writable") == 0 &&
         rmdir("/tmp/at-moved/sub/private") == 0;
    if (copy >= 0)
        close(copy);
    if (dir >= 0)
        close(dir);

    /* Replacing an empty destination must detach its old description. */
    test_linux_x86_64_stat_t st;
    char link_buf[4];
    int replaced = open(nested, O_RDONLY | O_DIRECTORY);
    ok = ok && replaced >= 0 && rename("/tmp/at-moved/sub", nested) == 0 &&
         linux_readlinkat(replaced, "link", link_buf, sizeof(link_buf)) == -ENOENT &&
         linux_newfstatat(replaced, "file", &st, 0) == -ENOENT &&
         linux_openat(replaced, "file", 0) == -ENOENT &&
         linux_openat(replaced, "new", CREATE) == -ENOENT;
    if (replaced >= 0)
        close(replaced);
    return ok && unlink("/tmp/at-root/sub/link") == 0 &&
           unlink("/tmp/at-root/sub/file") == 0 && rmdir(nested) == 0 &&
           rmdir(root) == 0 && rmdir(moved) == 0;
}

static int real_main(int argc, char **argv, char **envp)
{
    (void)envp;

    if (argc >= 3 && strcmp(argv[1], "--openat-access") == 0) {
        int dir = atoi(argv[2]);
        test_linux_x86_64_stat_t st;
        char buf[8];
        return path_only_access(dir) && utimensat_access(dir) &&
               linux_readlinkat(dir, "link", buf, sizeof(buf)) == 4 &&
               linux_readlinkat(dir, "private/child", buf, sizeof(buf)) == -EACCES &&
               linux_readlinkat(-100, "/tmp/at-moved/sub/private/child", buf, sizeof(buf)) == -EACCES &&
               linux_newfstatat(dir, "file", &st, 0) == 0 &&
               linux_newfstatat(dir, "private/child", &st, 0) == -EACCES &&
               linux_openat(dir, "file", 0) == -EACCES &&
               linux_openat(dir, "new", 0x40 | 1) == -EACCES ? 0 : 1;
    }
    if (argc >= 2 && strcmp(argv[1], "--worker-flock") == 0)
        return run_worker_flock();
    if (argc >= 3 && strcmp(argv[1], "--worker-vfs") == 0)
        return run_worker_vfs(argv[2]);
    if (argc >= 2 && strcmp(argv[1], "--worker-mprotect-segv") == 0)
        return run_worker_mprotect_segv();
    if (argc >= 2 && strcmp(argv[1], "--worker-exit0") == 0)
        return run_worker_exit0();
    if (argc >= 2 && strcmp(argv[1], "--worker-block-sigkill") == 0)
        return run_worker_block_sigkill();
    if (argc >= 3 && strcmp(argv[1], "--worker-sig-ping") == 0)
        return run_worker_sig_ping(argv[2]);
    if (argc >= 2 && strcmp(argv[1], "--worker-pipe-echo") == 0)
        return run_worker_pipe_echo();
    if (argc >= 2 && strcmp(argv[1], "--worker-delayed-write") == 0)
        return run_worker_delayed_write();
    if (argc >= 2 && strcmp(argv[1], "--worker-sigpipe-dfl") == 0)
        return run_worker_sigpipe_dfl();
    if (argc >= 3 && strcmp(argv[1], "--worker-pty-job") == 0)
        return run_worker_pty_job(argv[2]);

    int passed = 0;
    int total = 50;

    /* Test 1: Stack frame alignment (rsp % 16 == 8 on function entry). */
    if ((s_entry_rsp & 0xF) != 8) {
        TSK_TEST_FAIL("syscalls", "stack_alignment", "stack frame unaligned");
        return 1;
    }
    TSK_TEST_PASS("syscalls", "stack_alignment");
    passed++;

    if (test_readlinkat() != 0)
        return 90;
    passed++;

    if (!test_readlinkat_directory()) {
        TSK_TEST_FAIL("syscalls", "readlinkat_directory", "link bytes, walk or lifetime mismatch");
        return 1;
    }
    TSK_TEST_PASS("syscalls", "readlinkat_directory");
    passed++;

    if (!test_newfstatat_directory()) {
        TSK_TEST_FAIL("syscalls", "newfstatat_directory", "metadata, link or lifetime mismatch");
        return 1;
    }
    TSK_TEST_PASS("syscalls", "newfstatat_directory");
    passed++;
    if (test_newfstatat_abi() != 0)
        return 89;
    passed++;

    /* Test 2: Process telemetry (0-argument syscalls). */
    pid_t pid = getpid();
    if (pid < 0) {
        TSK_TEST_FAIL("syscalls", "process_telemetry", "getpid failed");
        return 2;
    }
    pid_t ppid = getppid();
    if (ppid < 0) {
        TSK_TEST_FAIL("syscalls", "process_telemetry", "getppid failed");
        return 3;
    }
    if (sched_yield() != 0) {
        TSK_TEST_FAIL("syscalls", "process_telemetry", "sched_yield failed");
        return 4;
    }
    TSK_TEST_PASS("syscalls", "process_telemetry");
    passed++;

    /* Test 3: Errno handling on invalid syscall arguments. */
    errno = 0;
    int bad_fd = close(-999);
    if (bad_fd != -1 || errno == 0) {
        TSK_TEST_FAIL("syscalls", "errno_translation", "close(-999) did not set errno");
        return 5;
    }

    errno = 0;
    int bad_open = open("/nonexistent_directory/nonexistent_file_xyz", O_RDONLY);
    if (bad_open != -1 || errno != ENOENT) {
        TSK_TEST_FAIL("syscalls", "errno_translation", "open nonexistent file did not set errno = ENOENT");
        return 6;
    }

    errno = 0;
    int bad_sock = socket(9999, SOCK_STREAM, 0);
    if (bad_sock != -1 || errno != EAFNOSUPPORT) {
        TSK_TEST_FAIL("syscalls", "errno_translation", "socket(9999) did not set errno = EAFNOSUPPORT");
        return 7;
    }
    TSK_TEST_PASS("syscalls", "errno_translation");
    passed++;

    /* Test 4: Memory management (mmap/munmap). */
    errno = 0;
    void *bad_map = mmap(NULL, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (bad_map != MAP_FAILED || errno != EINVAL) {
        TSK_TEST_FAIL("syscalls", "mmap_munmap", "mmap(0) did not return MAP_FAILED with EINVAL");
        return 8;
    }

    void *mem = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) {
        TSK_TEST_FAIL("syscalls", "mmap_munmap", "mmap anonymous 4K failed");
        return 9;
    }
    char *buf = (char *)mem;
    buf[0] = 'T';
    buf[1] = 'S';
    buf[2] = 'K';
    buf[3] = '\0';
    if (buf[0] != 'T' || buf[1] != 'S' || buf[2] != 'K') {
        TSK_TEST_FAIL("syscalls", "mmap_munmap", "memory readback mismatch");
        return 10;
    }
    if (munmap(mem, 4096) != 0) {
        TSK_TEST_FAIL("syscalls", "mmap_munmap", "munmap failed");
        return 11;
    }
    TSK_TEST_PASS("syscalls", "mmap_munmap");
    passed++;

    /* Test 5: Sleep and time syscalls. */
    if (usleep(1000) != 0) {
        TSK_TEST_FAIL("syscalls", "time_sleep", "usleep failed");
        return 12;
    }
    time_t t = time(NULL);
    (void)t;
    TSK_TEST_PASS("syscalls", "time_sleep");
    passed++;

    /* Test 6: Synchronous I/O multiplexing (poll). */
    if (poll(NULL, 0, 10) != 0) {
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "poll(NULL, 0, 10) did not return 0");
        return 13;
    }
    errno = 0;
    if (poll(NULL, 1, 10) != -1 || errno != EFAULT) {
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "poll(NULL, 1, 10) did not return -1 EFAULT");
        return 13;
    }
    errno = 0;
    if (poll(NULL, 300, 10) != -1 || errno != EINVAL) {
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "poll(NULL, 300, 10) did not return -1 EINVAL");
        return 13;
    }

    int pfd[2];
    if (pipe(pfd) != 0) {
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "pipe creation failed");
        return 14;
    }

    struct pollfd pfds[2];
    pfds[0].fd = pfd[0];
    pfds[0].events = POLLIN;
    pfds[0].revents = 0;
    pfds[1].fd = pfd[1];
    pfds[1].events = POLLOUT;
    pfds[1].revents = 0;

    int poll_res = poll(pfds, 2, 0);
    if (poll_res != 1 || !(pfds[1].revents & POLLOUT) || (pfds[0].revents & POLLIN)) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "initial poll state mismatch");
        return 15;
    }

    if (write(pfd[1], "poll", 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "pipe write failed");
        return 16;
    }

    poll_res = poll(pfds, 2, 0);
    if (poll_res < 1 || !(pfds[0].revents & POLLIN)) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "poll after write did not flag POLLIN");
        return 17;
    }

    char pipe_buf[8];
    if (read(pfd[0], pipe_buf, 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "poll_multiplexing", "pipe read failed");
        return 18;
    }
    close(pfd[0]);
    close(pfd[1]);
    TSK_TEST_PASS("syscalls", "poll_multiplexing");
    passed++;

    /* Test 7: Synchronous I/O multiplexing (select). */
    if (pipe(pfd) != 0) {
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "pipe creation failed");
        return 19;
    }

    fd_set rfds, wfds;
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    FD_SET(pfd[0], &rfds);
    FD_SET(pfd[1], &wfds);

    errno = 0;
    if (select(300, &rfds, NULL, NULL, NULL) != -1 || errno != EINVAL) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "select(300, ...) did not return -1 EINVAL");
        return 19;
    }

    struct timeval tv = { .tv_sec = 0, .tv_usec = 0 };
    int maxfd = (pfd[0] > pfd[1] ? pfd[0] : pfd[1]) + 1;
    int sel_res = select(maxfd, &rfds, &wfds, NULL, &tv);
    if (sel_res <= 0 || !FD_ISSET(pfd[1], &wfds) || FD_ISSET(pfd[0], &rfds)) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "initial select state mismatch");
        return 20;
    }

    if (write(pfd[1], "selc", 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "pipe write failed");
        return 21;
    }

    FD_ZERO(&rfds);
    FD_SET(pfd[0], &rfds);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    sel_res = select(pfd[0] + 1, &rfds, NULL, NULL, &tv);
    if (sel_res != 1 || !FD_ISSET(pfd[0], &rfds)) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "select after write did not flag ready");
        return 22;
    }

    if (read(pfd[0], pipe_buf, 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        TSK_TEST_FAIL("syscalls", "select_multiplexing", "pipe read failed");
        return 23;
    }
    close(pfd[0]);
    close(pfd[1]);
    TSK_TEST_PASS("syscalls", "select_multiplexing");
    passed++;

    /* Test 8: Event notification facility (epoll). */
    int epfd = epoll_create1(0);
    if (epfd < 0) {
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_create1 failed");
        return 24;
    }

    if (pipe(pfd) != 0) {
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "pipe creation failed");
        return 25;
    }

    struct epoll_event ev;
    ev.events = EPOLLIN;
    ev.data.fd = pfd[0];

    errno = 0;
    if (epoll_ctl(epfd, EPOLL_CTL_ADD, epfd, &ev) != -1 || errno != EINVAL) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_ctl ADD epfd to itself did not return -1 EINVAL");
        return 26;
    }

    errno = 0;
    if (epoll_ctl(999, EPOLL_CTL_ADD, pfd[0], &ev) != -1 || errno != EBADF) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_ctl bad epfd did not return -1 EBADF");
        return 26;
    }

    if (epoll_ctl(epfd, EPOLL_CTL_ADD, pfd[0], &ev) != 0) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_ctl ADD failed");
        return 26;
    }

    struct epoll_event events[2];
    int ep_res = epoll_wait(epfd, events, 2, 0);
    if (ep_res != 0) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_wait on empty pipe returned events");
        return 27;
    }

    if (write(pfd[1], "epol", 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "pipe write failed");
        return 28;
    }

    ep_res = epoll_wait(epfd, events, 2, 10);
    if (ep_res != 1 || events[0].data.fd != pfd[0] || !(events[0].events & EPOLLIN)) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_wait after write mismatch");
        return 29;
    }

    if (read(pfd[0], pipe_buf, 4) != 4) {
        close(pfd[0]);
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "pipe read failed");
        return 30;
    }

    close(pfd[0]);
    int ep_closed = epoll_wait(epfd, events, 2, 0);
    if (ep_closed != 0) {
        close(pfd[1]);
        close(epfd);
        TSK_TEST_FAIL("syscalls", "epoll_facility", "epoll_wait on closed fd returned events");
        return 31;
    }

    close(pfd[1]);
    close(epfd);
    TSK_TEST_PASS("syscalls", "epoll_facility");
    passed++;

    /* Test 9: Zero-length read/write and user pointer validation. */
    {
        const char *zpath = "/tmp/test_zlen.tmp";
        int zfd = open(zpath, O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (zfd < 0) {
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "open temp file failed");
            return 32;
        }

        char zbuf[4] = {0};
        if (write(zfd, zbuf, 0) != 0 || read(zfd, zbuf, 0) != 0) {
            close(zfd);
            unlink(zpath);
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "zero-len read/write on file failed");
            return 33;
        }

        int zp[2];
        if (pipe(zp) != 0) {
            close(zfd);
            unlink(zpath);
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "pipe creation failed");
            return 34;
        }
        if (read(zp[0], zbuf, 0) != 0 || write(zp[1], zbuf, 0) != 0) {
            close(zp[0]);
            close(zp[1]);
            close(zfd);
            unlink(zpath);
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "zero-len read/write on pipe failed");
            return 35;
        }
        close(zp[0]);
        close(zp[1]);

        errno = 0;
        if (read(-1, zbuf, 0) != -1 || errno != EBADF) {
            close(zfd);
            unlink(zpath);
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "read(-1, buf, 0) did not fail EBADF");
            return 36;
        }
        errno = 0;
        if (write(-1, zbuf, 0) != -1 || errno != EBADF) {
            close(zfd);
            unlink(zpath);
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "write(-1, buf, 0) did not fail EBADF");
            return 37;
        }

        void *kptr = (void *)(uintptr_t)0xFFFFFFFF80000000ULL;
        void *unmapped_ptr = (void *)(uintptr_t)0x0000000050000000ULL;
        int ptr_ok = 1;

        errno = 0;
        if (read(zfd, kptr, 4) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (write(zfd, kptr, 4) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (read(zfd, kptr, 0) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (write(zfd, kptr, 0) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (read(zfd, NULL, 0) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (write(zfd, NULL, 0) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (read(zfd, unmapped_ptr, 4) != -1 || errno != EFAULT) ptr_ok = 0;
        errno = 0;
        if (write(zfd, unmapped_ptr, 4) != -1 || errno != EFAULT) ptr_ok = 0;

        close(zfd);
        unlink(zpath);

        if (!ptr_ok) {
            TSK_TEST_FAIL("syscalls", "zero_len_user_ptr", "bad user pointer did not return EFAULT");
            return 38;
        }
        TSK_TEST_PASS("syscalls", "zero_len_user_ptr");
        passed++;
    }

    /* Test 10: Symlink, readlink, lstat, O_NOFOLLOW, and ELOOP protection. */
    {
        const char *tgt = "/tmp/sym_target.txt";
        const char *lnk = "/tmp/sym_link.txt";
        int fd = open(tgt, O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd < 0 || write(fd, "hello", 5) != 5) {
            if (fd >= 0) close(fd);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "target create failed");
            return 39;
        }
        close(fd);

        if (symlink(tgt, lnk) != 0) {
            unlink(tgt);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "symlink failed");
            return 40;
        }

        struct stat lst, st;
        if (lstat(lnk, &lst) != 0 || !S_ISLNK(lst.st_mode)) {
            unlink(lnk);
            unlink(tgt);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "lstat did not return S_IFLNK");
            return 41;
        }
        if (stat(lnk, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != 5) {
            unlink(lnk);
            unlink(tgt);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "stat did not follow symlink");
            return 42;
        }

        char rbuf[64];
        memset(rbuf, 0, sizeof(rbuf));
        ssize_t rl = readlink(lnk, rbuf, sizeof(rbuf) - 1);
        if (rl != (ssize_t)strlen(tgt) || strcmp(rbuf, tgt) != 0) {
            unlink(lnk);
            unlink(tgt);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "readlink mismatch");
            return 43;
        }

        errno = 0;
        if (open(lnk, O_RDONLY | O_NOFOLLOW) != -1 || errno != ELOOP) {
            unlink(lnk);
            unlink(tgt);
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "O_NOFOLLOW did not return ELOOP");
            return 44;
        }

        unlink(lnk);
        unlink(tgt);

        if (symlink("/tmp/loop_b", "/tmp/loop_a") != 0 ||
            symlink("/tmp/loop_a", "/tmp/loop_b") != 0) {
            unlink("/tmp/loop_a");
            unlink("/tmp/loop_b");
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "loop symlink creation failed");
            return 45;
        }

        errno = 0;
        if (stat("/tmp/loop_a", &st) != -1 || errno != ELOOP) {
            unlink("/tmp/loop_a");
            unlink("/tmp/loop_b");
            TSK_TEST_FAIL("syscalls", "symlink_eloop", "symlink loop did not return ELOOP");
            return 46;
        }

        unlink("/tmp/loop_a");
        unlink("/tmp/loop_b");
        TSK_TEST_PASS("syscalls", "symlink_eloop");
        passed++;
    }

    /* Test 11: POSIX metadata (umask, chmod, fchmod, chown, fchown, access, truncate, ftruncate). */
    {
        const char *mpath = "/tmp/meta_test.txt";
        mode_t old_um = umask(0077);
        int fd = open(mpath, O_RDWR | O_CREAT | O_TRUNC, 0666);
        umask(old_um);
        if (fd < 0) {
            TSK_TEST_FAIL("syscalls", "posix_metadata", "open failed");
            return 47;
        }
        struct stat st;
        if (fstat(fd, &st) != 0 || (st.st_mode & 0777) != 0600) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "umask 0077 not applied");
            return 48;
        }

        if (chmod(mpath, 0755 | S_ISUID) != 0 || stat(mpath, &st) != 0 ||
            (st.st_mode & 07777) != (0755 | S_ISUID)) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "chmod failed");
            return 49;
        }

        if (fchmod(fd, 0640) != 0 || fstat(fd, &st) != 0 || (st.st_mode & 0777) != 0640) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "fchmod failed");
            return 50;
        }

        if (chown(mpath, 1000, 1001) != 0 || stat(mpath, &st) != 0 ||
            st.st_uid != 1000 || st.st_gid != 1001) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "chown failed");
            return 51;
        }

        if (fchown(fd, 0, 0) != 0 || fstat(fd, &st) != 0 ||
            st.st_uid != 0 || st.st_gid != 0) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "fchown failed");
            return 52;
        }

        if (access(mpath, F_OK | R_OK | W_OK) != 0) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "access failed");
            return 53;
        }

        if (write(fd, "12345678", 8) != 8 || ftruncate(fd, 3) != 0 ||
            fstat(fd, &st) != 0 || st.st_size != 3) {
            close(fd);
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "ftruncate shrink failed");
            return 54;
        }

        close(fd);
        if (truncate(mpath, 10) != 0 || stat(mpath, &st) != 0 || st.st_size != 10) {
            unlink(mpath);
            TSK_TEST_FAIL("syscalls", "posix_metadata", "truncate grow failed");
            return 55;
        }

        unlink(mpath);
        TSK_TEST_PASS("syscalls", "posix_metadata");
        passed++;
    }

    /* Test 12: getdents64 and opendir/readdir/closedir. */
    {
        mkdir("/tmp/dtest", 0755);
        int fd1 = open("/tmp/dtest/regfile", O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd1 >= 0) close(fd1);
        mkdir("/tmp/dtest/subdir", 0755);
        symlink("/tmp/dtest/regfile", "/tmp/dtest/symfile");

        DIR *d = opendir("/tmp/dtest");
        if (!d) {
            TSK_TEST_FAIL("syscalls", "getdents64_dirent", "opendir failed");
            return 56;
        }
        int saw_dot = 0, saw_dotdot = 0, saw_reg = 0, saw_sub = 0, saw_sym = 0;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 && de->d_type == DT_DIR) saw_dot = 1;
            else if (strcmp(de->d_name, "..") == 0 && de->d_type == DT_DIR) saw_dotdot = 1;
            else if (strcmp(de->d_name, "regfile") == 0 && de->d_type == DT_REG) saw_reg = 1;
            else if (strcmp(de->d_name, "subdir") == 0 && de->d_type == DT_DIR) saw_sub = 1;
            else if (strcmp(de->d_name, "symfile") == 0 && de->d_type == DT_LNK) saw_sym = 1;
        }
        closedir(d);

        unlink("/tmp/dtest/symfile");
        unlink("/tmp/dtest/regfile");
        rmdir("/tmp/dtest/subdir");
        rmdir("/tmp/dtest");

        if (!saw_dot || !saw_dotdot || !saw_reg || !saw_sub || !saw_sym) {
            TSK_TEST_FAIL("syscalls", "getdents64_dirent", "missing dirent entries or wrong d_type");
            return 57;
        }
        TSK_TEST_PASS("syscalls", "getdents64_dirent");
        passed++;
    }

    /* Test 13: >128 open FDs & >32 pipes/sockets decoupling. */
    {
        int fds[180];
        int opened = 0;
        for (int i = 0; i < 180; i++) {
            fds[i] = open("/dev/null", O_RDWR);
            if (fds[i] < 0)
                break;
            opened++;
        }
        for (int i = 0; i < opened; i++)
            close(fds[i]);

        if (opened < 150) {
            TSK_TEST_FAIL("syscalls", "fd_scaling_decouple", "could not open >=150 FDs");
            return 58;
        }

        int pipes[40][2];
        int p_opened = 0;
        for (int i = 0; i < 40; i++) {
            if (pipe(pipes[i]) != 0)
                break;
            p_opened++;
        }
        int p_ok = (p_opened == 40);
        if (p_ok) {
            char ch = 'X';
            if (write(pipes[39][1], &ch, 1) != 1 || read(pipes[39][0], &ch, 1) != 1 || ch != 'X')
                p_ok = 0;
        }
        for (int i = 0; i < p_opened; i++) {
            close(pipes[i][0]);
            close(pipes[i][1]);
        }
        if (!p_ok) {
            TSK_TEST_FAIL("syscalls", "fd_scaling_decouple", "could not open 40 concurrent pipes");
            return 59;
        }

        /* Also test >32 AF_UNIX stream connections. */
        int srv = socket(AF_UNIX, SOCK_STREAM, 0);
        struct sockaddr_un ua;
        memset(&ua, 0, sizeof(ua));
        ua.sun_family = AF_UNIX;
        strcpy(ua.sun_path, "/tmp/scale_sock");
        int s_ok = (srv >= 0 && bind(srv, (struct sockaddr *)&ua, sizeof(ua)) == 0 && listen(srv, 16) == 0);
        int cli_fds[36];
        int acc_fds[36];
        int s_cnt = 0;
        if (s_ok) {
            for (int i = 0; i < 36; i++) {
                cli_fds[i] = socket(AF_UNIX, SOCK_STREAM, 0);
                if (cli_fds[i] < 0 || connect(cli_fds[i], (struct sockaddr *)&ua, sizeof(ua)) != 0)
                    break;
                if (i < 4) {
                    struct sockaddr peer;
                    memset(&peer, 0x5a, sizeof(peer));
                    socklen_t capacity = i == 3 ? sizeof(peer) : (socklen_t)i;
                    socklen_t length = capacity;
                    if (i == 0) {
                        int bad = accept(srv, &peer, NULL);
                        if (bad >= 0 || errno != EFAULT) {
                            if (bad >= 0) close(bad);
                            close(cli_fds[i]);
                            s_ok = 0;
                            break;
                        }
                    }
                    acc_fds[i] = accept(srv, &peer, &length);
                    const uint16_t family = AF_UNIX;
                    if (length != sizeof(family))
                        s_ok = 0;
                    for (size_t j = 0; j < sizeof(peer); j++) {
                        unsigned char expected = (j < capacity && j < sizeof(family))
                            ? ((const unsigned char *)&family)[j] : 0x5a;
                        if (((unsigned char *)&peer)[j] != expected)
                            s_ok = 0;
                    }
                } else {
                    acc_fds[i] = accept(srv, NULL, NULL);
                }
                if (acc_fds[i] < 0) {
                    close(cli_fds[i]);
                    break;
                }
                s_cnt++;
            }
        }
        if (s_cnt < 36)
            s_ok = 0;
        for (int i = 0; i < s_cnt; i++) {
            close(cli_fds[i]);
            close(acc_fds[i]);
        }
        /* Race blocking accept against new connections. Each client waits
         * for its own byte before initiating the next connection. */
        if (s_ok) {
            pid_t pid = fork();
            if (pid == 0) {
                close(srv);
                for (int i = 0; i < 64; i++) {
                    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
                    unsigned char value;
                    if (fd < 0 || connect(fd, (struct sockaddr *)&ua, sizeof(ua)) ||
                        read(fd, &value, 1) != 1 || value != i)
                        _exit(1);
                    close(fd);
                }
                _exit(0);
            }
            if (pid < 0)
                s_ok = 0;
            for (int i = 0; s_ok && i < 64; i++) {
                int fd = accept(srv, NULL, NULL);
                unsigned char value = i;
                if (fd < 0 || write(fd, &value, 1) != 1)
                    s_ok = 0;
                if (fd >= 0)
                    close(fd);
            }
            if (pid > 0 && wait_child_ok(pid) != 0)
                s_ok = 0;
        }
        if (srv >= 0)
            close(srv);
        if (!s_ok) {
            TSK_TEST_FAIL("syscalls", "fd_scaling_decouple", "concurrent socket or blocking accept failed");
            return 60;
        }

        TSK_TEST_PASS("syscalls", "fd_scaling_decouple");
        passed++;
    }

    /* Test 14: Cross-process per-inode flock blocking & conflict resolution. */
    {
        int fd = open("/tmp/flock_test.dat", O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd < 0 || write(fd, "INIT____", 8) != 8) {
            if (fd >= 0) close(fd);
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "init file failed");
            return 61;
        }
        if (flock(fd, LOCK_EX) != 0) {
            close(fd);
            unlink("/tmp/flock_test.dat");
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "parent LOCK_EX failed");
            return 62;
        }

        int dup_fd = dup(fd);
        unlink("/tmp/flock_ready");
        char *wargs[] = { "/bin/TSYSC.ELF", "--worker-flock", NULL };
        pid_t cpid = spawn("/bin/TSYSC.ELF", wargs, NULL);
        if (cpid < 0) {
            close(dup_fd);
            close(fd);
            unlink("/tmp/flock_test.dat");
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "spawn worker failed");
            return 63;
        }

        for (int wi = 0; wi < 400; wi++) {
            if (access("/tmp/flock_ready", F_OK) == 0)
                break;
            usleep(5000);
        }
        usleep(20000);
        /* Closing dup_fd must NOT release the flock held by the open file description! */
        close(dup_fd);
        usleep(20000);

        char rbuf[16];
        memset(rbuf, 0, sizeof(rbuf));
        lseek(fd, 0, SEEK_SET);
        read(fd, rbuf, 8);
        if (memcmp(rbuf, "INIT____", 8) != 0) {
            close(fd);
            wait_child_ok(cpid);
            unlink("/tmp/flock_ready");
            unlink("/tmp/flock_test.dat");
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "child wrote before final close/unlock");
            return 64;
        }

        /* Final close releases the flock so blocked child acquires LOCK_EX and writes CHILD_OK. */
        close(fd);
        if (wait_child_ok(cpid) != 0) {
            unlink("/tmp/flock_ready");
            unlink("/tmp/flock_test.dat");
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "worker failed");
            return 65;
        }
        unlink("/tmp/flock_ready");

        fd = open("/tmp/flock_test.dat", O_RDONLY);
        memset(rbuf, 0, sizeof(rbuf));
        if (fd < 0 || read(fd, rbuf, 8) != 8 || memcmp(rbuf, "CHILD_OK", 8) != 0) {
            if (fd >= 0) close(fd);
            unlink("/tmp/flock_test.dat");
            TSK_TEST_FAIL("syscalls", "flock_cross_process", "child update missing");
            return 66;
        }
        close(fd);
        unlink("/tmp/flock_test.dat");
        TSK_TEST_PASS("syscalls", "flock_cross_process");
        passed++;
    }

    /* Test 15: Concurrent VFS operations and repeated mount/large-file stress. */
    {
        char *w1[] = { "/bin/TSYSC.ELF", "--worker-vfs", "w1", NULL };
        char *w2[] = { "/bin/TSYSC.ELF", "--worker-vfs", "w2", NULL };
        pid_t p1 = spawn("/bin/TSYSC.ELF", w1, NULL);
        pid_t p2 = spawn("/bin/TSYSC.ELF", w2, NULL);
        int stress_ok = (p1 > 0 && p2 > 0);
        const char *failure_stage = "concurrent file workers failed";

        unsigned char expected[STRESS_CHUNK];

        for (int cycle = 0; cycle < STRESS_CYCLES && stress_ok; cycle++) {
            if (mkdir("/tmp/mnt_test", 0755) != 0) {
                failure_stage = "mountpoint mkdir failed";
                stress_ok = 0;
                break;
            }
            if (mount("none", "/tmp/mnt_test", "tmpfs", 0, NULL) != 0) {
                failure_stage = "tmpfs mount failed";
                stress_ok = 0;
                (void)rmdir("/tmp/mnt_test");
                break;
            }

            int fd = open("/tmp/mnt_test/payload.bin", O_RDWR | O_CREAT | O_TRUNC, 0644);
            if (fd < 0) {
                failure_stage = "payload open failed";
                stress_ok = 0;
                (void)umount2("/tmp/mnt_test", MNT_DETACH);
                (void)rmdir("/tmp/mnt_test");
                break;
            }

            /* A live descriptor must keep the mounted filesystem busy. */
            errno = 0;
            int busy_ok = (umount2("/tmp/mnt_test", 0) == -1 && errno == EBUSY);
            if (!busy_ok) {
                failure_stage = "open-file unmount did not return EBUSY";
                stress_ok = 0;
            }

            for (size_t block = 0; block < STRESS_BLOCKS && stress_ok; block++) {
                fill_vfs_stress_block(expected, block, cycle);
                if (write(fd, expected, sizeof(expected)) != (ssize_t)sizeof(expected))
                    stress_ok = 0;
            }
            if (!stress_ok && busy_ok)
                failure_stage = "large payload write failed";

            size_t failed_block = 0;
            if (stress_ok && !verify_vfs_stress_readback(fd, cycle, &failed_block, &failure_stage)) {
                printf("[TEST] syscalls.concurrent_vfs_mount readback block=%zu\n", failed_block);
                stress_ok = 0;
            }

            if (stress_ok && ftruncate(fd, STRESS_BYTES / 2) != 0) {
                failure_stage = "payload truncate failed";
                stress_ok = 0;
            }
            struct stat st;
            if (stress_ok && (fstat(fd, &st) != 0 || st.st_size != STRESS_BYTES / 2)) {
                failure_stage = "truncated payload size mismatch";
                stress_ok = 0;
            }
            close(fd);

            /* Read-only descriptors must reject writes, and the truncated size must persist. */
            if (stress_ok) {
                int rofd = open("/tmp/mnt_test/payload.bin", O_RDONLY);
                if (rofd < 0) {
                    failure_stage = "read-only payload open failed";
                    stress_ok = 0;
                } else {
                    errno = 0;
                    if (write(rofd, "x", 1) != -1 || errno != EBADF) {
                        failure_stage = "read-only write did not return EBADF";
                        stress_ok = 0;
                    }
                    if (stress_ok && (fstat(rofd, &st) != 0 || st.st_size != STRESS_BYTES / 2)) {
                        failure_stage = "read-only descriptor size mismatch";
                        stress_ok = 0;
                    }
                    close(rofd);
                }
            }

            if (unlink("/tmp/mnt_test/payload.bin") != 0) {
                failure_stage = "payload unlink failed";
                stress_ok = 0;
            }
            int umount_result = umount2("/tmp/mnt_test", 0);
            if (umount_result != 0) {
                failure_stage = "tmpfs unmount failed after closing files";
                stress_ok = 0;
            }
            if (rmdir("/tmp/mnt_test") != 0) {
                failure_stage = "mountpoint rmdir failed";
                stress_ok = 0;
            }
        }

        int c1 = (p1 > 0) ? wait_child_ok(p1) : -1;
        int c2 = (p2 > 0) ? wait_child_ok(p2) : -1;
        if (c1 != 0 || c2 != 0) {
            failure_stage = "concurrent file workers failed";
            stress_ok = 0;
        }

        if (!stress_ok) {
            TSK_TEST_FAIL("syscalls", "concurrent_vfs_mount", failure_stage);
            return 68;
        }
        TSK_TEST_PASS("syscalls", "concurrent_vfs_mount");
        passed++;
    }

    /* Test 16: Negative user pointer tests across new syscalls (-EFAULT). */
    {
        void *kptr = (void *)(uintptr_t)0xFFFFFFFF80000000ULL;
        void *unmapped_ptr = (void *)(uintptr_t)0x0000000050000000ULL;
        char sbuf[16];
        struct stat st;
        int ok = 1;

        errno = 0; if (stat((const char *)kptr, &st) != -1 || errno != EFAULT) ok = 0;
        if (__syscall2(SYS_stat, (int64_t)(uintptr_t)"/tmp", (int64_t)(uintptr_t)kptr) != -EFAULT) ok = 0;
        errno = 0; if (lstat((const char *)unmapped_ptr, &st) != -1 || errno != EFAULT) ok = 0;
        if (__syscall2(SYS_lstat, (int64_t)(uintptr_t)"/tmp", (int64_t)(uintptr_t)unmapped_ptr) != -EFAULT) ok = 0;
        if (__syscall2(SYS_fstat, 0, (int64_t)(uintptr_t)kptr) != -EFAULT) ok = 0;
        errno = 0; if (readlink((const char *)kptr, sbuf, sizeof(sbuf)) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (readlink("/tmp", (char *)kptr, sizeof(sbuf)) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (readlink("/tmp", (char *)unmapped_ptr, 8) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (getdents64(0, kptr, 64) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (getdents64(0, unmapped_ptr, 64) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (chmod((const char *)kptr, 0644) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (chown((const char *)unmapped_ptr, 0, 0) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (symlink((const char *)kptr, "/tmp/x") != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (access((const char *)kptr, F_OK) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (truncate((const char *)kptr, 0) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (mount("none", (const char *)kptr, "tmpfs", 0, NULL) != -1 || errno != EFAULT) ok = 0;
        errno = 0; if (umount2((const char *)kptr, 0) != -1 || errno != EFAULT) ok = 0;

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "negative_user_ptrs", "syscall accepted invalid user pointer");
            return 69;
        }
        TSK_TEST_PASS("syscalls", "negative_user_ptrs");
        passed++;
    }

    /* Test 17: Page cache procfs telemetry check. */
    {
        int pfd_pc = open("/proc/pagecache", O_RDONLY);
        char pcbuf[512];
        ssize_t n = 0;
        if (pfd_pc >= 0) {
            n = read(pfd_pc, pcbuf, sizeof(pcbuf) - 1);
            close(pfd_pc);
        }
        if (n <= 0) {
            TSK_TEST_FAIL("syscalls", "pagecache_proc", "failed to read /proc/pagecache");
            return 70;
        }
        pcbuf[n] = '\0';
        if (!strstr(pcbuf, "max_pages ") || !strstr(pcbuf, "evictions ")) {
            TSK_TEST_FAIL("syscalls", "pagecache_proc", "missing fields in /proc/pagecache");
            return 71;
        }
        TSK_TEST_PASS("syscalls", "pagecache_proc");
        passed++;
    }

    /* Test 18: mprotect, MAP_FIXED, split/merge stress, and PROT_READ SIGSEGV isolation. */
    {
        int ok = 1;
        errno = 0;
        if (mprotect((void *)0x80000123ULL, 4096, PROT_READ) != -1 || errno != EINVAL)
            ok = 0;
        errno = 0;
        if (mprotect((void *)0x50000000ULL, 4096, PROT_READ) != -1 || errno != ENOMEM)
            ok = 0;
        errno = 0;
        if (mprotect((void *)0xFFFFFFFF80000000ULL, 4096, PROT_READ) != -1 || errno != ENOMEM)
            ok = 0;
        errno = 0;
        if (mmap((void *)0x80000123ULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED ||
            errno != EINVAL)
            ok = 0;
        errno = 0;
        if (mmap((void *)0xFFFFFFFF80000000ULL, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED ||
            errno != ENOMEM)
            ok = 0;

        /* MAP_FIXED replacement + rapid split/merge churn. */
        for (int iter = 0; iter < 50 && ok; iter++) {
            uint8_t *reg = (uint8_t *)mmap(NULL, 4 * 4096, PROT_READ | PROT_WRITE,
                                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (reg == MAP_FAILED) {
                ok = 0;
                break;
            }
            reg[0] = 0xAA;
            reg[4096] = 0xBB;
            reg[2 * 4096] = 0xCC;
            reg[3 * 4096] = 0xDD;

            if (mprotect(reg + 4096, 2 * 4096, PROT_READ) != 0) {
                ok = 0;
                munmap(reg, 4 * 4096);
                break;
            }
            if (reg[4096] != 0xBB || reg[2 * 4096] != 0xCC)
                ok = 0;
            if (mprotect(reg + 4096, 2 * 4096, PROT_READ | PROT_WRITE) != 0) {
                ok = 0;
                munmap(reg, 4 * 4096);
                break;
            }
            reg[4096] = 0xEE;

            void *rep = mmap(reg + 4096, 4096, PROT_READ | PROT_WRITE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
            if (rep != (void *)(reg + 4096) || reg[0] != 0xAA || reg[4096] != 0)
                ok = 0;

            if (munmap(reg, 4 * 4096) != 0)
                ok = 0;
        }

        if (ok) {
            char *wargs[] = { "/bin/TSYSC.ELF", "--worker-mprotect-segv", NULL };
            pid_t cpid = spawn("/bin/TSYSC.ELF", wargs, NULL);
            if (cpid < 0) {
                ok = 0;
            } else {
                int st = 0;
                int waited = 0;
                for (int i = 0; i < 1000; i++) {
                    if (waitpid(cpid, &st, WNOHANG) == cpid) {
                        waited = 1;
                        break;
                    }
                    usleep(5000);
                }
                if (!waited || !WIFSIGNALED(st) || WTERMSIG(st) != SIGSEGV)
                    ok = 0;
            }
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "mprotect_map_fixed", "mprotect/MAP_FIXED/SIGSEGV check failed");
            return 72;
        }
        TSK_TEST_PASS("syscalls", "mprotect_map_fixed");
        passed++;
    }

    /* Test 19: brk / sbrk growth, shrink, and negative bounds checks. */
    {
        int ok = 1;
        void *b0 = sbrk(0);
        if (!b0 || b0 == (void *)-1)
            ok = 0;

        void *b1 = sbrk(8192);
        if (b1 != b0 || sbrk(0) != (void *)((char *)b0 + 8192))
            ok = 0;
        if (ok) {
            volatile uint32_t *w = (volatile uint32_t *)b1;
            w[0] = 0xCAFE1234u;
            w[2047] = 0xDEAD5678u;
            if (w[0] != 0xCAFE1234u || w[2047] != 0xDEAD5678u)
                ok = 0;
        }
        if (ok && (brk(b0) != 0 || sbrk(0) != b0))
            ok = 0;

        errno = 0;
        if (brk((void *)0x1000ULL) != -1 || errno != ENOMEM)
            ok = 0;
        errno = 0;
        if (brk((void *)0xFFFFFFFF80000000ULL) != -1 || errno != ENOMEM)
            ok = 0;

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "brk_sbrk_heap", "brk/sbrk test failed");
            return 73;
        }
        TSK_TEST_PASS("syscalls", "brk_sbrk_heap");
        passed++;
    }

    /* Test 20: 8 MiB auto-growing stack fault test (> 3 MiB depth). */
    {
        if (stack_autogrow_probe(14, 0x5Au) != 0) {
            TSK_TEST_FAIL("syscalls", "stack_autogrow_8mib", "deep stack fault failed");
            return 74;
        }
        TSK_TEST_PASS("syscalls", "stack_autogrow_8mib");
        passed++;
    }

    /* Test 21: /sys/memory breakdown keys check. */
    {
        int mfd = open("/sys/memory", O_RDONLY);
        char mbuf[1024];
        ssize_t mn = 0;
        if (mfd >= 0) {
            mn = read(mfd, mbuf, sizeof(mbuf) - 1);
            close(mfd);
        }
        if (mn <= 0) {
            TSK_TEST_FAIL("syscalls", "sysfs_memory_breakdown", "failed to read /sys/memory");
            return 75;
        }
        mbuf[mn] = '\0';
        if (!strstr(mbuf, "pmm_total_pages:") ||
            !strstr(mbuf, "pmm_dma_free_pages:") ||
            !strstr(mbuf, "pmm_dma32_free_pages:") ||
            !strstr(mbuf, "pmm_normal_free_pages:") ||
            !strstr(mbuf, "pagecache_pages:") ||
            !strstr(mbuf, "kernel_stack_pages:") ||
            !strstr(mbuf, "process_anon_pages:") ||
            !strstr(mbuf, "process_stack_pages:") ||
            !strstr(mbuf, "process_heap_pages:")) {
            TSK_TEST_FAIL("syscalls", "sysfs_memory_breakdown", "missing fields in /sys/memory");
            return 76;
        }
        TSK_TEST_PASS("syscalls", "sysfs_memory_breakdown");
        passed++;
    }

    /* Test 22: Demand-paged file mmap (close(fd), MAP_PRIVATE COW, MAP_SHARED + msync). */
    {
        const char *mpath = "/tmp/libc_mmap.bin";
        int fd = open(mpath, O_RDWR | O_CREAT | O_TRUNC, 0644);
        int ok = 1;
        uint8_t seed[8192];
        for (size_t i = 0; i < sizeof(seed); i++)
            seed[i] = (uint8_t)((i * 29u + 7u) & 0xFFu);
        if (fd < 0 || write(fd, seed, sizeof(seed)) != (ssize_t)sizeof(seed)) {
            if (fd >= 0) close(fd);
            ok = 0;
        } else {
            close(fd);
        }

        if (ok) {
            fd = open(mpath, O_RDONLY);
            volatile uint8_t *pm = (volatile uint8_t *)mmap(
                NULL, sizeof(seed), PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
            if (fd >= 0)
                close(fd);
            if ((void *)pm == MAP_FAILED) {
                ok = 0;
            } else {
                for (size_t i = 0; i < sizeof(seed); i++) {
                    if (pm[i] != seed[i]) {
                        ok = 0;
                        break;
                    }
                }
                pm[0] = 0x11u;
                pm[4096] = 0x22u;
                if (munmap((void *)(uintptr_t)pm, sizeof(seed)) != 0)
                    ok = 0;
            }
        }

        if (ok) {
            fd = open(mpath, O_RDWR);
            volatile uint8_t *sm = (volatile uint8_t *)mmap(
                NULL, sizeof(seed), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (fd >= 0)
                close(fd);
            if ((void *)sm == MAP_FAILED) {
                ok = 0;
            } else {
                if (sm[0] != seed[0] || sm[4096] != seed[4096])
                    ok = 0;
                sm[5] = 0x99u;
                sm[4100] = 0x77u;
                if (msync((void *)(uintptr_t)sm, sizeof(seed), MS_SYNC) != 0)
                    ok = 0;
                if (munmap((void *)(uintptr_t)sm, sizeof(seed)) != 0)
                    ok = 0;
            }
        }

        if (ok) {
            uint8_t rb[8192];
            fd = open(mpath, O_RDONLY);
            if (fd < 0 || read(fd, rb, sizeof(rb)) != (ssize_t)sizeof(rb) ||
                rb[5] != 0x99u || rb[4100] != 0x77u) {
                ok = 0;
            }
            if (fd >= 0)
                close(fd);
        }
        unlink(mpath);
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "file_mmap_cow_shared_msync", "file mmap/msync check failed");
            return 77;
        }
        TSK_TEST_PASS("syscalls", "file_mmap_cow_shared_msync");
        passed++;
    }

    /* Test 23: Negative mmap/msync errno validation. */
    {
        int ok = 1;
        errno = 0;
        if (msync((void *)0x80000123ULL, 4096, MS_SYNC) != -1 || errno != EINVAL)
            ok = 0;
        errno = 0;
        if (msync((void *)0x80000000ULL, 4096, MS_ASYNC | MS_SYNC) != -1 || errno != EINVAL)
            ok = 0;
        errno = 0;
        if (msync((void *)0x50000000ULL, 4096, MS_SYNC) != -1 || errno != ENOMEM)
            ok = 0;
        errno = 0;
        if (mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, 999, 0) != MAP_FAILED || errno != EBADF)
            ok = 0;
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "mmap_msync_negative", "negative errno mismatch");
            return 78;
        }
        TSK_TEST_PASS("syscalls", "mmap_msync_negative");
        passed++;
    }

    /* Test 24: COW fork parent/child isolation across stack, heap, anon mmap, and file mmap. */
    {
        int ok = 1;
        volatile uint32_t *heap_buf = (volatile uint32_t *)malloc(8192);
        volatile uint8_t *anon = (volatile uint8_t *)mmap(
            NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        const char *cpath = "/tmp/cow_priv.dat";
        int pfd = open(cpath, O_RDWR | O_CREAT | O_TRUNC, 0644);
        volatile char *pmap = MAP_FAILED;
        if (!heap_buf || (void *)anon == MAP_FAILED || pfd < 0 ||
            write(pfd, "ORIG_COW_PAGE_01", 16) != 16) {
            ok = 0;
        } else {
            pmap = (volatile char *)mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, pfd, 0);
            close(pfd);
            pfd = -1;
            if ((void *)pmap == MAP_FAILED)
                ok = 0;
        }
        if (pfd >= 0)
            close(pfd);

        volatile uint64_t stack_var = 0x1111222233334444ULL;
        if (ok) {
            heap_buf[0] = 0xA1B2C3D4u;
            heap_buf[1024] = 0x55667788u;
            anon[0] = 0x33u;
            anon[4096] = 0x33u;
            pmap[0] = 'X';

            pid_t cpid = fork();
            if (cpid < 0) {
                ok = 0;
            } else if (cpid == 0) {
                if (heap_buf[0] != 0xA1B2C3D4u || heap_buf[1024] != 0x55667788u ||
                    anon[0] != 0x33u || anon[4096] != 0x33u ||
                    pmap[0] != 'X' || pmap[1] != 'R' ||
                    stack_var != 0x1111222233334444ULL) {
                    _exit(2);
                }
                heap_buf[0] = 0xDEADBEEFu;
                heap_buf[1024] = 0x0BADF00Du;
                anon[0] = 0x77u;
                anon[4096] = 0x88u;
                pmap[0] = 'Y';
                stack_var = 0x9999AAAABBBBCCCCULL;
                if (heap_buf[0] != 0xDEADBEEFu || anon[4096] != 0x88u || pmap[0] != 'Y' ||
                    stack_var != 0x9999AAAABBBBCCCCULL) {
                    _exit(3);
                }
                _exit(19);
            } else {
                int wst = 0;
                if (waitpid(cpid, &wst, 0) != cpid || !WIFEXITED(wst) || WEXITSTATUS(wst) != 19)
                    ok = 0;
                if (heap_buf[0] != 0xA1B2C3D4u || heap_buf[1024] != 0x55667788u ||
                    anon[0] != 0x33u || anon[4096] != 0x33u ||
                    pmap[0] != 'X' || pmap[1] != 'R' ||
                    stack_var != 0x1111222233334444ULL) {
                    ok = 0;
                }
            }
        }
        if ((void *)pmap != MAP_FAILED)
            munmap((void *)(uintptr_t)pmap, 4096);
        if ((void *)anon != MAP_FAILED)
            munmap((void *)(uintptr_t)anon, 8192);
        if (heap_buf)
            free((void *)(uintptr_t)heap_buf);
        unlink(cpath);
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "fork_cow_isolation", "COW fork isolation check failed");
            return 79;
        }
        TSK_TEST_PASS("syscalls", "fork_cow_isolation");
        passed++;
    }

    /* Test 25: fork preserves SHM attachments RW without COW splitting. */
    {
        int ok = 1;
        int sid = shm_create(4096);
        volatile uint32_t *shm_ptr = (sid >= 0) ? (volatile uint32_t *)shm_attach(sid) : NULL;
        if (!shm_ptr) {
            ok = 0;
        } else {
            *shm_ptr = 0x12340001u;
            pid_t cpid = fork();
            if (cpid < 0) {
                ok = 0;
            } else if (cpid == 0) {
                if (*shm_ptr != 0x12340001u)
                    _exit(2);
                *shm_ptr = 0xABCD9876u;
                _exit(0);
            } else {
                int wst = 0;
                if (waitpid(cpid, &wst, 0) != cpid || !WIFEXITED(wst) || WEXITSTATUS(wst) != 0)
                    ok = 0;
                if (*shm_ptr != 0xABCD9876u)
                    ok = 0;
            }
            shm_detach((void *)(uintptr_t)shm_ptr);
        }
        if (sid >= 0)
            shm_destroy(sid);
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "fork_shm_shared", "SHM state across fork was not shared");
            return 80;
        }
        TSK_TEST_PASS("syscalls", "fork_shm_shared");
        passed++;
    }

    /* Test 26: POSIX execve argv, envp, auxv, O_CLOEXEC, F_DUPFD_CLOEXEC, F_GETFD/F_SETFD. */
    {
        int ok = 1;
        int fail_stage = 0;
        int fail_val = 0;
        const char *fpath = "/tmp/exec_fd.txt";
        int fd = open(fpath, O_RDWR | O_CREAT | O_TRUNC, 0644);
        int keep_fd = -1, clo_fd = -1, dup_clo_fd = -1;
        if (fd < 0 || write(fd, "KEEP_ME", 7) != 7) {
            ok = 0;
            fail_stage = 1;
        } else {
            close(fd);
            keep_fd = open(fpath, O_RDONLY);
            clo_fd = open(fpath, O_RDONLY | O_CLOEXEC);
            dup_clo_fd = (keep_fd >= 0) ? fcntl(keep_fd, F_DUPFD_CLOEXEC, 20) : -1;
            if (keep_fd < 0 || clo_fd < 0 || dup_clo_fd < 20) {
                ok = 0;
                fail_stage = 2;
            }
            if (ok && (fcntl(keep_fd, F_GETFD, 0) != 0 ||
                       fcntl(clo_fd, F_GETFD, 0) != FD_CLOEXEC ||
                       fcntl(dup_clo_fd, F_GETFD, 0) != FD_CLOEXEC)) {
                ok = 0;
                fail_stage = 3;
            }
        }
        if (ok) {
            char kbuf[16], cbuf[16], dbuf[16];
            sprintf(kbuf, "%d", keep_fd);
            sprintf(cbuf, "%d", clo_fd);
            sprintf(dbuf, "%d", dup_clo_fd);
            pid_t cpid = fork();
            if (cpid < 0) {
                ok = 0;
                fail_stage = 4;
            } else if (cpid == 0) {
                char *const ex_argv[] = {
                    "/bin/exectest.elf", "--verify-exec", kbuf, cbuf, dbuf, NULL
                };
                char *const ex_envp[] = {
                    "TSK_TEST_ENV=cow_exec_ok", "TSK_EXTRA=1", NULL
                };
                execve("/bin/exectest.elf", ex_argv, ex_envp);
                _exit(99);
            } else {
                int wst = 0;
                if (waitpid(cpid, &wst, 0) != cpid || !WIFEXITED(wst) || WEXITSTATUS(wst) != 33) {
                    ok = 0;
                    fail_stage = 5;
                    fail_val = WIFEXITED(wst) ? WEXITSTATUS(wst) : -wst;
                }
            }
        }
        if (keep_fd >= 0) close(keep_fd);
        if (clo_fd >= 0) close(clo_fd);
        if (dup_clo_fd >= 0) close(dup_clo_fd);
        unlink(fpath);
        if (!ok) {
            printf("[DBG] execve_argv_envp_auxv_cloexec stage=%d val=%d\n", fail_stage, fail_val);
            TSK_TEST_FAIL("syscalls", "execve_argv_envp_auxv_cloexec", "execve argv/envp/auxv/cloexec failed");
            return 81;
        }
        TSK_TEST_PASS("syscalls", "execve_argv_envp_auxv_cloexec");
        passed++;
    }

    /* Test 27: Shebang script execution and -ELOOP depth limit. */
    {
        int ok = 1;
        const char *sp = "/tmp/test_shebang.sh";
        const char *lp = "/tmp/loop_shebang.sh";
        int sfd = open(sp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
        int lfd = open(lp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
        const char *sc = "#!/bin/exectest.elf shebang_arg\necho ignored\n";
        const char *lc = "#!/tmp/loop_shebang.sh\n";
        if (sfd < 0 || write(sfd, sc, strlen(sc)) != (ssize_t)strlen(sc) ||
            lfd < 0 || write(lfd, lc, strlen(lc)) != (ssize_t)strlen(lc)) {
            ok = 0;
        }
        if (sfd >= 0) close(sfd);
        if (lfd >= 0) close(lfd);

        if (ok) {
            pid_t cpid = fork();
            if (cpid < 0) {
                ok = 0;
            } else if (cpid == 0) {
                char *const sh_argv[] = { "/tmp/test_shebang.sh", "user_arg", NULL };
                char *const sh_envp[] = { "TSK_SHEBANG_ENV=shebang_ok", NULL };
                execve(sp, sh_argv, sh_envp);
                _exit(99);
            } else {
                int wst = 0;
                if (waitpid(cpid, &wst, 0) != cpid || !WIFEXITED(wst) || WEXITSTATUS(wst) != 55)
                    ok = 0;
            }
        }
        if (ok) {
            char *const lp_argv[] = { "/tmp/loop_shebang.sh", NULL };
            errno = 0;
            if (execve(lp, lp_argv, NULL) != -1 || errno != ELOOP)
                ok = 0;
        }
        unlink(sp);
        unlink(lp);
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "execve_shebang", "shebang exec or ELOOP check failed");
            return 82;
        }
        TSK_TEST_PASS("syscalls", "execve_shebang");
        passed++;
    }

    /* Test 28: PIE ET_DYN and PT_INTERP dynamic-linker execution. */
    {
        int ok = 1;
        pid_t c1 = fork();
        if (c1 < 0) {
            ok = 0;
        } else if (c1 == 0) {
            char *const argv1[] = { "/bin/pietest.elf", NULL };
            execve("/bin/pietest.elf", argv1, NULL);
            _exit(99);
        } else {
            int wst = 0;
            if (waitpid(c1, &wst, 0) != c1 || !WIFEXITED(wst) || WEXITSTATUS(wst) != 42)
                ok = 0;
        }

        if (ok) {
            pid_t c2 = fork();
            if (c2 < 0) {
                ok = 0;
            } else if (c2 == 0) {
                char *const argv2[] = { "/bin/interptest.elf", NULL };
                execve("/bin/interptest.elf", argv2, NULL);
                _exit(99);
            } else {
                int wst = 0;
                if (waitpid(c2, &wst, 0) != c2 || !WIFEXITED(wst) || WEXITSTATUS(wst) != 77)
                    ok = 0;
            }
        }
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "execve_pie_interp", "PIE ET_DYN or PT_INTERP execution failed");
            return 83;
        }
        TSK_TEST_PASS("syscalls", "execve_pie_interp");
        passed++;
    }

    /* Test 29: Negative execve error paths leave caller intact. */
    {
        int ok = 1;
        volatile uint64_t guard_val = 0x55AA123499887766ULL;
        const char *npath = "/tmp/not_elf.bin";
        int fd = open(npath, O_RDWR | O_CREAT | O_TRUNC, 0755);
        if (fd < 0 || write(fd, "NOT_ELF_DATA", 12) != 12) {
            ok = 0;
        } else {
            char *const bad_argv[] = { "bad", NULL };
            errno = 0;
            if (execve("/nonexistent_exec_target", bad_argv, NULL) != -1 || errno != ENOENT)
                ok = 0;
            errno = 0;
            if (execve("/bin", bad_argv, NULL) != -1 || errno != EISDIR)
                ok = 0;
            errno = 0;
            if (execve(npath, bad_argv, NULL) != -1 || errno != ENOEXEC)
                ok = 0;
            errno = 0;
            if (execve((const char *)(uintptr_t)0x1234, bad_argv, NULL) != -1 || errno != EFAULT)
                ok = 0;
            char chk[16];
            memset(chk, 0, sizeof(chk));
            if (lseek(fd, 0, SEEK_SET) != 0 || read(fd, chk, 12) != 12 ||
                memcmp(chk, "NOT_ELF_DATA", 12) != 0)
                ok = 0;
        }
        if (fd >= 0) close(fd);
        unlink(npath);
        if (guard_val != 0x55AA123499887766ULL)
            ok = 0;
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "execve_negative_intact", "negative execve error or caller state check failed");
            return 84;
        }
        TSK_TEST_PASS("syscalls", "execve_negative_intact");
        passed++;
    }

    /* Test 30: Real signal trampolines (rt_sigreturn), Red Zone, GPRs, XMM, and masks. */
    {
        int ok = 1;
        g_sigusr1_seen = 0;
        g_sigusr1_signo = 0;
        g_sigusr1_masked_in_handler = 0;
        g_sigusr2_seen = 0;
        g_sigint_seen = 0;

        struct sigaction act, oldact;
        memset(&act, 0, sizeof(act));
        act.sa_sigaction = sig_usr1_info_handler;
        act.sa_flags = SA_SIGINFO;
        sigemptyset(&act.sa_mask);
        if (sigaction(SIGUSR1, &act, &oldact) != 0 || oldact.sa_handler != SIG_DFL)
            ok = 0;

        /* Preserve GPRs, XMM0/XMM1, and 128-byte Red Zone across syscall-exit delivery + rt_sigreturn. */
        if (ok) {
            uint64_t out_xmm0 = 0, out_xmm1 = 0, out_rz1 = 0, out_rz2 = 0;
            uint64_t out_rbx = 0, out_r12 = 0;
            uint64_t exp_xmm0 = 0x123456789ABCDEF0ULL;
            uint64_t exp_xmm1 = 0x0FEDCBA987654321ULL;
            uint64_t exp_rz1 = 0xAAAABBBBCCCCDDDDULL;
            uint64_t exp_rz2 = 0x5555666677778888ULL;
            pid_t self_pid = getpid();

            __asm__ volatile (
                "pushq %%rbx\n\t"
                "pushq %%r12\n\t"
                "movq %[in_rz1], -16(%%rsp)\n\t"
                "movq %[in_rz2], -128(%%rsp)\n\t"
                "movq %[in_x0], %%xmm0\n\t"
                "movq %[in_x1], %%xmm1\n\t"
                "movq $0xCAFEBABE11223344, %%rbx\n\t"
                "movq $0x778899AABBCCDDEE, %%r12\n\t"
                "movq $62, %%rax\n\t"
                "movq %[pid], %%rdi\n\t"
                "movq $10, %%rsi\n\t"
                "syscall\n\t"
                "movq %%rbx, %[out_rbx]\n\t"
                "movq %%r12, %[out_r12]\n\t"
                "movq -16(%%rsp), %[out_rz1]\n\t"
                "movq -128(%%rsp), %[out_rz2]\n\t"
                "popq %%r12\n\t"
                "popq %%rbx\n\t"
                "movq %%xmm0, %[out_x0]\n\t"
                "movq %%xmm1, %[out_x1]\n\t"
                : [out_x0] "=r"(out_xmm0),
                  [out_x1] "=r"(out_xmm1),
                  [out_rz1] "=r"(out_rz1),
                  [out_rz2] "=r"(out_rz2),
                  [out_rbx] "=r"(out_rbx),
                  [out_r12] "=r"(out_r12)
                : [in_x0] "r"(exp_xmm0),
                  [in_x1] "r"(exp_xmm1),
                  [in_rz1] "r"(exp_rz1),
                  [in_rz2] "r"(exp_rz2),
                  [pid] "r"((uint64_t)self_pid)
                : "rax", "rcx", "rdi", "rsi", "r11", "xmm0", "xmm1", "memory"
            );

            if (g_sigusr1_seen != 1 || g_sigusr1_signo != SIGUSR1 ||
                !g_sigusr1_masked_in_handler ||
                out_xmm0 != exp_xmm0 || out_xmm1 != exp_xmm1 ||
                out_rz1 != exp_rz1 || out_rz2 != exp_rz2 ||
                out_rbx != 0xCAFEBABE11223344ULL ||
                out_r12 != 0x778899AABBCCDDEEULL) {
                ok = 0;
            }
        }

        /* Async IRQ-exit signal delivery while spinning in userland loop with live XMM/RCX/R11. */
        if (ok) {
            char pidbuf[32];
            snprintf(pidbuf, sizeof(pidbuf), "%d", (int)getpid());
            char *pargs[] = { "/bin/TSYSC.ELF", "--worker-sig-ping", pidbuf, NULL };
            pid_t pinger = spawn("/bin/TSYSC.ELF", pargs, NULL);
            if (pinger < 0) {
                ok = 0;
            } else {
                uint64_t loop_xmm2 = 0, loop_rcx = 0, loop_r11 = 0;
                uint64_t exp_xmm2 = 0x13579BDF2468ACE0ULL;
                uint64_t exp_rcx = 0x2222333344445555ULL;
                uint64_t exp_r11 = 0x6666777788889999ULL;
                volatile sig_atomic_t *flag_ptr = &g_sigusr1_seen;

                __asm__ volatile (
                    "movq %[in_x2], %%xmm2\n\t"
                    "movq %[in_rcx], %%rcx\n\t"
                    "movq %[in_r11], %%r11\n\t"
                    "movl $0x2000000, %%edx\n\t"
                    "1:\n\t"
                    "cmpl $2, (%[fp])\n\t"
                    "jge 2f\n\t"
                    "pause\n\t"
                    "decl %%edx\n\t"
                    "jnz 1b\n\t"
                    "2:\n\t"
                    "movq %%xmm2, %[out_x2]\n\t"
                    "movq %%rcx, %[out_rcx]\n\t"
                    "movq %%r11, %[out_r11]\n\t"
                    : [out_x2] "=r"(loop_xmm2),
                      [out_rcx] "=r"(loop_rcx),
                      [out_r11] "=r"(loop_r11)
                    : [in_x2] "r"(exp_xmm2),
                      [in_rcx] "r"(exp_rcx),
                      [in_r11] "r"(exp_r11),
                      [fp] "r"(flag_ptr)
                    : "rcx", "rdx", "r11", "xmm2", "cc", "memory"
                );

                wait_child_ok(pinger);
                if (g_sigusr1_seen != 2 ||
                    loop_xmm2 != exp_xmm2 ||
                    loop_rcx != exp_rcx ||
                    loop_r11 != exp_r11) {
                    ok = 0;
                }
            }
        }

        /* Test sigprocmask blocking, sigpending, SA_NODEFER, and SA_RESETHAND. */
        if (ok) {
            sigset_t bset, oldset, pend;
            sigemptyset(&bset);
            sigaddset(&bset, SIGUSR1);
            if (sigprocmask(SIG_BLOCK, &bset, &oldset) != 0)
                ok = 0;
            raise(SIGUSR1);
            if (g_sigusr1_seen != 2)
                ok = 0;
            if (sigpending(&pend) != 0 || sigismember(&pend, SIGUSR1) != 1)
                ok = 0;
            if (sigprocmask(SIG_UNBLOCK, &bset, NULL) != 0)
                ok = 0;
            if (g_sigusr1_seen != 3)
                ok = 0;

            memset(&act, 0, sizeof(act));
            act.sa_handler = sig_usr2_handler;
            act.sa_flags = SA_NODEFER;
            sigemptyset(&act.sa_mask);
            if (sigaction(SIGUSR2, &act, NULL) != 0)
                ok = 0;
            raise(SIGUSR2);
            if (g_sigusr2_seen != 2)
                ok = 0;

            memset(&act, 0, sizeof(act));
            act.sa_handler = sig_int_handler;
            act.sa_flags = SA_RESETHAND;
            sigemptyset(&act.sa_mask);
            if (sigaction(SIGINT, &act, NULL) != 0)
                ok = 0;
            raise(SIGINT);
            if (g_sigint_seen != 1)
                ok = 0;
            if (sigaction(SIGINT, NULL, &oldact) != 0 || oldact.sa_handler != SIG_DFL)
                ok = 0;
        }

        /* Negative checks: SIGKILL/SIGSTOP cannot be caught, and bad rt_sigreturn returns EFAULT. */
        if (ok) {
            memset(&act, 0, sizeof(act));
            act.sa_handler = sig_int_handler;
            errno = 0;
            if (sigaction(SIGKILL, &act, NULL) != -1 || errno != EINVAL)
                ok = 0;
            errno = 0;
            if (sigaction(SIGSTOP, &act, NULL) != -1 || errno != EINVAL)
                ok = 0;
            int64_t bad_null = 0;
            int64_t bad_kern = 0;
            __asm__ volatile (
                "movq %%rsp, %%r12\n\t"
                "xorq %%rsp, %%rsp\n\t"
                "movq $15, %%rax\n\t"
                "syscall\n\t"
                "movq %%r12, %%rsp\n\t"
                : "=a"(bad_null)
                :
                : "rcx", "r11", "r12", "memory"
            );
            __asm__ volatile (
                "movq %%rsp, %%r12\n\t"
                "movq $0xFFFFFFFF80000000, %%rsp\n\t"
                "movq $15, %%rax\n\t"
                "syscall\n\t"
                "movq %%r12, %%rsp\n\t"
                : "=a"(bad_kern)
                :
                : "rcx", "r11", "r12", "memory"
            );
            if (bad_null != -EFAULT || bad_kern != -EFAULT)
                ok = 0;
        }

        signal(SIGUSR1, SIG_DFL);
        signal(SIGUSR2, SIG_DFL);
        signal(SIGINT, SIG_DFL);

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "signal_trampoline_rt_sigreturn", "signal trampoline or state restore failed");
            return 79;
        }
        TSK_TEST_PASS("syscalls", "signal_trampoline_rt_sigreturn");
        passed++;
    }

    /* Test 25: SIGCHLD delivery on child exit and unblockable SIGKILL. */
    {
        int ok = 1;
        g_sigchld_seen = 0;
        struct sigaction act;
        memset(&act, 0, sizeof(act));
        act.sa_handler = sig_chld_handler;
        sigemptyset(&act.sa_mask);
        if (sigaction(SIGCHLD, &act, NULL) != 0)
            ok = 0;

        if (ok) {
            char *wargs[] = { "/bin/TSYSC.ELF", "--worker-exit0", NULL };
            pid_t cpid = spawn("/bin/TSYSC.ELF", wargs, NULL);
            if (cpid < 0) {
                ok = 0;
            } else {
                int st = 0;
                pid_t wr;
                do {
                    wr = waitpid(cpid, &st, 0);
                } while (wr == -1 && errno == EINTR);
                if (wr != cpid || !WIFEXITED(st) || WEXITSTATUS(st) != 0 || g_sigchld_seen < 1)
                    ok = 0;
            }
        }
        signal(SIGCHLD, SIG_DFL);

        if (ok) {
            char *kargs[] = { "/bin/TSYSC.ELF", "--worker-block-sigkill", NULL };
            pid_t kpid = spawn("/bin/TSYSC.ELF", kargs, NULL);
            if (kpid < 0) {
                ok = 0;
            } else {
                usleep(20000);
                if (kill(kpid, SIGKILL) != 0)
                    ok = 0;
                int st = 0;
                pid_t wr = waitpid(kpid, &st, 0);
                if (wr != kpid || !WIFSIGNALED(st) || WTERMSIG(st) != SIGKILL)
                    ok = 0;
            }
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "sigchld_sigkill_unblockable", "SIGCHLD or SIGKILL check failed");
            return 80;
        }
        TSK_TEST_PASS("syscalls", "sigchld_sigkill_unblockable");
        passed++;
    }

    /* Test 26: Blocking pipes, poll wakeup, SIGPIPE + EPIPE. */
    {
        int ok = 1;
        int p_p2c[2];
        int p_c2p[2];
        if (pipe(p_p2c) != 0 || pipe(p_c2p) != 0) {
            ok = 0;
        } else {
            struct tsukasa_spawn_request req;
            req.path = "/bin/TSYSC.ELF";
            req.args = "/bin/TSYSC.ELF --worker-pipe-echo";
            req.stdin_fd = p_p2c[0];
            req.stdout_fd = p_c2p[1];
            req.stderr_fd = 2;
            req.tty_id = -1;
            pid_t cpid = spawn_ex(&req);
            close(p_p2c[0]);
            close(p_c2p[1]);
            if (cpid < 0) {
                close(p_p2c[1]);
                close(p_c2p[0]);
                ok = 0;
            } else {
                /* Wait briefly so child genuinely blocks in pipe read(0). */
                usleep(25000);
                const char *msg = "BLOCK_PIPE_OK";
                if (write(p_p2c[1], msg, strlen(msg)) != (ssize_t)strlen(msg))
                    ok = 0;
                close(p_p2c[1]);

                struct pollfd pfd;
                pfd.fd = p_c2p[0];
                pfd.events = POLLIN;
                pfd.revents = 0;
                if (poll(&pfd, 1, 2000) <= 0 || !(pfd.revents & POLLIN))
                    ok = 0;

                char rbuf[32];
                memset(rbuf, 0, sizeof(rbuf));
                ssize_t rn = read(p_c2p[0], rbuf, sizeof(rbuf));
                ssize_t reof = read(p_c2p[0], rbuf, sizeof(rbuf));
                close(p_c2p[0]);

                int st = 0;
                pid_t wr = waitpid(cpid, &st, 0);
                if (rn != (ssize_t)strlen(msg) || strcmp(rbuf, msg) != 0 ||
                    reof != 0 || wr != cpid || !WIFEXITED(st) || WEXITSTATUS(st) != 0)
                    ok = 0;
            }
        }

        /* Poll wakeup while blocked waiting on pipe writer. */
        if (ok) {
            int dp[2];
            if (pipe(dp) != 0) {
                ok = 0;
            } else {
                struct tsukasa_spawn_request req;
                req.path = "/bin/TSYSC.ELF";
                req.args = "/bin/TSYSC.ELF --worker-delayed-write";
                req.stdin_fd = 0;
                req.stdout_fd = dp[1];
                req.stderr_fd = 2;
                req.tty_id = -1;
                pid_t cpid = spawn_ex(&req);
                close(dp[1]);
                if (cpid < 0) {
                    close(dp[0]);
                    ok = 0;
                } else {
                    struct pollfd pfd;
                    pfd.fd = dp[0];
                    pfd.events = POLLIN;
                    pfd.revents = 0;
                    int pr = poll(&pfd, 1, 2000);
                    char wbuf[8] = {0};
                    ssize_t n = read(dp[0], wbuf, sizeof(wbuf));
                    close(dp[0]);
                    int st = 0;
                    pid_t wr = waitpid(cpid, &st, 0);
                    if (pr <= 0 || !(pfd.revents & POLLIN) || n != 4 ||
                        memcmp(wbuf, "WAKE", 4) != 0 || wr != cpid ||
                        !WIFEXITED(st) || WEXITSTATUS(st) != 0)
                        ok = 0;
                }
            }
        }

        /* SIGPIPE raised + EPIPE returned when reader closes, plus SIG_DFL SIGPIPE termination. */
        if (ok) {
            int sp[2];
            g_sigpipe_seen = 0;
            signal(SIGPIPE, sig_pipe_handler);
            if (pipe(sp) != 0) {
                ok = 0;
            } else {
                close(sp[0]);
                errno = 0;
                ssize_t wrc = write(sp[1], "Z", 1);
                close(sp[1]);
                if (wrc != -1 || errno != EPIPE || g_sigpipe_seen != 1)
                    ok = 0;
            }
            signal(SIGPIPE, SIG_DFL);

            char *sargs[] = { "/bin/TSYSC.ELF", "--worker-sigpipe-dfl", NULL };
            pid_t spid = spawn("/bin/TSYSC.ELF", sargs, NULL);
            if (spid < 0) {
                ok = 0;
            } else {
                int st = 0;
                pid_t wr = waitpid(spid, &st, 0);
                if (wr != spid || !WIFSIGNALED(st) || WTERMSIG(st) != SIGPIPE)
                    ok = 0;
            }
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "blocking_pipes_sigpipe_poll", "blocking pipe/poll/SIGPIPE check failed");
            return 81;
        }
        TSK_TEST_PASS("syscalls", "blocking_pipes_sigpipe_poll");
        passed++;
    }

    /* Test 33: PTY master/slave round-trip, TIOCGPTN, TIOCSPTLCK, TIOCSWINSZ, POLLHUP. */
    {
        int ok = 1;
        int mfd = open("/dev/ptmx", O_RDWR | O_NONBLOCK);
        if (mfd < 0) {
            ok = 0;
        } else {
            unsigned int ptn = 9999;
            char pts_path[32];
            if (ioctl(mfd, TIOCGPTN, &ptn) != 0 || ptn >= 32)
                ok = 0;
            snprintf(pts_path, sizeof(pts_path), "/dev/pts/%u", ptn);

            struct stat pst;
            if (ok && stat(pts_path, &pst) != 0)
                ok = 0;

            /* Slave must reject open while locked. */
            if (ok && open(pts_path, O_RDWR) >= 0)
                ok = 0;

            int unlock = 0;
            if (ok && ioctl(mfd, TIOCSPTLCK, &unlock) != 0)
                ok = 0;

            int sfd = ok ? open(pts_path, O_RDWR | O_NONBLOCK) : -1;
            if (sfd < 0)
                ok = 0;

            int nfd = open("/dev/null", O_RDONLY);
            if (ok && (isatty(sfd) != 1 || (nfd >= 0 && isatty(nfd) != 0)))
                ok = 0;
            if (nfd >= 0)
                close(nfd);

            struct winsize ws_set = { .ws_row = 40, .ws_col = 120, .ws_xpixel = 960, .ws_ypixel = 480 };
            struct winsize ws_get;
            memset(&ws_get, 0, sizeof(ws_get));
            if (ok && (ioctl(mfd, TIOCSWINSZ, &ws_set) != 0 ||
                       ioctl(sfd, TIOCGWINSZ, &ws_get) != 0 ||
                       ws_get.ws_row != 40 || ws_get.ws_col != 120)) {
                ok = 0;
            }

            if (ok) {
                struct pollfd pfds[2] = {
                    { .fd = sfd, .events = POLLIN, .revents = 0 },
                    { .fd = mfd, .events = POLLIN, .revents = 0 },
                };
                if (poll(pfds, 2, 0) != 0)
                    ok = 0;
                if (write(mfd, "ping\n", 5) != 5)
                    ok = 0;
                if (poll(pfds, 2, 50) < 1 || !(pfds[0].revents & POLLIN))
                    ok = 0;
                char sbuf[32];
                memset(sbuf, 0, sizeof(sbuf));
                if (read(sfd, sbuf, sizeof(sbuf)) != 5 || memcmp(sbuf, "ping\n", 5) != 0)
                    ok = 0;

                if (write(sfd, "pong\n", 5) != 5)
                    ok = 0;
                char mbuf[64];
                memset(mbuf, 0, sizeof(mbuf));
                ssize_t mr = read(mfd, mbuf, sizeof(mbuf));
                if (mr <= 0)
                    ok = 0;
                mbuf[mr] = '\0';
                if (!strstr(mbuf, "pong\r\n"))
                    ok = 0;
            }

            if (sfd >= 0) {
                close(sfd);
                struct pollfd hpfd = { .fd = mfd, .events = POLLIN, .revents = 0 };
                if (poll(&hpfd, 1, 50) <= 0 || !(hpfd.revents & POLLHUP))
                    ok = 0;
                char ebuf[8];
                if (read(mfd, ebuf, sizeof(ebuf)) != 0)
                    ok = 0;
            }

            /* Invalid user pointers on ioctl must fail EFAULT. */
            void *kptr = (void *)(uintptr_t)0xFFFFFFFF80000000ULL;
            errno = 0;
            if (ioctl(mfd, TIOCGPTN, kptr) != -1 || errno != EFAULT)
                ok = 0;
            errno = 0;
            if (ioctl(mfd, TCGETS, kptr) != -1 || errno != EFAULT)
                ok = 0;

            close(mfd);
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "pty_master_slave", "PTY round-trip/ioctl check failed");
            return 79;
        }
        TSK_TEST_PASS("syscalls", "pty_master_slave");
        passed++;
    }

    /* Test 25: Kernel termios ICANON (VERASE/VKILL/VEOF), ECHO, OPOST/ONLCR, VMIN/VTIME, FIONREAD. */
    {
        int ok = 1;
        int mfd = open("/dev/ptmx", O_RDWR | O_NONBLOCK);
        unsigned int ptn = 0;
        int unlock = 0;
        char pts_path[32];
        int sfd = -1;

        if (mfd < 0 || ioctl(mfd, TIOCGPTN, &ptn) != 0 ||
            ioctl(mfd, TIOCSPTLCK, &unlock) != 0) {
            ok = 0;
        } else {
            snprintf(pts_path, sizeof(pts_path), "/dev/pts/%u", ptn);
            sfd = open(pts_path, O_RDWR);
            if (sfd < 0)
                ok = 0;
        }

        struct termios t;
        if (ok && tcgetattr(sfd, &t) != 0)
            ok = 0;
        if (ok && (!(t.c_lflag & ICANON) || !(t.c_lflag & ECHO) || !(t.c_oflag & ONLCR)))
            ok = 0;

        /* VERASE + FIONREAD + newline flush */
        if (ok) {
            char drain[128];
            char erase_seq[5] = { 'a', 'b', 'c', (char)t.c_cc[VERASE], 'd' };
            if (write(mfd, erase_seq, 5) != 5)
                ok = 0;
            int avail = -1;
            if (ioctl(sfd, FIONREAD, &avail) != 0 || avail != 0)
                ok = 0;
            if (write(mfd, "\n", 1) != 1)
                ok = 0;
            if (ioctl(sfd, FIONREAD, &avail) != 0 || avail != 4)
                ok = 0;
            char rbuf[32];
            if (read(sfd, rbuf, sizeof(rbuf)) != 4 || memcmp(rbuf, "abd\n", 4) != 0)
                ok = 0;
            while (read(mfd, drain, sizeof(drain)) > 0) {}
        }

        /* VKILL + VEOF partial and empty-line EOF */
        if (ok) {
            char kill_seq[8] = { 'x', 'y', 'z', (char)t.c_cc[VKILL], 'o', 'k', (char)t.c_cc[VEOF] };
            if (write(mfd, kill_seq, 7) != 7)
                ok = 0;
            char rbuf[32];
            if (read(sfd, rbuf, sizeof(rbuf)) != 2 || memcmp(rbuf, "ok", 2) != 0)
                ok = 0;
            char veof_ch = (char)t.c_cc[VEOF];
            if (write(mfd, &veof_ch, 1) != 1)
                ok = 0;
            if (read(sfd, rbuf, sizeof(rbuf)) != 0)
                ok = 0;
        }

        /* Raw mode + OPOST off + VMIN=0/VTIME=1 timeout + VMIN=3 */
        if (ok) {
            char drain[128];
            while (read(mfd, drain, sizeof(drain)) > 0) {}

            struct termios raw = t;
            cfmakeraw(&raw);
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 1;
            if (tcsetattr(sfd, TCSANOW, &raw) != 0)
                ok = 0;

            if (write(sfd, "raw\n", 4) != 4)
                ok = 0;
            char mbuf[16];
            if (read(mfd, mbuf, sizeof(mbuf)) != 4 || memcmp(mbuf, "raw\n", 4) != 0)
                ok = 0;

            char rbuf[16];
            if (read(sfd, rbuf, sizeof(rbuf)) != 0)
                ok = 0;

            raw.c_cc[VMIN] = 3;
            raw.c_cc[VTIME] = 0;
            if (tcsetattr(sfd, TCSAFLUSH, &raw) != 0)
                ok = 0;
            if (write(mfd, "123", 3) != 3)
                ok = 0;
            if (read(sfd, rbuf, sizeof(rbuf)) != 3 || memcmp(rbuf, "123", 3) != 0)
                ok = 0;
        }

        if (sfd >= 0) close(sfd);
        if (mfd >= 0) close(mfd);

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "termios_ldisc", "termios line discipline check failed");
            return 80;
        }
        TSK_TEST_PASS("syscalls", "termios_ldisc");
        passed++;
    }

    /* Test 26: POSIX sessions, job control (Ctrl+C SIGINT, Ctrl+Z WIFSTOPPED, SIGCONT WIFCONTINUED). */
    {
        int ok = 1;

        /* Part A: setsid + TIOCSCTTY + TIOCSWINSZ (SIGWINCH non-fatal) + Ctrl+C -> SIGINT */
        {
            int mfd = open("/dev/ptmx", O_RDWR);
            unsigned int ptn = 0;
            int unlock = 0;
            char pts_path[32];
            if (mfd < 0 || ioctl(mfd, TIOCGPTN, &ptn) != 0 ||
                ioctl(mfd, TIOCSPTLCK, &unlock) != 0) {
                ok = 0;
            } else {
                snprintf(pts_path, sizeof(pts_path), "/dev/pts/%u", ptn);
                char *wargs[] = { "/bin/TSYSC.ELF", "--worker-pty-job", pts_path, NULL };
                pid_t cpid = spawn("/bin/TSYSC.ELF", wargs, NULL);
                if (cpid <= 0) {
                    ok = 0;
                } else {
                    char rbuf[32];
                    ssize_t n = read(mfd, rbuf, sizeof(rbuf) - 1);
                    if (n <= 0 || (rbuf[n] = '\0', !strstr(rbuf, "READY")))
                        ok = 0;

                    struct winsize ws = { .ws_row = 30, .ws_col = 100, .ws_xpixel = 0, .ws_ypixel = 0 };
                    if (ok && ioctl(mfd, TIOCSWINSZ, &ws) != 0)
                        ok = 0;
                    if (ok) {
                        write(mfd, "P\n", 2);
                        memset(rbuf, 0, sizeof(rbuf));
                        int got_alive = 0;
                        for (int tries = 0; tries < 20; tries++) {
                            struct pollfd mp = { .fd = mfd, .events = POLLIN, .revents = 0 };
                            if (poll(&mp, 1, 50) > 0 && (mp.revents & POLLIN)) {
                                ssize_t rn = read(mfd, rbuf, sizeof(rbuf) - 1);
                                if (rn > 0) {
                                    rbuf[rn] = '\0';
                                    if (strstr(rbuf, "ALIVE")) {
                                        got_alive = 1;
                                        break;
                                    }
                                }
                            }
                        }
                        if (!got_alive)
                            ok = 0;
                    }

                    char ctrl_c = 0x03;
                    if (write(mfd, &ctrl_c, 1) != 1)
                        ok = 0;
                    int st = 0;
                    if (waitpid(cpid, &st, 0) != cpid ||
                        !WIFSIGNALED(st) || WTERMSIG(st) != SIGINT) {
                        ok = 0;
                    }
                }
            }
            if (mfd >= 0)
                close(mfd);
        }

        /* Part B: Ctrl+Z -> SIGTSTP (WIFSTOPPED) -> SIGCONT (WIFCONTINUED) -> SIGKILL */
        /* Race Ctrl+Z against the worker's first sleep on another CPU. */
        for (int round = 0; ok && round < 32; round++) {
            int mfd = open("/dev/ptmx", O_RDWR);
            unsigned int ptn = 0;
            int unlock = 0;
            char pts_path[32];
            if (mfd < 0 || ioctl(mfd, TIOCGPTN, &ptn) != 0 ||
                ioctl(mfd, TIOCSPTLCK, &unlock) != 0) {
                ok = 0;
            } else {
                snprintf(pts_path, sizeof(pts_path), "/dev/pts/%u", ptn);
                char *wargs[] = { "/bin/TSYSC.ELF", "--worker-pty-job", pts_path, NULL };
                pid_t cpid = spawn("/bin/TSYSC.ELF", wargs, NULL);
                if (cpid <= 0) {
                    ok = 0;
                } else {
                    char rbuf[32];
                    ssize_t n = read(mfd, rbuf, sizeof(rbuf) - 1);
                    if (n <= 0 || (rbuf[n] = '\0', !strstr(rbuf, "READY")))
                        ok = 0;

                    char ctrl_z = 0x1A;
                    if (write(mfd, &ctrl_z, 1) != 1)
                        ok = 0;

                    /* Keep the immediate wait and also exercise late observers. */
                    if (round != 0)
                        usleep(1000);
                    int st = 0;
                    if (waitpid(cpid, &st, WUNTRACED) != cpid ||
                        !WIFSTOPPED(st) || WSTOPSIG(st) != SIGTSTP) {
                        printf("PTY stop round %d pid=%d status=0x%x\n", round, cpid, st);
                        ok = 0;
                    }
                    if (ok && waitpid(cpid, &st, WNOHANG | WUNTRACED) != 0)
                        ok = 0;

                    if (ok && kill(cpid, SIGCONT) != 0)
                        ok = 0;
                    if (ok && (waitpid(cpid, &st, WCONTINUED) != cpid || !WIFCONTINUED(st)))
                        ok = 0;

                    if (kill(cpid, SIGKILL) != 0)
                        ok = 0;
                    if (waitpid(cpid, &st, 0) != cpid ||
                        !WIFSIGNALED(st) || WTERMSIG(st) != SIGKILL)
                        ok = 0;
                }
            }
            if (mfd >= 0)
                close(mfd);
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "pty_job_control", "session/job control/SIGTSTP/SIGCONT failed");
            return 81;
        }
        TSK_TEST_PASS("syscalls", "pty_job_control");
        passed++;
    }

    /* Test 27: Multi-VT ioctls (VT_GETSTATE/VT_ACTIVATE/KDSETMODE/KDGETMODE) and /bin/vterm. */
    {
        int ok = 1;
        int tty_fd = open("/dev/tty0", O_RDWR);
        int fb_fd = open("/dev/fb0", O_RDWR);
        struct vt_stat vst_orig;
        int orig_kd = KD_GRAPHICS;

        if (tty_fd < 0 || fb_fd < 0 ||
            ioctl(tty_fd, VT_GETSTATE, &vst_orig) != 0 ||
            ioctl(fb_fd, KDGETMODE, &orig_kd) != 0) {
            ok = 0;
        } else {
            if (ioctl(tty_fd, VT_ACTIVATE, (void *)(intptr_t)2) != 0)
                ok = 0;
            struct vt_stat vst_now;
            if (ok && (ioctl(tty_fd, VT_GETSTATE, &vst_now) != 0 || vst_now.v_active != 2))
                ok = 0;
            if (ok && ioctl(tty_fd, VT_WAITACTIVE, (void *)(intptr_t)2) != 0)
                ok = 0;

            int tty2_fd = open("/dev/tty2", O_RDWR);
            int kd2 = -1;
            if (tty2_fd < 0 || ioctl(tty2_fd, KDGETMODE, &kd2) != 0 || kd2 != KD_TEXT)
                ok = 0;
            if (tty2_fd >= 0)
                close(tty2_fd);

            /* Restore original VT and KD mode cleanly. */
            (void)ioctl(tty_fd, VT_ACTIVATE, (void *)(intptr_t)vst_orig.v_active);
            (void)ioctl(fb_fd, KDSETMODE, (void *)(intptr_t)orig_kd);
        }
        if (tty_fd >= 0) close(tty_fd);
        if (fb_fd >= 0) close(fb_fd);

        struct stat vst_bin;
        if (ok && stat("/bin/vterm", &vst_bin) != 0)
            ok = 0;
        if (ok) {
            char *vt_args[] = { "/bin/vterm", "-c", "echo vterm_ok", NULL };
            pid_t vpid = spawn("/bin/vterm", vt_args, NULL);
            if (vpid <= 0 || wait_child_ok(vpid) != 0)
                ok = 0;
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "vt_kd_vterm", "VT/KDGETMODE or /bin/vterm check failed");
            return 82;
        }
        TSK_TEST_PASS("syscalls", "vt_kd_vterm");
        passed++;
    }

    /* Test 37: clone threads with TLS (%fs), shared files, clear_child_tid, and exit_group. */
    {
        int ok = 1;
        int pfd[2] = { -1, -1 };
        int dup_fd = -1;
        void *stk = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (stk == MAP_FAILED || pipe(pfd) != 0)
            ok = 0;
        if (ok) {
            dup_fd = dup(pfd[1]);
            if (dup_fd < 0)
                ok = 0;
        }

        if (ok) {
            t37_tls_t tls;
            memset(&tls, 0, sizeof(tls));
            tls.self = &tls;
            tls.magic = 0x54534B544C530001ULL;
            tls.pipe_wr = pfd[1];
            tls.dup_fd = dup_fd;

            int ptid = 0;
            int ctid = 0;
            int cflags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                         CLONE_THREAD | CLONE_SETTLS |
                         CLONE_PARENT_SETTID | CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID;
            int tid = tsk_clone(t37_thread_fn, (char *)stk + 16384, cflags,
                                &tls, &ptid, &tls, &ctid);
            if (tid <= 0 || ptid != tid) {
                ok = 0;
            } else {
                join_clone_ctid(&ctid);
                if (!tls.ok || tls.seen_tid != tid || tls.seen_pid != (int)getpid() ||
                    tls.seen_tid == (int)getpid()) {
                    ok = 0;
                }
                char pbuf[4] = {0};
                if (read(pfd[0], pbuf, 2) != 2 || memcmp(pbuf, "OK", 2) != 0)
                    ok = 0;
                errno = 0;
                if (write(dup_fd, "X", 1) != -1 || errno != EBADF)
                    ok = 0;
            }
        }
        if (pfd[0] >= 0) close(pfd[0]);
        if (pfd[1] >= 0) close(pfd[1]);
        if (stk != MAP_FAILED) munmap(stk, 16384);

        if (ok) {
            pid_t cpid = fork();
            if (cpid == 0) {
                void *cstk = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                int pt = 0, ct = 0;
                int cf = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                         CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
                if (cstk != MAP_FAILED &&
                    tsk_clone(t37_exitgrp_worker, (char *)cstk + 16384, cf, NULL, &pt, NULL, &ct) > 0) {
                    for (int s = 0; s < 50; s++)
                        usleep(10000);
                }
                _exit(99);
            } else if (cpid > 0) {
                int st = 0;
                pid_t wr = waitpid(cpid, &st, 0);
                if (wr != cpid || !WIFEXITED(st) || WEXITSTATUS(st) != 42)
                    ok = 0;
            } else {
                ok = 0;
            }
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "clone_tls_files_exit_group", "clone/TLS/shared-files/exit_group failed");
            return 83;
        }
        TSK_TEST_PASS("syscalls", "clone_tls_files_exit_group");
        passed++;
    }

    /* Test 38: 4-thread SMP futex mutex stress (100,000 non-atomic increments). */
    {
        int ok = 1;
        void *stacks[4];
        int ctids[4] = { -1, -1, -1, -1 };
        int ptids[4] = { 0, 0, 0, 0 };
        g_t38_lock = 0u;
        g_t38_counter = 0ULL;

        int cflags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                     CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID;

        for (int i = 0; i < 4; i++) {
            stacks[i] = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (stacks[i] == MAP_FAILED) {
                ok = 0;
                break;
            }
            ctids[i] = 0;
            int tid = tsk_clone(t38_worker_fn, (char *)stacks[i] + 16384, cflags,
                                (void *)(intptr_t)25000, &ptids[i], NULL, &ctids[i]);
            if (tid <= 0) {
                ctids[i] = 0;
                ok = 0;
                break;
            }
        }

        for (int i = 0; i < 4; i++) {
            if (ptids[i] > 0)
                join_clone_ctid(&ctids[i]);
            if (stacks[i] != MAP_FAILED)
                munmap(stacks[i], 16384);
        }

        if (!ok || g_t38_counter != 100000ULL) {
            TSK_TEST_FAIL("syscalls", "smp_threads_futex_100k", "counter mismatch under futex contention");
            return 84;
        }
        TSK_TEST_PASS("syscalls", "smp_threads_futex_100k");
        passed++;
    }

    /* Test 39: futex relative timeout, bitset matching, and cross-process SHM physical keying. */
    {
        int ok = 1;

        /* 1) Relative timeout returns ETIMEDOUT */
        {
            volatile uint32_t fw = 7u;
            struct timespec ts = { .tv_sec = 0, .tv_nsec = 15000000L };
            errno = 0;
            long rc = tsk_futex(&fw, FUTEX_WAIT, 7u, &ts, NULL, 0u);
            if (rc != -1 || errno != ETIMEDOUT)
                ok = 0;
        }

        /* 2) FUTEX_WAIT_BITSET / FUTEX_WAKE_BITSET selective wake */
        if (ok) {
            t39_bitset_ctx_t bctx;
            memset(&bctx, 0, sizeof(bctx));
            void *bstk = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            int pt = 0, ct = 0;
            int cflags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                         CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID;
            if (bstk == MAP_FAILED) {
                ok = 0;
            } else {
                int tid = tsk_clone(t39_bitset_worker, (char *)bstk + 16384, cflags,
                                    &bctx, &pt, NULL, &ct);
                if (tid <= 0) {
                    ok = 0;
                } else {
                    while (!__atomic_load_n(&bctx.started, __ATOMIC_ACQUIRE))
                        sched_yield();
                    usleep(10000);
                    long w0 = tsk_futex(&bctx.word, FUTEX_WAKE_BITSET, 1u, NULL, NULL, 0x01u);
                    long w1 = tsk_futex(&bctx.word, FUTEX_WAKE_BITSET, 1u, NULL, NULL, 0x04u);
                    join_clone_ctid(&ct);
                    if (w0 != 0 || w1 != 1 || bctx.wait_rc != 0)
                        ok = 0;
                }
                munmap(bstk, 16384);
            }
        }

        /* 3) Cross-process SHM futex at different virtual addresses */
        if (ok) {
            int sid_pad = shm_create(4096);
            int sid = shm_create(4096);
            if (sid_pad < 0 || sid < 0) {
                ok = 0;
            } else {
                pid_t cpid = fork();
                if (cpid == 0) {
                    void *p = shm_attach(sid);
                    if (!p)
                        _exit(10);
                    volatile uint32_t *s32 = (volatile uint32_t *)p;
                    volatile uint64_t *s64 = (volatile uint64_t *)p;
                    s64[1] = (uint64_t)(uintptr_t)p;
                    __atomic_store_n(&s32[1], 1u, __ATOMIC_RELEASE);
                    long rc = tsk_futex(&s32[0], FUTEX_WAIT, 0u, NULL, NULL, 0u);
                    uint32_t v = __atomic_load_n(&s32[0], __ATOMIC_ACQUIRE);
                    (void)shm_detach(p);
                    _exit((rc == 0 && v == 99u) ? 0 : 11);
                } else if (cpid > 0) {
                    /* Attach a dummy SHM segment first so sid lands at a distinct VA from child. */
                    void *pad = shm_attach(sid_pad);
                    void *p = shm_attach(sid);
                    if (!p) {
                        ok = 0;
                    } else {
                        volatile uint32_t *s32 = (volatile uint32_t *)p;
                        volatile uint64_t *s64 = (volatile uint64_t *)p;
                        for (int t = 0; t < 500 && __atomic_load_n(&s32[1], __ATOMIC_ACQUIRE) == 0u; t++)
                            usleep(2000);
                        uint64_t child_va = s64[1];
                        if (__atomic_load_n(&s32[1], __ATOMIC_ACQUIRE) != 1u ||
                            child_va == (uint64_t)(uintptr_t)p) {
                            ok = 0;
                        }
                        usleep(10000);
                        __atomic_store_n(&s32[0], 99u, __ATOMIC_RELEASE);
                        long woken = tsk_futex(&s32[0], FUTEX_WAKE, 1u, NULL, NULL, 0u);
                        if (woken != 1)
                            ok = 0;
                        (void)shm_detach(p);
                    }
                    if (pad)
                        (void)shm_detach(pad);
                    int st = 0;
                    if (waitpid(cpid, &st, 0) != cpid || !WIFEXITED(st) || WEXITSTATUS(st) != 0)
                        ok = 0;
                } else {
                    ok = 0;
                }
            }
            if (sid >= 0) (void)shm_destroy(sid);
            if (sid_pad >= 0) (void)shm_destroy(sid_pad);
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "futex_phys_shm_timeout_bitset", "futex physical/timeout/bitset failed");
            return 85;
        }
        TSK_TEST_PASS("syscalls", "futex_phys_shm_timeout_bitset");
        passed++;
    }

    /* Test 40: high-resolution clock_getres/clock_gettime and timerfd_create/settime/poll/read. */
    {
        int ok = 1;
        struct timespec res = {0, 0};
        struct timespec t0 = {0, 0};
        struct timespec t1 = {0, 0};

        if (clock_getres(CLOCK_MONOTONIC, &res) != 0 ||
            res.tv_sec != 0 || res.tv_nsec <= 0 || res.tv_nsec >= 1000000L)
            ok = 0;

        if (ok && clock_gettime(CLOCK_MONOTONIC, &t0) != 0)
            ok = 0;
        for (volatile int s = 0; s < 200000; s++) {}
        if (ok && clock_gettime(CLOCK_MONOTONIC, &t1) != 0)
            ok = 0;
        int64_t dt_ns = ((int64_t)t1.tv_sec - (int64_t)t0.tv_sec) * 1000000000LL +
                        ((int64_t)t1.tv_nsec - (int64_t)t0.tv_nsec);
        if (dt_ns <= 0)
            ok = 0;

        int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
        if (tfd < 0)
            ok = 0;
        if (ok) {
            struct itimerspec nv;
            struct itimerspec cv;
            memset(&nv, 0, sizeof(nv));
            memset(&cv, 0, sizeof(cv));
            nv.it_interval.tv_sec = 0;
            nv.it_interval.tv_nsec = 10000000L;
            nv.it_value.tv_sec = 0;
            nv.it_value.tv_nsec = 10000000L;
            if (timerfd_settime(tfd, 0, &nv, NULL) != 0)
                ok = 0;
            if (ok && timerfd_gettime(tfd, &cv) != 0)
                ok = 0;
            if (ok && cv.it_interval.tv_nsec != 10000000L)
                ok = 0;

            for (int round = 0; round < 2 && ok; round++) {
                struct pollfd pfd = { .fd = tfd, .events = POLLIN, .revents = 0 };
                int pr = poll(&pfd, 1, 1000);
                uint64_t exp = 0;
                if (pr != 1 || !(pfd.revents & POLLIN) ||
                    read(tfd, &exp, sizeof(exp)) != (ssize_t)sizeof(exp) || exp == 0ULL)
                    ok = 0;
            }
            close(tfd);
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "clock_hires_timerfd_poll", "high-res clock or timerfd failed");
            return 86;
        }
        TSK_TEST_PASS("syscalls", "clock_hires_timerfd_poll");
        passed++;
    }

    /* Test 41: concurrent FPU/SSE XSAVE isolation + thread/clock/timerfd negative validation. */
    {
        int ok = 1;
        t41_fpu_ctx_t ctx0 = { .id = 0, .result = 0.0, .ok = 0 };
        t41_fpu_ctx_t ctx1 = { .id = 1, .result = 0.0, .ok = 0 };
        void *stk0 = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        void *stk1 = mmap(NULL, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        int pt0 = 0, pt1 = 0, ct0 = 0, ct1 = 0;
        int cflags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                     CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_SETTID | CLONE_CHILD_CLEARTID;

        if (stk0 == MAP_FAILED || stk1 == MAP_FAILED) {
            ok = 0;
        } else {
            int t0 = tsk_clone(t41_fpu_worker, (char *)stk0 + 16384, cflags, &ctx0, &pt0, NULL, &ct0);
            int t1 = tsk_clone(t41_fpu_worker, (char *)stk1 + 16384, cflags, &ctx1, &pt1, NULL, &ct1);
            if (t0 <= 0 || t1 <= 0) {
                ok = 0;
            } else {
                join_clone_ctid(&ct0);
                join_clone_ctid(&ct1);
                if (!ctx0.ok || !ctx1.ok)
                    ok = 0;
            }
        }
        if (stk0 != MAP_FAILED) munmap(stk0, 16384);
        if (stk1 != MAP_FAILED) munmap(stk1, 16384);

        /* Negative syscalls */
        errno = 0;
        if (arch_prctl(0x9999, 0) != -1 || errno != EINVAL) ok = 0;
        errno = 0;
        if (arch_prctl(ARCH_SET_FS, 0xFFFF800000000000ULL) != -1 || errno != EINVAL) ok = 0;
        errno = 0;
        if (arch_prctl(ARCH_GET_FS, 0x1000UL) != -1 || errno != EFAULT) ok = 0;
        errno = 0;
        if (tsk_clone(t41_fpu_worker, NULL, CLONE_VM | CLONE_SIGHAND | CLONE_THREAD,
                      NULL, NULL, NULL, NULL) != -1 || errno != EINVAL) ok = 0;
        if (__syscall5(SYS_clone, CLONE_THREAD, 0x700000000000LL, 0, 0, 0) != -EINVAL) ok = 0;
        if (__syscall5(SYS_clone, CLONE_PARENT_SETTID, 0, 0x1000, 0, 0) != -EFAULT) ok = 0;
        {
            struct timespec ts;
            errno = 0;
            if (clock_gettime(999, &ts) != -1 || errno != EINVAL) ok = 0;
            errno = 0;
            if (clock_gettime(CLOCK_MONOTONIC, NULL) != -1 || errno != EFAULT) ok = 0;
            errno = 0;
            if (timerfd_create(999, 0) != -1 || errno != EINVAL) ok = 0;
            errno = 0;
            if (timerfd_create(CLOCK_MONOTONIC, 0x1234) != -1 || errno != EINVAL) ok = 0;
            errno = 0;
            if (timerfd_gettime(999, NULL) != -1 || (errno != EFAULT && errno != EBADF)) ok = 0;
        }

        if (!ok) {
            TSK_TEST_FAIL("syscalls", "fpu_xsave_and_thread_negative", "FPU isolation or negative validation failed");
            return 87;
        }
        TSK_TEST_PASS("syscalls", "fpu_xsave_and_thread_negative");
        passed++;
    }

    /* A persistent window must not force transient buffers into new page tables. */
    {
        int anchor = shm_create(4096);
        int temp = shm_create(8192);
        volatile uint32_t *live = anchor >= 0 ? shm_attach(anchor) : NULL;
        int ok = live && temp >= 0;
        uintptr_t first = 0;
        if (live)
            *live = 0x12345678u;
        for (int i = 0; ok && i < 16; i++) {
            volatile uint32_t *buf = shm_attach(temp);
            if (!buf) {
                ok = 0;
                break;
            }
            if (!i)
                first = (uintptr_t)buf;
            *buf = (uint32_t)i;
            if ((uintptr_t)buf != first || *live != 0x12345678u)
                ok = 0;
            if (shm_detach((void *)buf) != 0)
                ok = 0;
        }
        if (live && shm_detach((void *)live) != 0)
            ok = 0;
        if (temp >= 0 && shm_destroy(temp) != 0)
            ok = 0;
        if (anchor >= 0 && shm_destroy(anchor) != 0)
            ok = 0;
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "shm_tail_reuse", "buffer address drift or live mapping corrupted");
            return 88;
        }
        TSK_TEST_PASS("syscalls", "shm_tail_reuse");
        passed++;
    }

    if (!test_openat_directory()) {
        TSK_TEST_FAIL("syscalls", "openat_directory", "lookup, lifetime or rename failed");
        return 1;
    }
    TSK_TEST_PASS("syscalls", "openat_directory");
    passed++;

    const char *time_error = test_utimensat();
    if (time_error) {
        TSK_TEST_FAIL("syscalls", "utimensat", time_error);
        return 1;
    }
    TSK_TEST_PASS("syscalls", "utimensat");
    passed++;

    const char *path_error = test_path_only();
    if (path_error) {
        TSK_TEST_FAIL("syscalls", "path_only", path_error);
        return 1;
    }
    TSK_TEST_PASS("syscalls", "path_only");
    passed++;

    /* The external loader passes Linux flag values, including O_RDONLY = 0. */
    {
        const char *path = "/tmp/abi-open";
        const char *relative = "tmp/abi-open";
        const long create_flags = 0x80000 | 0x40 | 0x80 | 2;
        struct stat st;
        char byte = 0;
        int ok = chdir("/") == 0;
        unlink(path);
        int fd = __syscall4(257, -1, (long)path, create_flags, 0);
        if (fd < 0 || fcntl(fd, F_GETFD, 0) != FD_CLOEXEC ||
            fstat(fd, &st) != 0 || (st.st_mode & 0777) != 0 ||
            write(fd, "a", 1) != 1 ||
            __syscall4(257, fd, (long)relative, 0, 0) != -ENOTDIR ||
            __syscall4(257, -100, (long)path, create_flags, 0600) != -EEXIST)
            ok = 0;
        if (fd >= 0) close(fd);
        fd = __syscall4(257, 0xffffff9cUL, (long)relative, 0, 0);
        if (fd < 0 || read(fd, &byte, 1) != 1 || byte != 'a')
            ok = 0;
        if (fd >= 0) close(fd);
        if (__syscall4(257, -100, 0, 0, 0) != -EFAULT ||
            __syscall4(257, -100, 0x1000, 0, 0) != -EFAULT ||
            __syscall4(257, -1, (long)relative, 0, 0) != -EBADF ||
            __syscall4(257, -100, (long)"", 0, 0) != -ENOENT ||
            __syscall4(257, -100, (long)path, 3, 0) != -EINVAL ||
            __syscall4(257, -100, (long)path, 0x40000000, 0) != -EINVAL ||
            __syscall4(257, -100, (long)path, 0x10000, 0) != -ENOTDIR)
            ok = 0;
        unlink(path);
        if (!ok) {
            TSK_TEST_FAIL("syscalls", "openat", "Linux open flags or path handling failed");
            return 1;
        }
        TSK_TEST_PASS("syscalls", "openat");
        passed++;
    }

    TSK_TEST_DONE("syscalls", passed, total);
    return 0;
}
