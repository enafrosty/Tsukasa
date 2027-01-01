/*
 * Project Tsukasa — In-Guest Automated Test Suite Runner Daemon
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

#include "tsukasa_sdk.h"
#include <stdint.h>

#define TSK_WIFEXITED(status)   (((status) & 0x7f) == 0)
#define TSK_WEXITSTATUS(status) (((status) >> 8) & 0xff)
#define TSK_WIFSIGNALED(status) (((status) & 0x7f) != 0 && ((status) & 0x7f) != 0x7f)
#define TSK_WTERMSIG(status)    ((status) & 0x7f)
#define TSK_SIGSEGV             11
#define TSK_EINTR_RC             (-4)
#define TSK_EINVAL_RC           (-22)

struct test_spawn_request {
    const char *path;
    const char *args;
    int stdin_fd;
    int stdout_fd;
    int stderr_fd;
    int tty_id;
};

static inline long sys_spawn(const char *path, const char *args)
{
    register long r10 __asm__("r10") = 0;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(317L), "D"((long)(uintptr_t)path), "S"((long)(uintptr_t)args), "d"(0L), "r"(r10)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_spawn_ex(const struct test_spawn_request *req)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(318L), "D"((long)(uintptr_t)req)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_wait4(long pid, int *wstatus, long options)
{
    register long r10 __asm__("r10") = 0;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(61L), "D"(pid), "S"((long)(uintptr_t)wstatus), "d"(options), "r"(r10)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline void sys_poweroff(void)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(169L), "D"(0L), "S"(0L), "d"(1L)
                      : "rcx", "r11", "memory");
    (void)ret;
}

static inline long sys_stat(const char *path, void *st)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(4L), "D"((long)(uintptr_t)path), "S"((long)(uintptr_t)st), "d"(0L)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_mkdir(const char *path, long mode)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(83L), "D"((long)(uintptr_t)path), "S"(mode)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_rmdir(const char *path)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(84L), "D"((long)(uintptr_t)path)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_unlink(const char *path)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(87L), "D"((long)(uintptr_t)path)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_rename(const char *oldpath, const char *newpath)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(82L), "D"((long)(uintptr_t)oldpath), "S"((long)(uintptr_t)newpath)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_lstat(const char *path, void *st)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(6L), "D"((long)(uintptr_t)path), "S"((long)(uintptr_t)st), "d"(0L)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_truncate(const char *path, long length)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(76L), "D"((long)(uintptr_t)path), "S"(length)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_ftruncate(int fd, long length)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(77L), "D"((long)fd), "S"(length)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_symlink(const char *target, const char *linkpath)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(88L), "D"((long)(uintptr_t)target), "S"((long)(uintptr_t)linkpath)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_readlink(const char *path, char *buf, long bufsiz)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(89L), "D"((long)(uintptr_t)path), "S"((long)(uintptr_t)buf), "d"(bufsiz)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_chmod(const char *path, long mode)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(90L), "D"((long)(uintptr_t)path), "S"(mode)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_chown(const char *path, long uid, long gid)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(92L), "D"((long)(uintptr_t)path), "S"(uid), "d"(gid)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_mount(const char *source, const char *target,
                             const char *fstype, unsigned long flags)
{
    register long r10 __asm__("r10") = (long)flags;
    register long r8  __asm__("r8")  = 0;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(165L), "D"((long)(uintptr_t)source),
                        "S"((long)(uintptr_t)target),
                        "d"((long)(uintptr_t)fstype), "r"(r10), "r"(r8)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_umount2(const char *target, int flags)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(166L), "D"((long)(uintptr_t)target), "S"((long)flags)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_getdents64(int fd, void *dirp, long count)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(217L), "D"((long)fd), "S"((long)(uintptr_t)dirp), "d"(count)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_nanosleep(long ms)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(35L), "D"(ms)
                      : "rcx", "r11", "memory");
    return ret;
}

static inline long sys_ticks(void)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(320L)
                      : "rcx", "r11", "memory");
    return ret;
}

static int wait_for_pid(long pid, int *wstatus_out)
{
    int status = 0;
    long last_ret = 0;
    for (int attempt = 0; attempt < 64 + 3000; attempt++) {
        long ret = sys_wait4(pid, &status, 1 /* WNOHANG */);
        last_ret = ret;
        if (ret == pid) {
            if (wstatus_out)
                *wstatus_out = status;
            return 0;
        }
        if (ret < 0 && ret != TSK_EINTR_RC) {
            dprintf(1, "[testdrv] wait4 failed pid=%ld ret=%ld\n", pid, ret);
            return -1;
        }
        if (attempt < 64)
            sched_yield();
        else
            (void)sys_nanosleep(10);
    }
    dprintf(1, "[testdrv] wait4 timed out pid=%ld ret=%ld\n", pid, last_ret);
    return -1;
}

static int spawn_and_wait(const char *path, const char *args,
                          int *wstatus_out, long *detail_out)
{
    long pid = -1;
    for (int retry = 0; retry < 50 && pid < 0; retry++) {
        pid = sys_spawn(path, args);
        if (pid < 0)
            sched_yield();
    }
    if (pid <= 0) {
        if (detail_out)
            *detail_out = pid;
        return -1;
    }

    if (wait_for_pid(pid, wstatus_out) != 0) {
        if (detail_out)
            *detail_out = pid;
        return -2;
    }

    if (detail_out)
        *detail_out = pid;
    return 0;
}

static void test_spawn_argv(void)
{
    int status = 0;
    long detail = 0;
    int rc = spawn_and_wait("/bin/argvchk.elf", "argvchk alpha beta gamma",
                            &status, &detail);
    if (rc == -1) {
        dprintf(1, "[TEST] spawn_argv FAIL: SYS_spawn failed (rc=%ld)\n", detail);
        return;
    }
    if (rc == -2) {
        dprintf(1, "[TEST] spawn_argv FAIL: wait failed (pid=%ld)\n", detail);
        return;
    }
    if (!TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 42) {
        dprintf(1, "[TEST] spawn_argv FAIL: expected exit 42, status=0x%x code=%d\n",
                (unsigned)status, TSK_WEXITSTATUS(status));
        return;
    }

    struct test_spawn_request req;
    req.path = "/bin/exit7.elf";
    req.args = "/bin/exit7.elf";
    req.stdin_fd = -1;
    req.stdout_fd = -1;
    req.stderr_fd = -1;
    req.tty_id = -1;

    long pid = -1;
    for (int retry = 0; retry < 50 && pid < 0; retry++) {
        pid = sys_spawn_ex(&req);
        if (pid < 0)
            sched_yield();
    }
    if (pid <= 0) {
        dprintf(1, "[TEST] spawn_argv FAIL: SYS_spawn_ex failed (rc=%ld)\n", pid);
        return;
    }
    status = 0;
    if (wait_for_pid(pid, &status) != 0) {
        dprintf(1, "[TEST] spawn_argv FAIL: SYS_spawn_ex wait failed (pid=%ld)\n", pid);
        return;
    }
    if (!TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 7) {
        dprintf(1, "[TEST] spawn_argv FAIL: SYS_spawn_ex status=0x%x code=%d\n",
                (unsigned)status, TSK_WEXITSTATUS(status));
        return;
    }

    dprintf(1, "[TEST] spawn_argv PASS\n");
}

static void test_pmm_reclaim(void)
{
    for (int i = 0; i < 25; i++) {
        int status = 0;
        long detail = 0;
        int rc = spawn_and_wait("/bin/exit7.elf", NULL, &status, &detail);
        if (rc == -1) {
            dprintf(1, "[TEST] pmm_reclaim FAIL: iter %d spawn failed (rc=%ld)\n",
                    i, detail);
            return;
        }
        if (rc == -2) {
            dprintf(1, "[TEST] pmm_reclaim FAIL: iter %d wait failed (pid=%ld)\n",
                    i, detail);
            return;
        }
        if (!TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 7) {
            dprintf(1, "[TEST] pmm_reclaim FAIL: iter %d expected exit 7, got %d\n",
                    i, TSK_WEXITSTATUS(status));
            return;
        }
    }

    dprintf(1, "[TEST] pmm_reclaim PASS\n");
}

static void test_munmap_safety(void)
{
    void *p = mmap(NULL, 4096, VFS_PROT_READ | VFS_PROT_WRITE,
                   VFS_MAP_PRIVATE | VFS_MAP_ANONYMOUS, -1, 0);
    if (!p || (long)(uintptr_t)p < 0) {
        dprintf(1, "[TEST] munmap_safety FAIL: initial mmap failed\n");
        return;
    }

    volatile uint32_t *w = (volatile uint32_t *)p;
    *w = 0xCAFEBABEu;
    if (*w != 0xCAFEBABEu) {
        dprintf(1, "[TEST] munmap_safety FAIL: sentinel mismatch\n");
        (void)munmap(p, 4096);
        return;
    }

    int urc = munmap(p, 8192);
    if (urc != 0 && urc != TSK_EINVAL_RC) {
        dprintf(1, "[TEST] munmap_safety FAIL: unexpected munmap rc=%d\n", urc);
        return;
    }

    void *p2 = mmap(NULL, 4096, VFS_PROT_READ | VFS_PROT_WRITE,
                    VFS_MAP_PRIVATE | VFS_MAP_ANONYMOUS, -1, 0);
    if (!p2 || (long)(uintptr_t)p2 < 0) {
        dprintf(1, "[TEST] munmap_safety FAIL: post-munmap mmap failed\n");
        return;
    }

    volatile uint32_t *w2 = (volatile uint32_t *)p2;
    *w2 = 0x12345678u;
    if (*w2 != 0x12345678u) {
        dprintf(1, "[TEST] munmap_safety FAIL: post-munmap readback mismatch\n");
        (void)munmap(p2, 4096);
        return;
    }

    if (munmap(p2, 4096) != 0) {
        dprintf(1, "[TEST] munmap_safety FAIL: cleanup munmap failed\n");
        return;
    }

    dprintf(1, "[TEST] munmap_safety PASS\n");
}

