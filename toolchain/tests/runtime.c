/*
 * Project Tsukasa - Hosted libc and threading guest tests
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


#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static int ready;

static void *worker(void *token)
{
    if (pthread_mutex_lock(&mutex))
        return NULL;
    ready = 1;
    pthread_cond_signal(&cond);
    pthread_mutex_unlock(&mutex);
    errno = ENOENT;
    return token;
}

static int check_threads(void)
{
    pthread_t thread;
    int token;
    void *result = NULL;

    if (pthread_mutex_lock(&mutex))
        return 0;
    if (pthread_create(&thread, NULL, worker, &token)) {
        pthread_mutex_unlock(&mutex);
        return 0;
    }
    errno = EDOM;
    while (!ready) {
        if (pthread_cond_wait(&cond, &mutex)) {
            pthread_mutex_unlock(&mutex);
            return 0;
        }
    }
    pthread_mutex_unlock(&mutex);
    return pthread_join(thread, &result) == 0 && result == &token && errno == EDOM;
}

static int check_library(void)
{
    void *lib = dlopen("libfoo.so", RTLD_NOW);
    if (!lib)
        return 0;
    int (*add)(int, int) = dlsym(lib, "foo_add");
    int ok = add && add(40, 2) == 42;
    return dlclose(lib) == 0 && ok;
}

static int check_directory(void)
{
    DIR *dir = opendir("/bin");
    if (!dir)
        return 0;
    int ok = readdir(dir) != NULL;
    return closedir(dir) == 0 && ok;
}

static int check_openat(void)
{
    int dir = open("/bin", O_RDONLY | O_DIRECTORY);
    if (dir < 0)
        return 0;
    int fd = openat(dir, "TSH.ELF", O_RDONLY);
    char magic[4];
    int ok = fd >= 0 && read(fd, magic, sizeof(magic)) == sizeof(magic) &&
             memcmp(magic, "\177ELF", sizeof(magic)) == 0;
    if (fd >= 0)
        close(fd);
    fd = openat(dir, "missing-openat", O_RDONLY);
    ok = ok && fd == -1 && errno == ENOENT;
    if (fd >= 0)
        close(fd);
    return close(dir) == 0 && ok;
}

static int check_fstatat(void)
{
    int dir = open("/bin", O_RDONLY | O_DIRECTORY);
    if (dir < 0)
        return 0;

    struct stat target, link, st;
    int ok = stat("/bin/tsh", &target) == 0 && S_ISREG(target.st_mode) &&
             fstatat(dir, "TSH.ELF", &st, 0) == 0 &&
             st.st_ino == target.st_ino && st.st_mode == target.st_mode &&
             st.st_size == target.st_size &&
             lstat("/bin/TSH.ELF", &link) == 0 && S_ISLNK(link.st_mode) &&
             fstatat(dir, "TSH.ELF", &st, AT_SYMLINK_NOFOLLOW) == 0 &&
             st.st_ino == link.st_ino && st.st_mode == link.st_mode &&
             st.st_size == link.st_size &&
             fstatat(dir, "", &st, AT_EMPTY_PATH) == 0 && S_ISDIR(st.st_mode) &&
             fstatat(dir, "missing-stat", &st, 0) == -1 && errno == ENOENT;
    return close(dir) == 0 && ok;
}

/* mlibc 6.3.1's Linux backend implements readlink via SYS_readlinkat but
 * lacks the separate readlinkat sysdep. Exercise its syscall and errno ABI. */
static ssize_t hosted_readlinkat(int dir, const char *path, char *buf, size_t size)
{
    return syscall(SYS_readlinkat, dir, path, buf, size);
}

