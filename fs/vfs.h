/*
 * Project Tsukasa — Virtual File System interface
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

#ifndef VFS_H
#define VFS_H

#include <stddef.h>
#include <stdint.h>

/* Shared kernel/user ABI: fb ioctls + screeninfo, KD console mode, mmap prot/flags, poll bits + pollfd. */
#include "../include/vfs_abi.h"

#define VFS_NAME_MAX  64
#define VFS_PATH_MAX  256

#define VFS_SEEK_SET 0
#define VFS_SEEK_CUR 1
#define VFS_SEEK_END 2

/* Open flags. */
#define VFS_O_RDONLY    0x0001
#define VFS_O_WRONLY    0x0002
#define VFS_O_RDWR      (VFS_O_RDONLY | VFS_O_WRONLY)
#define VFS_O_APPEND    0x0004
#define VFS_O_CREAT     0x0008
#define VFS_O_TRUNC     0x0010
#define VFS_O_NONBLOCK  0x0020
#define VFS_O_EXCL      0x0040
#define VFS_O_NOFOLLOW  0x0080
#define VFS_O_DIRECTORY 0x0100
#define VFS_O_CLOEXEC   0x0200
#define VFS_O_PATH      0x200000

#define VFS_F_DUPFD         0
#define VFS_F_GETFL         1
#define VFS_F_SETFL         2
#define VFS_F_GETFD         3
#define VFS_F_SETFD         4
#define VFS_F_DUPFD_CLOEXEC 1030
#define VFS_FD_CLOEXEC      1

/* The poll bits, mmap prot and map flags, fb ioctls plus their screeninfo structs, and the KD console mode... */

/* File type and mode bits for vfs_stat_t. */
#define VFS_TYPE_UNKNOWN 0
#define VFS_TYPE_FILE    1
#define VFS_TYPE_DIR     2
#define VFS_TYPE_PIPE    3
#define VFS_TYPE_CHAR    4
#define VFS_TYPE_BLOCK   5
#define VFS_TYPE_SOCKET  6
#define VFS_TYPE_SYMLINK 7

#define VFS_MODE_READ  0x01
#define VFS_MODE_WRITE 0x02

typedef enum vfs_backend {
    VFS_BACKEND_NONE = 0,
    VFS_BACKEND_INITRD,
    VFS_BACKEND_FAT12,
    VFS_BACKEND_TMPFS,
    VFS_BACKEND_FAT32,
    VFS_BACKEND_FAT32VOL,
    VFS_BACKEND_PROCFS,
    VFS_BACKEND_SYSFS,
    VFS_BACKEND_BOOTFS,
    VFS_BACKEND_TAR,
    VFS_BACKEND_DEVFS,
    VFS_BACKEND_PIPE,
    VFS_BACKEND_UNIXSOCK,
    VFS_BACKEND_EPOLL,
    VFS_BACKEND_EXT4,
    VFS_BACKEND_TIMERFD
} vfs_backend_t;

typedef struct epoll_item {
    int               fd;
    uint32_t          events;
    uint64_t          data;
    struct epoll_item *next;
} epoll_item_t;

typedef struct vfs_stat {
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
} vfs_stat_t;

/* Whole seconds, with omission kept separate from every representable value. */
typedef struct vfs_times {
    int64_t atime, mtime, ctime;
    int omit_atime, omit_mtime, both_now;
    uint32_t uid, gid;
} vfs_times_t;

int vfs_utimens_check(const vfs_times_t *times, uint32_t owner, uint32_t group, uint32_t mode);
int vfs_utimensat(int dirfd, const char *path, int follow_last, vfs_times_t *times);

typedef struct vfs_mount_info {
    char path[VFS_PATH_MAX];
    char fs_name[16];
    int read_only;
} vfs_mount_info_t;

typedef struct vfs_mmap_request {
    void *addr;
    size_t length;
    int prot;
    int flags;
    int fd;
    size_t offset;
} vfs_mmap_request_t;

struct process;
struct vfs_file;
typedef struct vfs_file vfs_file_t;
struct pagecache_page;

void vfs_init(const void *boot_info);
int  vfs_is_root_mounted(void);
void vfs_sync_all(void);
void vfs_shutdown(void);
int  vfs_sync_fd(int fd);