static void test_urandom_entropy(void)
{
    int fd = open("/dev/urandom", TSK_O_RDONLY);
    if (fd < 0) {
        dprintf(1, "[TEST] urandom_entropy FAIL: open /dev/urandom failed (rc=%d)\n", fd);
        return;
    }

    uint8_t buf1[16];
    uint8_t buf2[16];
    long r1 = read(fd, buf1, sizeof(buf1));
    long r2 = read(fd, buf2, sizeof(buf2));
    close(fd);

    if (r1 != (long)sizeof(buf1) || r2 != (long)sizeof(buf2)) {
        dprintf(1, "[TEST] urandom_entropy FAIL: short read (r1=%ld r2=%ld)\n", r1, r2);
        return;
    }

    int nz1 = 0;
    int nz2 = 0;
    int diff = 0;
    for (size_t i = 0; i < sizeof(buf1); i++) {
        if (buf1[i] != 0)
            nz1 = 1;
        if (buf2[i] != 0)
            nz2 = 1;
        if (buf1[i] != buf2[i])
            diff = 1;
    }

    if (!nz1 || !nz2) {
        dprintf(1, "[TEST] urandom_entropy FAIL: all-zero entropy buffer\n");
        return;
    }
    if (!diff) {
        dprintf(1, "[TEST] urandom_entropy FAIL: consecutive reads identical\n");
        return;
    }

    dprintf(1, "[TEST] urandom_entropy PASS\n");
}

static void test_vfs_tmp_crud(void)
{
    static const char dir[] = "/tmp/tskcrud";
    static const char file[] = "/tmp/tskcrud/data.txt";
    static const char payload[] = "tsukasa-tmp-crud";
    const size_t payload_len = sizeof(payload) - 1;
    char rbuf[32];

    (void)sys_unlink(file);

    long mkrc = sys_mkdir(dir, 0755);
    if (mkrc != 0) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: mkdir failed (rc=%ld)\n", mkrc);
        return;
    }

    int fd = open(file, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: create failed (rc=%d)\n", fd);
        (void)sys_rmdir(dir);
        return;
    }

    long wr = write(fd, payload, payload_len);
    close(fd);
    if (wr != (long)payload_len) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: write count mismatch (wr=%ld)\n", wr);
        (void)sys_unlink(file);
        (void)sys_rmdir(dir);
        return;
    }

    fd = open(file, TSK_O_RDONLY);
    if (fd < 0) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: reopen failed (rc=%d)\n", fd);
        (void)sys_unlink(file);
        (void)sys_rmdir(dir);
        return;
    }

    long rd = read(fd, rbuf, sizeof(rbuf));
    close(fd);
    if (rd != (long)payload_len) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: read count mismatch (rd=%ld)\n", rd);
        (void)sys_unlink(file);
        (void)sys_rmdir(dir);
        return;
    }

    for (size_t i = 0; i < payload_len; i++) {
        if (rbuf[i] != payload[i]) {
            dprintf(1, "[TEST] vfs_tmp_crud FAIL: content mismatch at byte %u\n",
                    (unsigned)i);
            (void)sys_unlink(file);
            (void)sys_rmdir(dir);
            return;
        }
    }

    long urc = sys_unlink(file);
    if (urc != 0) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: unlink failed (rc=%ld)\n", urc);
        (void)sys_rmdir(dir);
        return;
    }

    fd = open(file, TSK_O_RDONLY);
    if (fd >= 0) {
        close(fd);
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: file still accessible after unlink\n");
        return;
    }

    long rmrc = sys_rmdir(dir);
    if (rmrc != 0) {
        dprintf(1, "[TEST] vfs_tmp_crud FAIL: rmdir unexpected rc=%ld\n", rmrc);
        return;
    }

    dprintf(1, "[TEST] vfs_tmp_crud PASS\n");
}

static void test_tsh_pipeline(void)
{
    static const char script_path[] = "/tmp/pipe_test.sh";
    static const char out_path[] = "/tmp/pipe_out.txt";
    static const char script[] = "echo pipe_magic_42 | /bin/cat.elf > /tmp/pipe_out.txt\n";
    static const char expected[] = "pipe_magic_42";
    const size_t script_len = sizeof(script) - 1;
    const size_t expected_len = sizeof(expected) - 1;
    char rbuf[64];

    (void)sys_unlink(script_path);
    (void)sys_unlink(out_path);

    int fd = open(script_path, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0) {
        dprintf(1, "[TEST] tsh_pipeline FAIL: create script failed (rc=%d)\n", fd);
        return;
    }

    long wr = write(fd, script, script_len);
    int crc = close(fd);
    if (wr != (long)script_len) {
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: write script mismatch (wr=%ld)\n", wr);
        return;
    }
    if (crc != 0) {
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: close script failed (rc=%d)\n", crc);
        return;
    }

    int status = 0;
    long detail = 0;
    int rc = spawn_and_wait("/bin/tsh", "tsh /tmp/pipe_test.sh",
                            &status, &detail);
    if (rc == -1) {
        (void)sys_unlink(out_path);
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: SYS_spawn failed (rc=%ld)\n", detail);
        return;
    }
    if (rc == -2) {
        (void)sys_unlink(out_path);
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: wait failed (pid=%ld)\n", detail);
        return;
    }
    if (!TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 0) {
        (void)sys_unlink(out_path);
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: expected exit 0, status=0x%x code=%d\n",
                (unsigned)status, TSK_WEXITSTATUS(status));
        return;
    }

    fd = open(out_path, TSK_O_RDONLY);
    if (fd < 0) {
        (void)sys_unlink(out_path);
        (void)sys_unlink(script_path);
        dprintf(1, "[TEST] tsh_pipeline FAIL: open output failed (rc=%d)\n", fd);
        return;
    }

    long n = 0;
    while (n < (long)sizeof(rbuf)) {
        long r = read(fd, rbuf + n, sizeof(rbuf) - (size_t)n);
        if (r < 0) {
            (void)close(fd);
            (void)sys_unlink(out_path);
            (void)sys_unlink(script_path);
            dprintf(1, "[TEST] tsh_pipeline FAIL: read output failed (rc=%ld)\n", r);
            return;
        }
        if (r == 0)
            break;
        n += r;
    }

    int out_crc = close(fd);
    (void)sys_unlink(out_path);
    (void)sys_unlink(script_path);

    if (out_crc != 0) {
        dprintf(1, "[TEST] tsh_pipeline FAIL: close output failed (rc=%d)\n", out_crc);
        return;
    }

    if (n < (long)expected_len) {
        dprintf(1, "[TEST] tsh_pipeline FAIL: short output (n=%ld)\n", n);
        return;
    }

    for (size_t i = 0; i < expected_len; i++) {
        if (rbuf[i] != expected[i]) {
            dprintf(1, "[TEST] tsh_pipeline FAIL: output mismatch at byte %u\n",
                    (unsigned)i);
            return;
        }
    }

    dprintf(1, "[TEST] tsh_pipeline PASS\n");
}

static void test_ring3_fault_isolation(void)
{
    int status = 0;
    long detail = 0;
    int rc = spawn_and_wait("/bin/fault.elf", NULL, &status, &detail);
    if (rc == -1) {
        dprintf(1, "[TEST] ring3_fault_isolation FAIL: SYS_spawn failed (rc=%ld)\n", detail);
        return;
    }
    if (rc == -2) {
        dprintf(1, "[TEST] ring3_fault_isolation FAIL: wait failed (pid=%ld)\n", detail);
        return;
    }
    if (TSK_WIFEXITED(status) || !TSK_WIFSIGNALED(status) ||
        TSK_WTERMSIG(status) != TSK_SIGSEGV) {
        dprintf(1, "[TEST] ring3_fault_isolation FAIL: expected SIGSEGV, status=0x%x sig=%d\n",
                (unsigned)status, TSK_WTERMSIG(status));
        return;
    }

    status = 0;
    detail = 0;
    rc = spawn_and_wait("/bin/exit7.elf", NULL, &status, &detail);
    if (rc != 0 || !TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 7) {
        dprintf(1, "[TEST] ring3_fault_isolation FAIL: post-fault spawn rc=%d status=0x%x\n",
                rc, (unsigned)status);
        return;
    }

    dprintf(1, "[TEST] ring3_fault_isolation PASS\n");
}

static int has_substr(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !needle[0])
        return 0;
    for (size_t i = 0; haystack[i]; i++) {
        size_t j = 0;
        while (needle[j] && haystack[i + j] == needle[j])
            j++;
        if (needle[j] == '\0')
            return 1;
    }
    return 0;
}

static long read_self_ticks(void)
{
    int fd = open("/proc/self/status", TSK_O_RDONLY);
    char buf[512];
    long n;
    if (fd < 0)
        return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';

    const char *key = "ticks: ";
    for (long i = 0; i < n; i++) {
        int match = (i == 0 || buf[i - 1] == '\n');
        size_t j = 0;
        if (!match)
            continue;
        while (key[j] && (i + (long)j) < n && buf[i + (long)j] == key[j])
            j++;
        if (key[j] == '\0') {
            long val = 0;
            const char *p = buf + i + j;
            while (*p >= '0' && *p <= '9') {
                val = val * 10 + (*p - '0');
                p++;
            }
            return val;
        }
    }
    return -1;
}

static void test_yield_no_tick_forge(void)
{
    long t0 = sys_ticks();
    for (int i = 0; i < 200; i++)
        sched_yield();
    long dt = sys_ticks() - t0;
    if (dt < 0 || dt >= 25) {
        dprintf(1, "[TEST] yield_no_tick_forge FAIL: dt=%ld\n", dt);
        return;
    }
    dprintf(1, "[TEST] yield_no_tick_forge PASS\n");
}