static int check_readlinkat(void)
{
    int dir = open("/bin", O_RDONLY | O_DIRECTORY);
    if (dir < 0)
        return 0;

    char buf[8];
    memset(buf, '!', sizeof(buf));
    int ok = hosted_readlinkat(dir, "TSH.ELF", buf, 2) == 2 &&
             memcmp(buf, "ts!!!!!!", sizeof(buf)) == 0 &&
             hosted_readlinkat(dir, "../bin/TSH.ELF", buf, 3) == 3 &&
             memcmp(buf, "tsh!!!!!", sizeof(buf)) == 0 &&
             hosted_readlinkat(dir, "tsh", buf, sizeof(buf)) == -1 && errno == EINVAL &&
             hosted_readlinkat(dir, "missing-link", buf, sizeof(buf)) == -1 && errno == ENOENT &&
             hosted_readlinkat(dir, "", buf, sizeof(buf)) == -1 && errno == ENOENT;
    if (close(dir) != 0)
        return 0;
    memset(buf, '!', sizeof(buf));
    return ok && hosted_readlinkat(dir, "TSH.ELF", buf, sizeof(buf)) == -1 && errno == EBADF &&
           hosted_readlinkat(dir, "/bin/TSH.ELF", buf, sizeof(buf)) == 3 &&
           memcmp(buf, "tsh!!!!!", sizeof(buf)) == 0;
}

static int check_o_path(void)
{
    int dir = open("/bin", O_PATH | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0)
        return 0;

    int file = openat(dir, "TSH.ELF", O_PATH | O_RDWR);
    int link = openat(dir, "TSH.ELF", O_PATH | O_NOFOLLOW);
    int copy = link >= 0 ? dup(link) : -1;
    int ok = close(dir) == 0;
    if (link >= 0 && close(link) != 0)
        ok = 0;

    struct stat expected, actual;
    char buf[4];
    memset(buf, '!', sizeof(buf));
    ok = ok && file >= 0 && copy >= 0 &&
         stat("/bin/tsh", &expected) == 0 &&
         fstat(file, &actual) == 0 && S_ISREG(actual.st_mode) &&
         actual.st_dev == expected.st_dev && actual.st_ino == expected.st_ino &&
         read(file, buf, 1) == -1 && errno == EBADF &&
         write(file, buf, 1) == -1 && errno == EBADF &&
         fstatat(file, "child", &actual, 0) == -1 && errno == ENOTDIR &&
         lstat("/bin/TSH.ELF", &expected) == 0 &&
         fstatat(copy, "", &actual, AT_EMPTY_PATH) == 0 && S_ISLNK(actual.st_mode) &&
         actual.st_dev == expected.st_dev && actual.st_ino == expected.st_ino &&
         hosted_readlinkat(copy, "", buf, sizeof(buf)) == 3 &&
         memcmp(buf, "tsh!", sizeof(buf)) == 0;
    if (file >= 0 && close(file) != 0)
        ok = 0;
    if (copy >= 0 && close(copy) != 0)
        ok = 0;
    return ok && hosted_readlinkat(copy, "", buf, sizeof(buf)) == -1 && errno == EBADF;
}

/* Use the available non-at syscalls for fixture setup and cleanup. The
 * timestamp calls go through mlibc's public POSIX interfaces. */
static int check_utimensat(void)
{
    const char *base = "/tmp/host-time";
    const char *moved = "/tmp/host-moved";
    const struct timespec times[2] = {{-17, 999999999}, {5000000000LL, 123}};
    const struct timespec link_times[2] = {{21, 0}, {22, 0}};
    const struct timespec invalid[2] = {{42, 0}, {43, 1000000000}};
    struct timespec before, after;
    struct stat st;
    if (syscall(SYS_mkdir, base, 0700) != 0)
        return 0;
    int dir = open(base, O_PATH | O_DIRECTORY);
    int fd = openat(dir, "file", O_CREAT | O_EXCL | O_RDONLY, 0400);
    int ok = dir >= 0 && fd >= 0 &&
             syscall(SYS_rename, base, moved) == 0 &&
             syscall(SYS_symlink, "file", "/tmp/host-moved/link") == 0 &&
             utimensat(dir, "link", times, 0) == 0 &&
             utimensat(dir, "link", link_times, AT_SYMLINK_NOFOLLOW) == 0 &&
             fstatat(dir, "link", &st, AT_SYMLINK_NOFOLLOW) == 0 &&
             S_ISLNK(st.st_mode) && st.st_atim.tv_sec == 21 && st.st_mtim.tv_sec == 22 &&
             utimensat(dir, "file", invalid, 0) == -1 && errno == EINVAL &&
             utimensat(dir, "file", times, 0x40000000) == -1 && errno == EINVAL &&
             utimensat(dir, "file", (const struct timespec *)-1, 0) == -1 && errno == EFAULT &&
             utimensat(dir, (const char *)-1, times, 0) == -1 && errno == EFAULT &&
             fstat(fd, &st) == 0 && st.st_atim.tv_sec == -17 && st.st_atim.tv_nsec == 0 &&
             st.st_mtim.tv_sec == 5000000000LL && st.st_mtim.tv_nsec == 0 &&
             clock_gettime(CLOCK_REALTIME, &before) == 0 &&
             utimensat(AT_FDCWD, "/tmp/host-moved/file", NULL, 0) == 0 &&
             clock_gettime(CLOCK_REALTIME, &after) == 0 &&
             fstat(fd, &st) == 0 && st.st_atim.tv_sec == st.st_mtim.tv_sec &&
             st.st_mtim.tv_sec >= before.tv_sec && st.st_mtim.tv_sec <= after.tv_sec;
    if (fd >= 0 && close(fd) != 0)
        ok = 0;
    if (dir >= 0 && close(dir) != 0)
        ok = 0;
    return syscall(SYS_unlink, "/tmp/host-moved/link") == 0 &&
           syscall(SYS_unlink, "/tmp/host-moved/file") == 0 &&
           syscall(SYS_rmdir, moved) == 0 && ok;
}