int vfs_open(const char *path);
int vfs_open_flags(const char *path, int flags);
int vfs_open_flags_mode(const char *path, int flags, int mode);
int vfs_openat(long dirfd, const char *path, unsigned long linux_flags, int mode);
int vfs_create(const char *path);
int vfs_mkdir(const char *path, int mode);
int vfs_unlink(const char *path);
int vfs_rmdir(const char *path);
int vfs_rename(const char *old_path, const char *new_path);
int vfs_symlink(const char *target, const char *linkpath);
int vfs_readlinkat(int dirfd, const char *path, char *buf, size_t cap);
int vfs_truncate(const char *path, size_t length);
int vfs_ftruncate(int fd, size_t length);
int vfs_chmod(const char *path, uint32_t mode);
int vfs_fchmod(int fd, uint32_t mode);
int vfs_chown(const char *path, uint32_t uid, uint32_t gid);
int vfs_fchown(int fd, uint32_t uid, uint32_t gid);
int vfs_access(const char *path, int mode);
uint32_t vfs_umask(uint32_t mask);
int vfs_flock(int fd, int operation);
int vfs_mount(const char *source, const char *target, const char *fstype, unsigned long flags);
int vfs_umount2(const char *target, int flags);
long vfs_getdents64(int fd, void *dirp, size_t count);


size_t vfs_read(int fd, void *buf, size_t count);
size_t vfs_write(int fd, const void *buf, size_t count);
int    vfs_fd_has_mode(int fd, int mode);
size_t vfs_seek(int fd, size_t offset, int whence);
size_t vfs_tell(int fd);
size_t vfs_size(int fd);
void vfs_close(int fd);

int vfs_dup(int oldfd);
int vfs_dup2(int oldfd, int newfd);
int vfs_pipe(int pipefd[2]);
int vfs_fcntl(int fd, int cmd, int arg);
int vfs_ioctl(int fd, unsigned long request, void *arg);
void *vfs_mmap(void *addr, size_t length, int prot, int flags, int fd, size_t offset);
int vfs_munmap(void *addr, size_t length);
int vfs_msync(void *addr, size_t length, int flags);
int vfs_poll(vfs_pollfd_t *fds, size_t nfds, int timeout_ms);

vfs_file_t *vfs_file_ref(vfs_file_t *f);
void vfs_file_unref(vfs_file_t *f);
int vfs_file_is_mmap_regular(const vfs_file_t *f);
int vfs_file_is_writable(const vfs_file_t *f);
uint64_t vfs_file_size_bytes(vfs_file_t *f);
uint64_t vfs_file_pc_obj_id(vfs_file_t *f);
struct pagecache_page *vfs_file_get_page(vfs_file_t *f, uint64_t page_index);
int vfs_file_sync_range(vfs_file_t *f, uint64_t start_page, uint64_t end_page, int do_fs_sync);
int vfs_epoll_create1(int flags);
int vfs_epoll_ctl(int epfd, int op, int fd, uint32_t events, uint64_t data);
int vfs_epoll_wait(int epfd, epoll_event_t *events, int maxevents, int timeout_ms);

int vfs_timerfd_create(int clockid, int flags);
int vfs_timerfd_settime(int fd, int flags,
                        const struct tsk_itimerspec *new_val,
                        struct tsk_itimerspec *old_val);
int vfs_timerfd_gettime(int fd, struct tsk_itimerspec *cur_val);
void vfs_timerfd_tick(uint64_t now_ns);

int vfs_fstatat(int dirfd, const char *path, int follow_last, vfs_stat_t *out);
int vfs_stat(const char *path, vfs_stat_t *out);
int vfs_lstat(const char *path, vfs_stat_t *out);
int vfs_fstat(int fd, vfs_stat_t *out);

int vfs_socket_create(void);
int vfs_socket_bind(int fd, const char *path);
int vfs_socket_listen(int fd);
int vfs_socket_connect(int fd, const char *path);
int vfs_socket_accept(int fd);

int vfs_kd_mode(void);

int vfs_getcwd(char *buf, size_t size);
int vfs_chdir(const char *path);

int vfs_list(const char *dir, char names[][VFS_NAME_MAX], int max);
int vfs_get_mounts(vfs_mount_info_t *out, int max);

void vfs_run_guide12_selftests(void);

void vfs_run_guide13_selftests(void);

void vfs_run_guide14_selftests(void);

int vfs_process_inherit(struct process *dst, const struct process *src);
int vfs_process_dup2(struct process *dst,
                     int dst_fd,
                     const struct process *src,
                     int src_fd);
void vfs_process_close_cloexec(struct process *proc);
int  vfs_path_nosuid(const char *path);
void vfs_process_cleanup(struct process *proc);
struct files_struct;
void vfs_files_destroy(struct files_struct *fs);

#endif /* VFS_H */