static void test_nanosleep_blocking(void)
{
    long t0 = sys_ticks();
    long p0 = read_self_ticks();
    long rc = sys_nanosleep(200);
    long dt = sys_ticks() - t0;
    long p1 = read_self_ticks();
    long pdt = (p0 >= 0 && p1 >= p0) ? (p1 - p0) : -1;

    if (rc != 0 || dt < 18 || dt > 80 || pdt < 0 || pdt > 3) {
        dprintf(1, "[TEST] nanosleep_blocking FAIL: rc=%ld dt=%ld pdt=%ld\n",
                rc, dt, pdt);
        return;
    }
    dprintf(1, "[TEST] nanosleep_blocking PASS\n");
}

static void test_proc_stat(void)
{
    int fd = open("/proc/stat", TSK_O_RDONLY);
    char buf[512];
    long n;
    if (fd < 0) {
        dprintf(1, "[TEST] proc_stat FAIL: open failed (rc=%d)\n", fd);
        return;
    }
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        dprintf(1, "[TEST] proc_stat FAIL: short read (n=%ld)\n", n);
        return;
    }
    buf[n] = '\0';
    if (!has_substr(buf, "cpu ") || !has_substr(buf, "cpu0 ")) {
        dprintf(1, "[TEST] proc_stat FAIL: missing cpu/cpu0 fields\n");
        return;
    }
    dprintf(1, "[TEST] proc_stat PASS\n");
}

struct test_vfs_stat {
    uint64_t size;
    uint32_t type;
    uint32_t mode;
    uint64_t blocks;
    uint64_t st_dev;
    uint64_t st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_rdev;
    uint64_t st_size;
    uint64_t st_blksize;
    uint64_t st_blocks;
    int64_t  st_atime;
    int64_t  st_mtime;
    int64_t  st_ctime;
};

static void test_permission_tools(int ext4)
{
    static const struct {
        const char *binary;
        const char *tmp_args;
        const char *ext_args;
        int expected;
    } cases[] = {
        { "/bin/chmod", "chmod 0751 /tmp/perm", "chmod 0751 /mnt/e4/perm", 0 },
        { "/bin/chown", "chown 21:34 /tmp/perm", "chown 21:34 /mnt/e4/perm", 0 },
        { "/bin/chown", "chown 55 /tmp/perm", "chown 55 /mnt/e4/perm", 0 },
        { "/bin/chmod", "chmod 0800 /tmp/perm", "chmod 0800 /mnt/e4/perm", 1 },
        { "/bin/chown", "chown 1:x /tmp/perm", "chown 1:x /mnt/e4/perm", 1 },
        { "/bin/chown", "chown 2147483648 /tmp/perm", "chown 2147483648 /mnt/e4/perm", 1 },
    };
    const char *path = ext4 ? "/mnt/e4/perm" : "/tmp/perm";
    const char *name = ext4 ? "permissions_ext4" : "permissions_tmpfs";
    if (sys_mkdir(path, 0700) != 0) {
        dprintf(1, "[TEST] %s FAIL: scratch mkdir\n", name);
        return;
    }
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        int status = 0;
        long detail = 0;
        const char *args = ext4 ? cases[i].ext_args : cases[i].tmp_args;
        if (spawn_and_wait(cases[i].binary, args, &status, &detail) != 0 ||
            !TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != cases[i].expected) {
            dprintf(1, "[TEST] %s FAIL: %s status=0x%x detail=%ld\n",
                    name, args, (unsigned)status, detail);
            (void)sys_rmdir(path);
            return;
        }
    }
    struct test_vfs_stat st;
    long rc = sys_stat(path, &st);
    if (sys_rmdir(path) != 0 || rc != 0 || (st.st_mode & 07777u) != 0751 ||
        st.st_uid != 55 || st.st_gid != 34) {
        dprintf(1, "[TEST] %s FAIL: mode, uid, preserved gid or cleanup\n", name);
        return;
    }
    dprintf(1, "[TEST] %s PASS\n", name);
}

static void test_initrd_rootfs_layout(void)
{
    static const char *const required[] = {
        "/bin/ls",
        "/bin/reboot",
        "/bin/ps",
        "/etc/vanilla/themes/nord-dark.ini",
        "/usr/share/vanilla/cursors/arrow.argb",
        "/etc/services.conf",
    };

    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); i++) {
        struct test_vfs_stat st;
        if (sys_stat(required[i], &st) != 0 || st.size == 0) {
            dprintf(1, "[TEST] initrd_rootfs_layout FAIL: missing or empty %s\n",
                    required[i]);
            return;
        }
    }

    /* Verify symlink resolution works (/bin/VSRV.ELF -> vsrv) */
    struct test_vfs_stat st_sym;
    if (sys_stat("/bin/VSRV.ELF", &st_sym) != 0 || st_sym.size == 0) {
        dprintf(1, "[TEST] initrd_rootfs_layout FAIL: symlink /bin/VSRV.ELF broken\n");
        return;
    }

    dprintf(1, "[TEST] initrd_rootfs_layout PASS\n");
}