static int check_futimens(void)
{
    const char *file = "/tmp/host-futimens";
    const struct timespec times[2] = {{71, 0}, {72, 0}};
    const struct timespec mixed[2] = {{-1, UTIME_OMIT}, {-2, UTIME_NOW}};
    struct timespec before, after;
    struct stat st;
    int fd = open(file, O_CREAT | O_EXCL | O_RDONLY, 0400);
    if (fd < 0)
        return 0;
    int path = open(file, O_PATH);
    int copy = dup(fd);
    int ok = close(fd) == 0 && copy >= 0 && path >= 0 &&
             syscall(SYS_fchown, copy, 42, 43) == 0 &&
             futimens(path, times) == -1 && errno == EBADF &&
             utimensat(path, "", times, AT_EMPTY_PATH) == 0 &&
             fstat(copy, &st) == 0 && st.st_atim.tv_sec == 71 && st.st_mtim.tv_sec == 72 &&
             st.st_uid == 42 && st.st_gid == 43 && (st.st_mode & 0777) == 0400 &&
             syscall(SYS_unlink, file) == 0 &&
             clock_gettime(CLOCK_REALTIME, &before) == 0 &&
             futimens(copy, mixed) == 0 && clock_gettime(CLOCK_REALTIME, &after) == 0 &&
             fstat(copy, &st) == 0 && st.st_atim.tv_sec == 71 &&
             st.st_mtim.tv_sec >= before.tv_sec && st.st_mtim.tv_sec <= after.tv_sec;
    if (path >= 0 && close(path) != 0)
        ok = 0;
    if (copy >= 0 && close(copy) != 0)
        ok = 0;
    return ok && futimens(copy, times) == -1 && errno == EBADF;
}

static int check_path(void)
{
    char *path = realpath("/bin/../bin", NULL);
    int ok = path && strcmp(path, "/bin") == 0;
    free(path);
    return ok;
}

static int failures;

static void check(const char *name, int ok)
{
    if (!ok)
        failures++;
    dprintf(1, "[TEST] hosted.%s %s\n", name, ok ? "PASS" : "FAIL");
}

int main(void)
{
    char buf[32];
    struct termios tty;
    check("decimal", snprintf(buf, sizeof(buf), "%.2f", 1.25) == 4 &&
                     strcmp(buf, "1.25") == 0);
    check("environment", setenv("TSK_TEST", "active", 1) == 0 &&
                         getenv("TSK_TEST") && strcmp(getenv("TSK_TEST"), "active") == 0);
    check("dlopen", check_library());
    check("directory", check_directory());
    check("openat", check_openat());
    check("fstatat", check_fstatat());
    check("realpath", check_path());
    memset(buf, '!', sizeof(buf));
    check("readlink", readlink("/bin/TSH.ELF", buf, sizeof(buf)) == 3 &&
                      memcmp(buf, "tsh!", 4) == 0);
    check("readlinkat", check_readlinkat());
    check("o_path", check_o_path());
    check("utimensat", check_utimensat());
    check("futimens", check_futimens());
    check("termios", tcgetattr(0, &tty) == 0 && tcsetattr(0, TCSANOW, &tty) == 0);
    check("pthread_tls", check_threads());
    return failures != 0;
}