static void test_tmpfs_isolation(void)
{
    static const char root_file[] = "/root_iso_probe.txt";
    static const char tmp_file[] = "/tmp/tmp_iso_probe.txt";
    static const char run_file[] = "/var/run/run_iso_probe.txt";
    static const char moved_file[] = "/tmp/tmp_iso_moved.txt";
    struct test_vfs_stat st;

    (void)sys_unlink(root_file);
    (void)sys_unlink(tmp_file);
    (void)sys_unlink(run_file);
    (void)sys_unlink(moved_file);

    int fd1 = open(root_file, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    int fd2 = open(tmp_file, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    int fd3 = open(run_file, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd1 < 0 || fd2 < 0 || fd3 < 0) {
        if (fd1 >= 0) close(fd1);
        if (fd2 >= 0) close(fd2);
        if (fd3 >= 0) close(fd3);
        dprintf(1, "[TEST] tmpfs_isolation FAIL: open failed (%d %d %d)\n", fd1, fd2, fd3);
        return;
    }

    (void)write(fd1, "ROOT", 4);
    (void)write(fd2, "TMP!", 4);
    (void)write(fd3, "RUN!", 4);
    close(fd1);
    close(fd2);
    close(fd3);

    /* Ensure instances do not alias each other */
    if (sys_stat("/tmp/root_iso_probe.txt", &st) == 0 ||
        sys_stat("/tmp_iso_probe.txt", &st) == 0 ||
        sys_stat("/var/run/tmp_iso_probe.txt", &st) == 0 ||
        sys_stat("/tmp/run_iso_probe.txt", &st) == 0) {
        (void)sys_unlink(root_file);
        (void)sys_unlink(tmp_file);
        (void)sys_unlink(run_file);
        dprintf(1, "[TEST] tmpfs_isolation FAIL: cross-mount aliasing detected\n");
        return;
    }

    /* Verify rename + truncate within /tmp */
    if (sys_rename(tmp_file, moved_file) != 0 ||
        sys_stat(tmp_file, &st) == 0 ||
        sys_stat(moved_file, &st) != 0 || st.size != 4) {
        (void)sys_unlink(root_file);
        (void)sys_unlink(tmp_file);
        (void)sys_unlink(moved_file);
        (void)sys_unlink(run_file);
        dprintf(1, "[TEST] tmpfs_isolation FAIL: rename check failed\n");
        return;
    }

    int fd_tr = open(moved_file, TSK_O_WRONLY | TSK_O_TRUNC);
    if (fd_tr < 0) {
        (void)sys_unlink(root_file);
        (void)sys_unlink(moved_file);
        (void)sys_unlink(run_file);
        dprintf(1, "[TEST] tmpfs_isolation FAIL: truncate reopen failed\n");
        return;
    }
    close(fd_tr);

    int ok_trunc = (sys_stat(moved_file, &st) == 0 && st.size == 0);
    (void)sys_unlink(root_file);
    (void)sys_unlink(moved_file);
    (void)sys_unlink(run_file);

    if (!ok_trunc) {
        dprintf(1, "[TEST] tmpfs_isolation FAIL: O_TRUNC did not zero size\n");
        return;
    }

    dprintf(1, "[TEST] tmpfs_isolation PASS\n");
}

static uint8_t g_fs_io_buf[32768];

static int str_eq_local(const char *a, const char *b)
{
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int verify_big_file(const char *path, size_t expected_min_bytes)
{
    int fd = open(path, TSK_O_RDONLY);
    if (fd < 0)
        return -1;
    size_t total = 0;
    for (;;) {
        long r = read(fd, g_fs_io_buf, sizeof(g_fs_io_buf));
        if (r < 0) {
            close(fd);
            return -2;
        }
        if (r == 0)
            break;
        for (long j = 0; j < r; j++) {
            size_t off = total + (size_t)j;
            uint8_t exp = (uint8_t)(((off >> 12) * 37u + (off & 0xFFu) * 13u + 0x5Au) & 0xFFu);
            if (g_fs_io_buf[j] != exp) {
                close(fd);
                return -3;
            }
        }
        total += (size_t)r;
    }
    close(fd);
    if (total < expected_min_bytes)
        return -4;
    return 0;
}

static int read_exact_small(const char *path, char *out, size_t cap, long *out_len)
{
    int fd = open(path, TSK_O_RDONLY);
    if (fd < 0)
        return -1;
    long n = read(fd, out, cap - 1);
    close(fd);
    if (n < 0)
        return -2;
    out[n] = '\0';
    if (out_len)
        *out_len = n;
    return 0;
}

static int check_dirent_present(const char *dir_path, const char *target_name)
{
    int fd = open(dir_path, TSK_O_RDONLY);
    if (fd < 0)
        return 0;
    uint8_t dbuf[2048];
    int found = 0;
    for (;;) {
        long n = sys_getdents64(fd, dbuf, sizeof(dbuf));
        if (n <= 0)
            break;
        long pos = 0;
        while (pos < n) {
            struct linux_dirent64 *de = (struct linux_dirent64 *)(dbuf + pos);
            if (de->d_reclen == 0)
                break;
            if (str_eq_local(de->d_name, target_name)) {
                found = 1;
                break;
            }
            pos += de->d_reclen;
        }
        if (found)
            break;
    }
    close(fd);
    return found;
}

static void test_directory_continuation(void)
{
    enum { FILES = 270 };
    const char *dir = "/tmp/readdir";
    char path[] = "/tmp/readdir/f000";
    uint64_t seen[(FILES + 63) / 64] = {0};
    int made = 0, found = 0, fd = -1;
    long offset = 0;
    int ok = sys_mkdir(dir, 0700) == 0;
    if (!ok) {
        dprintf(1, "[TEST] directory_continuation FAIL: mkdir\n");
        return;
    }

    for (; made < FILES; made++) {
        path[sizeof(path) - 4] = '0' + made / 100;
        path[sizeof(path) - 3] = '0' + made / 10 % 10;
        path[sizeof(path) - 2] = '0' + made % 10;
        fd = open(path, TSK_O_CREAT | TSK_O_WRONLY);
        if (fd < 0)
            break;
        close(fd);
    }

    fd = open(dir, TSK_O_RDONLY);
    ok = fd >= 0 && made == FILES;
    while (ok) {
        uint64_t buf[33];
        long n = sys_getdents64(fd, buf, sizeof(buf));
        if (n <= 0) {
            ok = n == 0 && found == FILES && offset == FILES + 2;
            break;
        }
        for (long pos = 0; pos < n;) {
            struct linux_dirent64 *de = (void *)((uint8_t *)buf + pos);
            if (!de->d_reclen || pos + de->d_reclen > n || de->d_off != ++offset) {
                ok = 0;
                break;
            }
            pos += de->d_reclen;
            const char *s = de->d_name;
            if (str_eq_local(s, ".") || str_eq_local(s, ".."))
                continue;
            int i = (s[1] - '0') * 100 + (s[2] - '0') * 10 + s[3] - '0';
            if (s[0] != 'f' || s[4] || i < 0 || i >= FILES ||
                (seen[i / 64] & (1ULL << (i % 64)))) {
                ok = 0;
                break;
            }
            seen[i / 64] |= 1ULL << (i % 64);
            found++;
        }
    }
    if (fd >= 0)
        close(fd);
    for (int i = 0; i < made; i++) {
        path[sizeof(path) - 4] = '0' + i / 100;
        path[sizeof(path) - 3] = '0' + i / 10 % 10;
        path[sizeof(path) - 2] = '0' + i % 10;
        if (sys_unlink(path) != 0)
            ok = 0;
    }
    if (sys_rmdir(dir) != 0 || !ok)
        dprintf(1, "[TEST] directory_continuation FAIL: created=%d found=%d offset=%ld\n",
                made, found, offset);
    else
        dprintf(1, "[TEST] directory_continuation PASS\n");
}

static void test_mount_negative(void)
{
    struct test_vfs_stat st;
    long r1 = sys_mount("/dev/no_such_blk", "/mnt", "ext4", 0);
    long r2 = sys_mount("/dev/no_such_blk", "/bin/ls", "ext4", 0);
    long r3 = sys_umount2("/no_such_mnt", 0);
    if (r1 != -19 || r2 != -20 || r3 != -22) {
        dprintf(1, "[TEST] mount_negative FAIL: r1=%ld r2=%ld r3=%ld\n", r1, r2, r3);
        return;
    }
    if (sys_stat("/dev/hda", &st) == 0) {
        long r4 = sys_mount("/dev/hda", "/mnt", "ext4", 0);
        if (r4 != -22) {
            dprintf(1, "[TEST] mount_negative FAIL: blank hda rc=%ld\n", r4);
            return;
        }
    }
    dprintf(1, "[TEST] mount_negative PASS\n");
}

static void move_test_name(char *path, size_t size, int index)
{
    path[size - 4] = '0' + index / 100;
    path[size - 3] = '0' + index / 10 % 10;
    path[size - 2] = '0' + index % 10;
}

static void test_move_preserves_entries(void)
{
    char src[] = "/tmp/move_src/f000";
    char dst[] = "/var/run/move_dst/f000";
    struct test_vfs_stat st;
    enum { FILES = 130 };
    if (sys_lstat("/var/run/move_dst", &st) == 0 ||
        sys_mkdir("/tmp/move_src", 0700) != 0) {
        dprintf(1, "[TEST] move_preserves_entries FAIL: scratch directories\n");
        return;
    }

    int made = 0;
    for (; made < FILES; made++) {
        move_test_name(src, sizeof(src), made);
        int fd = open(src, TSK_O_CREAT | TSK_O_WRONLY);
        if (fd < 0)
            break;
        int value = made;
        long n = write(fd, &value, sizeof(value));
        if (close(fd) != 0 || n != sizeof(value)) {
            (void)sys_unlink(src);
            break;
        }
    }
    int status = 0;
    long detail = 0;
    int ok = made == FILES &&
             spawn_and_wait("/bin/mv", "mv /tmp/move_src /var/run/move_dst",
                            &status, &detail) == 0 && TSK_WIFEXITED(status);
    int moved = 0;
    for (int i = 0; i < made; i++) {
        move_test_name(src, sizeof(src), i);
        move_test_name(dst, sizeof(dst), i);
        int at_src = sys_lstat(src, &st) == 0;
        int at_dst = sys_lstat(dst, &st) == 0;
        int fd = open(at_dst ? dst : src, TSK_O_RDONLY);
        int value = -1;
        if (at_src == at_dst || fd < 0 ||
            read(fd, &value, sizeof(value)) != sizeof(value) || value != i)
            ok = 0;
        if (fd >= 0)
            close(fd);
        if (at_src)
            (void)sys_unlink(src);
        if (at_dst) {
            moved++;
            (void)sys_unlink(dst);
        }
    }
    /* Older kernels may report EOF early. Every omitted file must survive
     * at the source and the utility must report that the move was partial. */
    int complete = moved == FILES && sys_lstat("/tmp/move_src", &st) != 0;
    if (!ok || (moved != 126 && moved != FILES) ||
        (TSK_WEXITSTATUS(status) == 0) != complete)
        dprintf(1, "[TEST] move_preserves_entries FAIL: made=%d moved=%d status=0x%x\n",
                made, moved, (unsigned)status);
    else {
        dprintf(1, "[testdrv] move: moved=%d retained=%d\n", moved, made - moved);
        dprintf(1, "[TEST] move_preserves_entries PASS\n");
    }
    (void)sys_rmdir("/tmp/move_src");
    (void)sys_rmdir("/var/run/move_dst");
}

static void test_recursive_utilities(int ext4)
{
    static const char script[] =
        "cd /tmp || exit 1\n"
        "/bin/mkdir walk_src || exit 2\n"
        "/bin/mkdir -p walk_src/a/b walk_src/x/y || exit 3\n"
        "echo leaf > walk_src/a/left || exit 4\n"
        "echo leaf > walk_src/a/right || exit 5\n"
        "echo leaf > walk_src/x/left || exit 6\n"
        "echo leaf > walk_src/x/right || exit 7\n"
        "echo first > walk_src/a/b/file || exit 8\n"
        "echo second > walk_src/x/y/file || exit 9\n"
        "echo last > walk_src/tail || exit 10\n"
        "/bin/mv walk_link walk_src/link || exit 11\n"
        "/bin/cp walk_src/tail walk_src/tail && exit 12\n"
        "/bin/cp -r walk_src walk_src/child && exit 13\n"
        "test ! -e walk_src/child || exit 14\n"
        "/bin/mkdir $1/walk_dst || exit 15\n"
        "/bin/cp -r walk_src $1/walk_dst/copy || exit 16\n"
        "/bin/mv walk_src $1/walk_dst/moved || exit 17\n"
        "test ! -e walk_src || exit 18\n"
        "cd $1/walk_dst || exit 19\n"
        "test \"$(/bin/cat copy/a/b/file)\" = first || exit 20\n"
        "test \"$(/bin/cat copy/x/y/file)\" = second || exit 21\n"
        "test \"$(/bin/cat moved/tail)\" = last || exit 22\n"
        "test -h copy/link || exit 23\n"
        "test -h moved/link || exit 24\n"
        "/bin/mv -n moved/tail copy/a/b/file || exit 25\n"
        "test \"$(/bin/cat copy/a/b/file)\" = first || exit 26\n"
        "/bin/mv -f moved/tail copy/a/b/file || exit 27\n"
        "test \"$(/bin/cat copy/a/b/file)\" = last || exit 28\n"
        "cd $1 || exit 29\n"
        "/bin/rm -rf walk_dst || exit 30\n"
        "test ! -e walk_dst || exit 31\n";
    const char *name = ext4 ? "recursive_ext4" : "recursive_tmpfs";
    const char *path = "/tmp/walk_test.sh";
    int fd = open(path, TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0) {
        dprintf(1, "[TEST] %s FAIL: script open rc=%d\n", name, fd);
        return;
    }
    long wr = write(fd, script, sizeof(script) - 1);
    if (close(fd) != 0 || wr != (long)sizeof(script) - 1) {
        (void)sys_unlink(path);
        dprintf(1, "[TEST] %s FAIL: script write rc=%ld\n", name, wr);
        return;
    }
    if (sys_symlink(path, "/tmp/walk_link") != 0) {
        (void)sys_unlink(path);
        dprintf(1, "[TEST] %s FAIL: symlink setup\n", name);
        return;
    }
    int status = 0;
    long detail = 0;
    const char *cmd = ext4 ? "tsh /tmp/walk_test.sh /mnt/e4" : "tsh /tmp/walk_test.sh /tmp";
    int rc = spawn_and_wait("/bin/tsh", cmd, &status, &detail);
    (void)sys_unlink("/tmp/walk_link");
    (void)sys_unlink(path);
    if (rc || !TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 0) {
        dprintf(1, "[TEST] %s FAIL: rc=%d detail=%ld status=0x%x code=%d\n",
                name, rc, detail, (unsigned)status, TSK_WEXITSTATUS(status));
        return;
    }
    dprintf(1, "[TEST] %s PASS\n", name);
}

static long sys_openat(int dirfd, const char *path, long flags)
{
    register long mode __asm__("r10") = 0600;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(257L), "D"((long)dirfd), "S"((long)(uintptr_t)path),
                        "d"(flags), "r"(mode)
                      : "rcx", "r11", "memory");
    return ret;
}

static int check_ext4_openat(void)
{
    const char *old = "/mnt/e4/wdir/tempdir";
    const char *moved = "/mnt/e4/wdir/moved";
    int dir = open(old, TSK_O_RDONLY);
    if (dir < 0)
        return 0;

    /* The existing final unmount must succeed after these references drop. */
    int ok = sys_umount2("/mnt/e4", 0) == -16 && /* EBUSY */
             sys_rename(old, moved) == 0 && sys_mkdir(old, 0755) == 0;
    int fd = sys_openat(dir, "created", 0x40 | 0x80 | 1); /* Linux O_CREAT | O_EXCL | O_WRONLY */
    if (fd < 0 || write(fd, "x", 1) != 1)
        ok = 0;
    if (fd >= 0)
        close(fd);
    char byte;
    fd = sys_openat(dir, "../moved/created", 0);
    if (fd < 0 || read(fd, &byte, 1) != 1 || byte != 'x')
        ok = 0;
    if (fd >= 0)
        close(fd);
    fd = sys_openat(dir, "../tempdir/created", 0);
    if (fd != -2) /* ENOENT */
        ok = 0;
    if (fd >= 0)
        close(fd);
    close(dir);
    return ok && sys_unlink("/mnt/e4/wdir/moved/created") == 0 && sys_rmdir(moved) == 0;
}

/* Syscall 262 returns Linux x86_64 metadata, unlike the native stat above. */
struct test_linux_stat {
    uint64_t dev, ino, nlink;
    uint32_t mode, uid, gid, pad;
    uint64_t rdev;
    int64_t size, blksize, blocks;
    int64_t times[6], reserved[3];
};
_Static_assert(sizeof(struct test_linux_stat) == 144, "Linux x86_64 stat size");

static long sys_newfstatat(int dirfd, const char *path, struct test_linux_stat *st, long flags)
{
    register long r10 __asm__("r10") = flags;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(262L), "D"((long)dirfd), "S"(path), "d"(st), "r"(r10)
                      : "rcx", "r11", "memory");
    return ret;
}

static int check_ext4_newfstatat(void)
{
    const char *sub = "/mnt/e4/wdir/sub";
    const char *moved = "/mnt/e4/wdir/moved";
    struct test_vfs_stat expected;
    struct test_linux_stat st;
    int dir = open(sub, TSK_O_RDONLY);
    if (dir < 0)
        return 0;
    if (sys_rename(sub, moved) != 0) {
        close(dir);
        return 0;
    }

    int ok = sys_stat("/mnt/e4/wdir/moved/new.txt", &expected) == 0 &&
             sys_newfstatat(dir, "new.txt", &st, 0) == 0 &&
             st.ino == expected.st_ino && st.size == 5 && st.mode == expected.st_mode &&
             st.uid == 1000 && st.gid == 1000 &&
             sys_stat("/mnt/e4/a/b/c/hello.txt", &expected) == 0 &&
             sys_newfstatat(dir, "../../link_hello", &st, 0) == 0 &&
             st.ino == expected.st_ino && st.size == (int64_t)expected.size &&
             sys_lstat("/mnt/e4/link_hello", &expected) == 0 &&
             sys_newfstatat(dir, "../../link_hello", &st, 0x100) == 0 && /* AT_SYMLINK_NOFOLLOW */
             st.ino == expected.st_ino && st.mode == expected.st_mode;
    close(dir);
    return sys_rename(moved, sub) == 0 && ok;
}

static long sys_readlinkat(int dirfd, const char *path, char *buf, long size)
{
    register long r10 __asm__("r10") = size;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(267L), "D"((long)dirfd), "S"(path), "d"(buf), "r"(r10)
                      : "rcx", "r11", "memory");
    return ret;
}

static int check_ext4_readlinkat(void)
{
    const char *sub = "/mnt/e4/wdir/sub";
    const char *moved = "/mnt/e4/wdir/moved";
    char target[32] = {0};
    char prefix[] = "!!!!";
    int dir = open(sub, TSK_O_RDONLY);
    if (dir < 0)
        return 0;

    /* Leave a sentinel after both the complete target and a truncated read. */
    target[sizeof("../missing") - 1] = '!';
    int ok = sys_symlink("../missing", "/mnt/e4/wdir/sub/dangling") == 0 &&
             sys_symlink("../..", "/mnt/e4/wdir/sub/root") == 0 &&
             sys_rename(sub, moved) == 0 &&
             sys_readlinkat(dir, "dangling", target, sizeof(target)) == (long)sizeof("../missing") - 1 &&
             str_eq_local(target, "../missing!") &&
             sys_readlinkat(dir, "root/link_hello", prefix, 3) == 3 &&
             str_eq_local(prefix, "a/b!") &&
             sys_readlinkat(dir, "new.txt", target, sizeof(target)) == TSK_EINVAL_RC;
    close(dir);
    return ok && sys_unlink("/mnt/e4/wdir/moved/dangling") == 0 &&
           sys_unlink("/mnt/e4/wdir/moved/root") == 0 && sys_rename(moved, sub) == 0;
}

static int check_ext4_path_only(void)
{
    enum { PATH_ONLY = 0x200000, DIRECTORY = 0x10000, NOFOLLOW = 0x20000, EMPTY = 0x1000 };
    const char *sub = "/mnt/e4/wdir/sub";
    const char *moved = "/mnt/e4/wdir/moved";
    struct test_linux_stat st, orig;
    char buf[16] = {0};
    int dir = sys_openat(-100, sub, PATH_ONLY | DIRECTORY);
    if (dir < 0)
        return 0;
    int file = sys_openat(dir, "new.txt", PATH_ONLY);
    int ok = file >= 0 && sys_newfstatat(dir, "new.txt", &orig, 0) == 0 &&
             sys_symlink("missing", "/mnt/e4/wdir/sub/link") == 0;
    int link = sys_openat(dir, "link", PATH_ONLY | NOFOLLOW);
    ok = ok && link >= 0 && sys_rename(sub, moved) == 0 &&
         sys_rename("/mnt/e4/wdir/moved/new.txt", "/mnt/e4/wdir/moved/other") == 0 &&
         sys_newfstatat(dir, "other", &st, 0) == 0 && st.ino == orig.ino &&
         sys_chmod("/mnt/e4/wdir/moved/other", 0600) == 0 &&
         sys_newfstatat(file, "", &st, EMPTY) == 0 && st.ino == orig.ino && st.size == 5 &&
         (st.mode & 0777) == 0600 && sys_chmod("/mnt/e4/wdir/moved/other", 0640) == 0 &&
         read(file, buf, 1) == -9 && /* EBADF */
         dup2(link, file) == file;
    if (link >= 0)
        close(link);
    ok = ok && sys_rename("/mnt/e4/wdir/moved/link", "/mnt/e4/wdir/moved/alias") == 0 &&
         sys_newfstatat(file, "", &st, EMPTY) == 0 && (st.mode & 0170000) == 0120000 &&
         sys_readlinkat(file, "", buf, sizeof(buf)) == 7 && str_eq_local(buf, "missing") &&
         sys_umount2("/mnt/e4", 0) == -16; /* EBUSY */
    if (file >= 0)
        close(file);
    close(dir);
    return ok && sys_unlink("/mnt/e4/wdir/moved/alias") == 0 &&
           sys_rename("/mnt/e4/wdir/moved/other", "/mnt/e4/wdir/moved/new.txt") == 0 &&
           sys_rename(moved, sub) == 0;
}

/* Two Linux x86_64 timespecs, each a signed seconds/nanoseconds pair. */
static long sys_utimensat(int dirfd, const char *path, const int64_t times[4], long flags)
{
    register long r10 __asm__("r10") = flags;
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(280L), "D"((long)dirfd), "S"(path), "d"(times), "r"(r10)
                      : "rcx", "r11", "memory");
    return ret;
}

static int check_ext4_utimensat(const char *dev)
{
    enum { CWD = -100, NOFOLLOW = 0x100, OMIT = 0x3ffffffe };
    const char *link = "/mnt/e4/link_hello";
    const int64_t original[4] = {-1, 999999999, 123, 0};
    const int64_t partial[4] = {INT64_MAX, OMIT, 1700000000, 456};
    const int64_t overflow[4] = {111, 0, INT64_MAX, 0};
    struct test_linux_stat st;
    int dir = open("/mnt/e4", TSK_O_RDONLY);
    if (dir < 0)
        return 0;
    int fd = sys_openat(dir, "a/b/c/hello.txt", 0);
    int ok = fd >= 0 && sys_utimensat(dir, "link_hello", original, 0) == 0 &&
             sys_rename("/mnt/e4/a/b/c", "/mnt/e4/a/b/renamed") == 0 &&
             sys_utimensat(fd, NULL, partial, 0) == 0 &&
             sys_newfstatat(fd, "", &st, 0x1000) == 0 && /* AT_EMPTY_PATH */
             st.times[0] == -1 && st.times[2] == 1700000000 &&
             sys_rename("/mnt/e4/a/b/renamed", "/mnt/e4/a/b/c") == 0 &&
             sys_utimensat(dir, "link_hello", original, NOFOLLOW) == 0 &&
             sys_utimensat(dir, "link_hello", overflow, 0) == -75; /* EOVERFLOW */
    if (fd >= 0)
        close(fd);
    close(dir);
    /* An overflowing mtime must not commit the accompanying atime. */
    return ok && sys_umount2("/mnt/e4", 0) == 0 && sys_mount(dev, "/mnt/e4", "ext4", 0) == 0 &&
           sys_newfstatat(CWD, link, &st, 0) == 0 &&
           st.times[0] == -1 && st.times[1] == 0 && st.times[2] == 1700000000 &&
           st.times[3] == 0 && st.times[4] > 0 &&
           sys_newfstatat(CWD, link, &st, NOFOLLOW) == 0 &&
           st.times[0] == -1 && st.times[1] == 0 && st.times[2] == 123 &&
           st.times[3] == 0 && st.times[4] > 0;
}

static void test_ext4_fat32_images(void)
{
    struct test_vfs_stat st;
    const char *ext4_dev = NULL;
    const char *fat_dev = NULL;

    if (sys_stat("/dev/vda", &st) == 0)
        ext4_dev = "/dev/vda";
    else if (sys_stat("/dev/sda", &st) == 0)
        ext4_dev = "/dev/sda";

    if (sys_stat("/dev/vdb", &st) == 0)
        fat_dev = "/dev/vdb";
    else if (sys_stat("/dev/sdb", &st) == 0)
        fat_dev = "/dev/sdb";

    if (!ext4_dev && !fat_dev)
        return;

    if (ext4_dev && !fat_dev) {
        (void)sys_mkdir("/mnt/neg", 0755);
        long mrc = sys_mount(ext4_dev, "/mnt/neg", "ext4", 0);
        if (mrc == -22) {
            dprintf(1, "[TEST] ext4_corrupt_sb_reject PASS rc=%ld\n", mrc);
        } else {
            if (mrc == 0)
                (void)sys_umount2("/mnt/neg", 0);
            dprintf(1, "[TEST] ext4_corrupt_sb_reject FAIL rc=%ld\n", mrc);
        }
        return;
    }

    if (!ext4_dev || !fat_dev) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: expected both ext4 and fat32 drives\n");
        return;
    }

    (void)sys_umount2("/disk", 0);
    (void)sys_mkdir("/mnt/e4", 0755);
    (void)sys_mkdir("/mnt/fat", 0755);

    long m_e4 = sys_mount(ext4_dev, "/mnt/e4", "ext4", 0);
    if (m_e4 != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: mount %s ext4 rc=%ld\n", ext4_dev, m_e4);
        return;
    }
    long m_fat = sys_mount(fat_dev, "/mnt/fat", "fat32", 0);
    if (m_fat != 0) {
        (void)sys_umount2("/mnt/e4", 0);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: mount %s fat32 rc=%ld\n", fat_dev, m_fat);
        return;
    }

    test_recursive_utilities(1);

    /* 1. Verify ext4 pre-populated contents (>10 MiB file, nested file, symlink, getdents64). */
    int v_big = verify_big_file("/mnt/e4/big.bin", 10u * 1024u * 1024u + 1u);
    if (v_big != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 big.bin verify=%d\n", v_big);
        goto umount_fail;
    }

    char sbuf[128];
    long slen = 0;
    if (read_exact_small("/mnt/e4/a/b/c/hello.txt", sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "hello from nested ext4\n")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 nested hello.txt mismatch\n");
        goto umount_fail;
    }

    if (sys_lstat("/mnt/e4/link_hello", &st) != 0 || st.type != 7) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 lstat symlink type=%u\n", st.type);
        goto umount_fail;
    }

    long rl = sys_readlink("/mnt/e4/link_hello", sbuf, sizeof(sbuf) - 1);
    if (rl <= 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 readlink rc=%ld\n", rl);
        goto umount_fail;
    }
    sbuf[rl] = '\0';
    if (!str_eq_local(sbuf, "a/b/c/hello.txt")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 readlink target=%s\n", sbuf);
        goto umount_fail;
    }

    if (read_exact_small("/mnt/e4/link_hello", sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "hello from nested ext4\n")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 follow symlink content mismatch\n");
        goto umount_fail;
    }

    if (!check_dirent_present("/mnt/e4", "big.bin") ||
        !check_dirent_present("/mnt/e4", "link_hello")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 getdents64 missing entries\n");
        goto umount_fail;
    }

    /* 2. ext4 R/W mutations: mkdir, create, append, truncate shrink, symlink, chmod/chown, rename, unlink, rmdir */
    if (sys_mkdir("/mnt/e4/wdir", 0755) != 0 ||
        sys_mkdir("/mnt/e4/wdir/sub", 0755) != 0 ||
        sys_mkdir("/mnt/e4/wdir/tempdir", 0755) != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 mkdir\n");
        goto umount_fail;
    }

    int fd = open("/mnt/e4/wdir/sub/new.txt", TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0 || write(fd, "ABCD", 4) != 4) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 create/write\n");
        goto umount_fail;
    }
    close(fd);

    fd = open("/mnt/e4/wdir/sub/new.txt", TSK_O_WRONLY | TSK_O_APPEND);
    if (fd < 0 || write(fd, "EFGH", 4) != 4) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 append\n");
        goto umount_fail;
    }
    close(fd);

    if (sys_truncate("/mnt/e4/wdir/sub/new.txt", 5) != 0 ||
        sys_stat("/mnt/e4/wdir/sub/new.txt", &st) != 0 || st.size != 5 ||
        read_exact_small("/mnt/e4/wdir/sub/new.txt", sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "ABCDE")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 truncate shrink\n");
        goto umount_fail;
    }

    if (sys_chmod("/mnt/e4/wdir/sub/new.txt", 0640) != 0 ||
        sys_chown("/mnt/e4/wdir/sub/new.txt", 1000, 1000) != 0 ||
        sys_stat("/mnt/e4/wdir/sub/new.txt", &st) != 0 ||
        (st.st_mode & 0777u) != 0640u || st.st_uid != 1000u || st.st_gid != 1000u) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 chmod/chown\n");
        goto umount_fail;
    }

    if (!check_ext4_openat()) {
        dprintf(1, "[TEST] openat_ext4 FAIL\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] openat_ext4 PASS\n");

    if (!check_ext4_newfstatat()) {
        dprintf(1, "[TEST] newfstatat_ext4 FAIL\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] newfstatat_ext4 PASS\n");

    if (!check_ext4_readlinkat()) {
        dprintf(1, "[TEST] readlinkat_ext4 FAIL\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] readlinkat_ext4 PASS\n");

    if (!check_ext4_path_only()) {
        dprintf(1, "[TEST] path_only_ext4 FAIL\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] path_only_ext4 PASS\n");

    test_permission_tools(1);

    if (sys_symlink("/mnt/e4/a/b/c/hello.txt", "/mnt/e4/wdir/abs_link") != 0 ||
        sys_rename("/mnt/e4/wdir/sub/new.txt", "/mnt/e4/wdir/renamed.txt") != 0 ||
        sys_stat("/mnt/e4/wdir/sub/new.txt", &st) == 0 ||
        sys_stat("/mnt/e4/wdir/renamed.txt", &st) != 0 || st.size != 5) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 symlink/rename\n");
        goto umount_fail;
    }

    fd = open("/mnt/e4/wdir/tmpdel.txt", TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0 || write(fd, "bye", 3) != 3) {
        if (fd >= 0) close(fd);
        goto umount_fail;
    }
    close(fd);
    if (sys_unlink("/mnt/e4/wdir/tmpdel.txt") != 0 ||
        sys_rmdir("/mnt/e4/wdir/tempdir") != 0 ||
        sys_rmdir("/mnt/e4/wdir") == 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 unlink/rmdir\n");
        goto umount_fail;
    }

    fd = open("/mnt/e4/wdir/ftrunc.bin", TSK_O_RDWR | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0)
        goto umount_fail;
    for (int i = 0; i < 8192; i++)
        g_fs_io_buf[i] = (uint8_t)(i & 0xFFu);
    if (write(fd, g_fs_io_buf, 8192) != 8192 || sys_ftruncate(fd, 1234) != 0) {
        close(fd);
        goto umount_fail;
    }
    close(fd);
    if (sys_stat("/mnt/e4/wdir/ftrunc.bin", &st) != 0 || st.size != 1234) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 ftruncate\n");
        goto umount_fail;
    }

    /* 2b. ext4 demand-paged file mmap (close(fd), MAP_PRIVATE COW, MAP_SHARED + msync). */
    fd = open("/mnt/e4/wdir/mmap_e4.bin", TSK_O_RDWR | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0)
        goto umount_fail;
    for (int i = 0; i < 9000; i++)
        g_fs_io_buf[i] = (uint8_t)((i * 19 + 5) & 0xFFu);
    if (write(fd, g_fs_io_buf, 9000) != 9000) {
        close(fd);
        goto umount_fail;
    }
    close(fd);

    fd = open("/mnt/e4/wdir/mmap_e4.bin", TSK_O_RDONLY);
    if (fd < 0)
        goto umount_fail;
    volatile uint8_t *e4p = (volatile uint8_t *)mmap(
        NULL, 9000, VFS_PROT_READ | VFS_PROT_WRITE, VFS_MAP_PRIVATE, fd, 0);
    close(fd);
    if (!e4p || (long)(uintptr_t)e4p < 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_PRIVATE mmap failed\n");
        goto umount_fail;
    }
    for (int i = 0; i < 9000; i++) {
        if (e4p[i] != (uint8_t)((i * 19 + 5) & 0xFFu)) {
            (void)munmap((void *)(uintptr_t)e4p, 9000);
            dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_PRIVATE read mismatch at %d\n", i);
            goto umount_fail;
        }
    }
    e4p[0] ^= 0xFFu;
    e4p[4096] ^= 0xFFu;
    e4p[8500] ^= 0xFFu;
    (void)munmap((void *)(uintptr_t)e4p, 9000);

    fd = open("/mnt/e4/wdir/mmap_e4.bin", TSK_O_RDWR);
    if (fd < 0)
        goto umount_fail;
    e4p = (volatile uint8_t *)mmap(
        NULL, 9000, VFS_PROT_READ | VFS_PROT_WRITE, VFS_MAP_SHARED, fd, 0);
    close(fd);
    if (!e4p || (long)(uintptr_t)e4p < 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_SHARED mmap failed\n");
        goto umount_fail;
    }
    if (e4p[0] != 5u || e4p[4096] != (uint8_t)((4096 * 19 + 5) & 0xFFu)) {
        (void)munmap((void *)(uintptr_t)e4p, 9000);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_PRIVATE mutated disk\n");
        goto umount_fail;
    }
    e4p[17] = 0xA5u;
    e4p[5000] = 0x5Au;
    e4p[8999] = 0x3Cu;
    if (msync((void *)(uintptr_t)e4p, 9000, VFS_MS_SYNC) != 0) {
        (void)munmap((void *)(uintptr_t)e4p, 9000);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 msync failed\n");
        goto umount_fail;
    }
    e4p[18] = 0x7Eu;
    if (msync((void *)(uintptr_t)e4p, 4096, VFS_MS_SYNC) != 0) {
        (void)munmap((void *)(uintptr_t)e4p, 9000);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 second msync failed\n");
        goto umount_fail;
    }
    (void)munmap((void *)(uintptr_t)e4p, 9000);

    if (sys_stat("/mnt/e4/wdir/mmap_e4.bin", &st) != 0 || st.size != 9000) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_SHARED changed file size\n");
        goto umount_fail;
    }
    fd = open("/mnt/e4/wdir/mmap_e4.bin", TSK_O_RDONLY);
    if (fd < 0 || read(fd, g_fs_io_buf, 9000) != 9000 ||
        g_fs_io_buf[17] != 0xA5u || g_fs_io_buf[18] != 0x7Eu ||
        g_fs_io_buf[5000] != 0x5Au || g_fs_io_buf[8999] != 0x3Cu) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: ext4 MAP_SHARED persistence mismatch\n");
        goto umount_fail;
    }
    close(fd);

    /* 3. Verify FAT32 pre-populated contents (>10 MiB file, nested dir, mixed-case LFN). */
    v_big = verify_big_file("/mnt/fat/BIGFILE.BIN", 10u * 1024u * 1024u + 1u);
    if (v_big != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 BIGFILE.BIN verify=%d\n", v_big);
        goto umount_fail;
    }

    if (read_exact_small("/mnt/fat/dir1/dir2/nested.txt", sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "hello from nested fat32\n")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 nested.txt mismatch\n");
        goto umount_fail;
    }

    if (read_exact_small("/mnt/fat/Long Mixed Case File.txt", sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "mixed case LFN payload\n")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 LFN read mismatch\n");
        goto umount_fail;
    }

    if (!check_dirent_present("/mnt/fat", "BIGFILE.BIN") ||
        !check_dirent_present("/mnt/fat", "Long Mixed Case File.txt")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 getdents64 missing entries\n");
        goto umount_fail;
    }

    /* 4. FAT32 R/W mutations: nested mkdir, nested LFN create+append, cluster-chain shrink, LFN rename, unlink, rmdir */
    if (sys_mkdir("/mnt/fat/newdir", 0755) != 0 ||
        sys_mkdir("/mnt/fat/newdir/nested_sub", 0755) != 0 ||
        sys_mkdir("/mnt/fat/newdir/del_dir", 0755) != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 mkdir\n");
        goto umount_fail;
    }

    fd = open("/mnt/fat/newdir/nested_sub/Nested Mixed Case.txt",
              TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0 || write(fd, "FAT1-", 5) != 5) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 nested LFN create\n");
        goto umount_fail;
    }
    close(fd);

    fd = open("/mnt/fat/newdir/nested_sub/Nested Mixed Case.txt", TSK_O_WRONLY | TSK_O_APPEND);
    if (fd < 0 || write(fd, "FAT2", 4) != 4) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 nested LFN append\n");
        goto umount_fail;
    }
    close(fd);

    if (read_exact_small("/mnt/fat/newdir/nested_sub/Nested Mixed Case.txt",
                         sbuf, sizeof(sbuf), &slen) != 0 ||
        !str_eq_local(sbuf, "FAT1-FAT2")) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 nested LFN readback\n");
        goto umount_fail;
    }

    fd = open("/mnt/fat/shrink.bin", TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0)
        goto umount_fail;
    for (int i = 0; i < 16384; i++)
        g_fs_io_buf[i] = (uint8_t)((i * 7 + 3) & 0xFFu);
    if (write(fd, g_fs_io_buf, 16384) != 16384) {
        close(fd);
        goto umount_fail;
    }
    close(fd);

    if (sys_truncate("/mnt/fat/shrink.bin", 100) != 0 ||
        sys_stat("/mnt/fat/shrink.bin", &st) != 0 || st.size != 100) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 truncate shrink\n");
        goto umount_fail;
    }

    if (sys_rename("/mnt/fat/Long Mixed Case File.txt",
                   "/mnt/fat/newdir/Renamed Mixed Case File.txt") != 0 ||
        sys_stat("/mnt/fat/Long Mixed Case File.txt", &st) == 0 ||
        sys_stat("/mnt/fat/newdir/Renamed Mixed Case File.txt", &st) != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 LFN rename\n");
        goto umount_fail;
    }

    if (sys_unlink("/mnt/fat/newdir/nested_sub/Nested Mixed Case.txt") != 0 ||
        sys_rmdir("/mnt/fat/newdir/nested_sub") != 0 ||
        sys_rmdir("/mnt/fat/newdir/del_dir") != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: fat32 unlink/rmdir\n");
        goto umount_fail;
    }

    if (!check_ext4_utimensat(ext4_dev)) {
        dprintf(1, "[TEST] utimensat_ext4 FAIL: update or remount mismatch\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] utimensat_ext4 PASS\n");

    if (sys_utimensat(-100, "/mnt/fat/BIGFILE.BIN", NULL, 0) != -95) { /* EOPNOTSUPP */
        dprintf(1, "[TEST] utimensat_fat32 FAIL: expected EOPNOTSUPP\n");
        goto umount_fail;
    }
    dprintf(1, "[TEST] utimensat_fat32 PASS\n");

    if (sys_umount2("/mnt/e4", 0) != 0 || sys_umount2("/mnt/fat", 0) != 0) {
        dprintf(1, "[TEST] ext4_fat32_images FAIL: umount2 failed\n");
        return;
    }

    dprintf(1, "[TEST] ext4_fat32_images PASS\n");
    return;

umount_fail:
    (void)sys_umount2("/mnt/e4", 0);
    (void)sys_umount2("/mnt/fat", 0);
}

static void test_demand_file_mmap(void)
{
    const char *path = "/tmp/mmap_surv.bin";
    const size_t flen = 12345u;
    int fd = open(path, TSK_O_RDWR | TSK_O_CREAT | TSK_O_TRUNC);
    if (fd < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: create failed\n");
        return;
    }
    for (size_t i = 0; i < flen; i++)
        g_fs_io_buf[i] = (uint8_t)((i * 37u + 13u) & 0xFFu);
    if (write(fd, g_fs_io_buf, flen) != (long)flen) {
        close(fd);
        dprintf(1, "[TEST] demand_file_mmap FAIL: seed write failed\n");
        return;
    }
    close(fd);

    /* 1. Survives close(fd) + partial EOF tail zeroing + multi-page demand reads. */
    fd = open(path, TSK_O_RDONLY);
    if (fd < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: reopen rdonly\n");
        return;
    }
    volatile uint8_t *p = (volatile uint8_t *)mmap(
        NULL, flen, VFS_PROT_READ, VFS_MAP_PRIVATE, fd, 0);
    close(fd);
    if (!p || (long)(uintptr_t)p < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_PRIVATE ro mmap failed\n");
        return;
    }
    for (size_t i = 0; i < flen; i++) {
        if (p[i] != (uint8_t)((i * 37u + 13u) & 0xFFu)) {
            (void)munmap((void *)(uintptr_t)p, flen);
            dprintf(1, "[TEST] demand_file_mmap FAIL: read mismatch at %u\n", (unsigned)i);
            return;
        }
    }
    for (size_t i = flen; i < 16384u; i++) {
        if (p[i] != 0u) {
            (void)munmap((void *)(uintptr_t)p, flen);
            dprintf(1, "[TEST] demand_file_mmap FAIL: EOF tail nonzero at %u\n", (unsigned)i);
            return;
        }
    }
    if (munmap((void *)(uintptr_t)p, flen) != 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: munmap 1 failed\n");
        return;
    }

    /* 2. MAP_PRIVATE COW isolation (writes stay private, file unchanged). */
    fd = open(path, TSK_O_RDONLY);
    if (fd < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: reopen for COW\n");
        return;
    }
    p = (volatile uint8_t *)mmap(NULL, flen, VFS_PROT_READ | VFS_PROT_WRITE,
                                 VFS_MAP_PRIVATE, fd, 0);
    close(fd);
    if (!p || (long)(uintptr_t)p < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_PRIVATE rw mmap failed\n");
        return;
    }
    p[0] ^= 0xFFu;
    p[4096] ^= 0xFFu;
    p[9000] ^= 0xFFu;
    if (p[0] != (uint8_t)(13u ^ 0xFFu) ||
        p[4096] != (uint8_t)(((4096u * 37u + 13u) & 0xFFu) ^ 0xFFu) ||
        p[9000] != (uint8_t)(((9000u * 37u + 13u) & 0xFFu) ^ 0xFFu)) {
        (void)munmap((void *)(uintptr_t)p, flen);
        dprintf(1, "[TEST] demand_file_mmap FAIL: COW write not visible in mapping\n");
        return;
    }
    (void)munmap((void *)(uintptr_t)p, flen);

    fd = open(path, TSK_O_RDONLY);
    if (fd < 0 || read(fd, g_fs_io_buf, flen) != (long)flen) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] demand_file_mmap FAIL: verify read failed\n");
        return;
    }
    close(fd);
    if (g_fs_io_buf[0] != 13u ||
        g_fs_io_buf[4096] != (uint8_t)((4096u * 37u + 13u) & 0xFFu) ||
        g_fs_io_buf[9000] != (uint8_t)((9000u * 37u + 13u) & 0xFFu)) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_PRIVATE mutated underlying file\n");
        return;
    }

    /* 3. MAP_SHARED + page offset + msync + re-dirty writeback. */
    fd = open(path, TSK_O_RDWR);
    if (fd < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: open rdwr for MAP_SHARED\n");
        return;
    }
    p = (volatile uint8_t *)mmap(NULL, 8192u, VFS_PROT_READ | VFS_PROT_WRITE,
                                 VFS_MAP_SHARED, fd, 4096L);
    close(fd);
    if (!p || (long)(uintptr_t)p < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_SHARED mmap failed\n");
        return;
    }
    if (p[0] != (uint8_t)((4096u * 37u + 13u) & 0xFFu)) {
        (void)munmap((void *)(uintptr_t)p, 8192u);
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_SHARED offset mismatch\n");
        return;
    }
    p[0] = 0xAAu;
    p[4095] = 0xBBu;
    p[4096] = 0xCCu;
    if (msync((void *)(uintptr_t)p, 8192u, VFS_MS_SYNC) != 0) {
        (void)munmap((void *)(uintptr_t)p, 8192u);
        dprintf(1, "[TEST] demand_file_mmap FAIL: msync 1 failed\n");
        return;
    }
    p[10] = 0xDDu;
    if (msync((void *)(uintptr_t)p, 4096u, VFS_MS_SYNC) != 0) {
        (void)munmap((void *)(uintptr_t)p, 8192u);
        dprintf(1, "[TEST] demand_file_mmap FAIL: msync 2 failed\n");
        return;
    }
    if (munmap((void *)(uintptr_t)p, 8192u) != 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: munmap shared failed\n");
        return;
    }

    fd = open(path, TSK_O_RDONLY);
    if (fd < 0 || read(fd, g_fs_io_buf, flen) != (long)flen) {
        if (fd >= 0) close(fd);
        dprintf(1, "[TEST] demand_file_mmap FAIL: shared readback failed\n");
        return;
    }
    close(fd);
    if (g_fs_io_buf[4096] != 0xAAu || g_fs_io_buf[8191] != 0xBBu ||
        g_fs_io_buf[8192] != 0xCCu || g_fs_io_buf[4106] != 0xDDu) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: MAP_SHARED changes lost\n");
        return;
    }

    /* 4. Negative argument validation for mmap and msync. */
    fd = open(path, TSK_O_RDONLY);
    if (fd < 0) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: open rdonly for negative checks\n");
        return;
    }
    if (mmap(NULL, 4096, VFS_PROT_READ, VFS_MAP_PRIVATE, fd, 123L) != (void *)-1 ||
        mmap(NULL, 4096, VFS_PROT_READ | VFS_PROT_WRITE, VFS_MAP_SHARED, fd, 0) != (void *)-1 ||
        mmap(NULL, 4096, VFS_PROT_READ, VFS_MAP_SHARED | VFS_MAP_PRIVATE, fd, 0) != (void *)-1 ||
        mmap(NULL, 4096, VFS_PROT_READ, VFS_MAP_PRIVATE, 999, 0) != (void *)-1) {
        close(fd);
        dprintf(1, "[TEST] demand_file_mmap FAIL: negative mmap accepted invalid args\n");
        return;
    }
    close(fd);

    if (msync((void *)0x80000123ULL, 4096u, VFS_MS_SYNC) != -22 ||
        msync((void *)0x80000000ULL, 4096u, VFS_MS_ASYNC | VFS_MS_SYNC) != -22 ||
        msync((void *)0x80000000ULL, 4096u, 0x80) != -22 ||
        msync((void *)0x50000000ULL, 4096u, VFS_MS_SYNC) != -12) {
        dprintf(1, "[TEST] demand_file_mmap FAIL: negative msync validation failed\n");
        return;
    }

    /* 5. Negative Ring-3 #PF protection & NX enforcement + positive PROT_EXEC. */
    int rfd = open("/tmp/mmap_ro.dat", TSK_O_WRONLY | TSK_O_CREAT | TSK_O_TRUNC);
    if (rfd < 0 || write(rfd, "READONLY", 8) != 8) {
        if (rfd >= 0) close(rfd);
        dprintf(1, "[TEST] demand_file_mmap FAIL: seed mmap_ro.dat failed\n");
        return;
    }
    close(rfd);

    const char *fault_modes[3] = { "ro_write", "nx_exec", "prot_none" };
    for (int m = 0; m < 3; m++) {
        char cmdline[64];
        const char *pfx = "mmapflt ";
        int k = 0;
        while (pfx[k]) {
            cmdline[k] = pfx[k];
            k++;
        }
        int j = 0;
        while (fault_modes[m][j]) {
            cmdline[k++] = fault_modes[m][j++];
        }
        cmdline[k] = '\0';

        int st = 0;
        long detail = 0;
        int rc = spawn_and_wait("/bin/mmapflt.elf", cmdline, &st, &detail);
        if (rc != 0 || TSK_WIFEXITED(st) || !TSK_WIFSIGNALED(st) ||
            TSK_WTERMSIG(st) != TSK_SIGSEGV) {
            dprintf(1, "[TEST] demand_file_mmap FAIL: %s expected SIGSEGV rc=%d st=0x%x\n",
                    fault_modes[m], rc, (unsigned)st);
            return;
        }
    }

    {
        int st = 0;
        long detail = 0;
        int rc = spawn_and_wait("/bin/mmapflt.elf", "mmapflt exec_ok", &st, &detail);
        if (rc != 0 || !TSK_WIFEXITED(st) || TSK_WEXITSTATUS(st) != 42) {
            dprintf(1, "[TEST] demand_file_mmap FAIL: exec_ok expected exit 42 rc=%d st=0x%x\n",
                    rc, (unsigned)st);
            return;
        }
    }

    (void)sys_unlink(path);
    (void)sys_unlink("/tmp/mmap_ro.dat");
    dprintf(1, "[TEST] demand_file_mmap PASS\n");
}

static void run_kernel_regression_tests(void)
{
    test_spawn_argv();
    test_pmm_reclaim();
    test_directory_continuation();
    test_munmap_safety();
    test_demand_file_mmap();
    test_urandom_entropy();
    test_vfs_tmp_crud();
    test_permission_tools(0);
    test_initrd_rootfs_layout();
    test_tmpfs_isolation();
    test_mount_negative();
    test_recursive_utilities(0);
    test_move_preserves_entries();
    test_ext4_fat32_images();
    test_tsh_pipeline();
    test_ring3_fault_isolation();
    test_yield_no_tick_forge();
    test_nanosleep_blocking();
    test_proc_stat();
}

static int is_vanilla_test(const char *bin_path)
{
    const char * const targets[] = {
        "/bin/TESTIPC.ELF",
        "/bin/TESTCOMP.ELF",
        "/bin/TESTTYPO.ELF",
        "/bin/TSHELL.ELF",
        0
    };

    for (int i = 0; targets[i] != 0; i++) {
        const char *p = bin_path;
        const char *t = targets[i];
        while (*p && *t && *p == *t) {
            p++;
            t++;
        }
        if (*p == '\0' && *t == '\0')
            return 1;
    }
    return 0;
}

static const char * const g_test_binaries[] = {
#ifdef HOSTED_TESTS
    "/bin/HSTC.ELF",
    "/bin/HSTPIE.ELF",
    "/bin/HSTCXX.ELF",
    "/bin/HSTTHR.ELF",
    "/bin/HSTLIB.ELF",
#endif
    "/bin/TCRT0.ELF",
    "/bin/TSYSC.ELF",
    "/bin/TLIBC.ELF",
    "/bin/TMATH.ELF",
    "/bin/TSTDIO.ELF",
    "/bin/TESTIPC.ELF",
    "/bin/TESTCOMP.ELF",
    "/bin/TESTTYPO.ELF",
    "/bin/TSHELL.ELF",
    "/bin/TESTTSH.ELF",
    NULL
};

static void setup_stdio(void)
{
    int fd = open("/dev/tty0", TSK_O_RDWR);
    if (fd < 0)
        fd = open("/dev/tty0", TSK_O_WRONLY);
    if (fd < 0)
        fd = open("/dev/ttyS0", TSK_O_RDWR);
    if (fd < 0)
        fd = open("/dev/console", TSK_O_RDWR);

    if (fd >= 0) {
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2)
            close(fd);
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    setup_stdio();

    dprintf(1, "[testdrv] Starting in-guest test suite runner...\n");

    run_kernel_regression_tests();

    int vanilla_ready = 0;

    for (int i = 0; g_test_binaries[i] != NULL; i++) {
        const char *bin_path = g_test_binaries[i];

        if (!vanilla_ready && is_vanilla_test(bin_path)) {
            char stat_buf[128];
            for (int wait_sock = 0; wait_sock < 500; wait_sock++) {
                if (sys_stat("/tmp/vanilla.sock", stat_buf) == 0)
                    break;
                (void)sys_nanosleep(20);
            }
            vanilla_ready = 1;
        }

        dprintf(1, "[testdrv] Executing %s\n", bin_path);

        int status = 0;
        long detail = 0;
        int rc = spawn_and_wait(bin_path, NULL, &status, &detail);
        if (rc == -1) {
            dprintf(1, "[TEST] %s.spawn FAIL: could not spawn process (rc=%ld)\n",
                    bin_path, detail);
            continue;
        }
        if (rc == -2) {
            dprintf(1, "[TEST] %s.execution FAIL: wait failed for process pid=%ld\n",
                    bin_path, detail);
            continue;
        }
        if (TSK_WIFSIGNALED(status)) {
            dprintf(1, "[TEST] %s.execution FAIL: killed by signal %d\n",
                    bin_path, TSK_WTERMSIG(status));
        } else if (!TSK_WIFEXITED(status) || TSK_WEXITSTATUS(status) != 0) {
            dprintf(1, "[TEST] %s.execution FAIL: unexpected wait status 0x%x\n",
                    bin_path, (unsigned)status);
#ifdef HOSTED_TESTS
        } else if (str_eq_local(bin_path, "/bin/HSTC.ELF") ||
                   str_eq_local(bin_path, "/bin/HSTPIE.ELF") ||
                   str_eq_local(bin_path, "/bin/HSTCXX.ELF") ||
                   str_eq_local(bin_path, "/bin/HSTTHR.ELF")) {
            dprintf(1, "[TEST] %s.execution PASS\n", bin_path);
#endif
        }
    }

    dprintf(1, "[TEST] ALL DONE\n");
    sys_poweroff();

    for (;;) {
        sched_yield();
    }

    return 0;
}
