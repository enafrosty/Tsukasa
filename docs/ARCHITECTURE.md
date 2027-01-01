# How Tsukasa runs a desktop

Tsukasa is a monolithic x86_64 kernel with a user-space display server. The [root Makefile](../Makefile) builds the kernel, native programs and initial filesystem. The [hosted runtime](../toolchain/README.md) uses a separate image for compatibility testing.

```mermaid
flowchart TD
    A[Limine · BIOS or UEFI] --> K[Kernel]
    K --> V[Mount root filesystem]
    V --> I["/bin/init"]
    I --> S[Service supervisor]
    I --> D[Vanilla display server]
    I --> U[Desktop applications]
    S --> H[Shell and desktop services]
    U <-->|Unix sockets and shared memory| D
    H <-->|Unix sockets and shared memory| D
    D --> F["/dev/fb0"]
    E["/dev/input/events"] --> D
```

## From firmware to PID 1

1. Limine supplies the memory map, higher-half direct map, framebuffer and boot information. [Kernel startup](../arch/x86_64/kernel_main.c) brings up serial output, physical and virtual memory, the heap, descriptor tables and interrupt controllers.
2. [SMP startup](../sys/smp.c) prepares per-CPU state. Secondary CPUs wait for scheduler initialization before starting local timers. The kernel uses ACPI and PCI discovery to locate platform devices.
3. The [VFS](../fs/vfs.c) mounts the selected root. Live boot unpacks an LZ4-compressed USTAR archive into tmpfs. An installed system can select an ext4 partition by device or PARTUUID. A FAT32 EFI system partition carries boot files.
4. Normal startup launches [/bin/init](../user/apps/init.c). The supervisor reads the [services configuration](../vanilla/supervisor/services.conf). Network initialization proceeds in a background task. Guest tests select a separate test driver through QEMU firmware configuration.

## Processes, threads and clocks

[Process management](../proc/process.c) supports native spawn, copy-on-write fork, execve and clone threads. The [ELF64 loader](../loader/elf64.c) handles regular executables, PIE, interpreter paths and initial argument and environment data. Loading an interpreter requires the corresponding files in the guest.

Each CPU has priority queues and can take eligible work from another CPU. A shared scheduler lock protects state transitions. A switch changes the current task before the interrupt return path finishes releasing the old stack. Child reaping checks that the old task has left the CPU. Signals, SIGCHLD, wait queues, blocking pipes and futexes coordinate processes and threads.

The kernel uses local APIC timers for scheduling and supports HPET and TSC timekeeping. Voluntary yield uses a separate interrupt vector. Applications can wait for timer descriptors through polling. PTYs, termios and process groups support terminal job control.

## Memory and isolation

- The [physical allocator](../mm/pmm.c) splits and coalesces blocks of 4 KiB frames in memory zones. TLSF and slab caches serve kernel allocations.
- The [virtual memory manager](../mm/vmm_x64.c) manages four-level page tables, shared higher-half kernel mappings, page permissions and validation of user ranges. User mappings include anonymous memory, file-backed pages, shared memory and copy-on-write pages.
- The loader reserves up to 8 MiB for a user stack ending at `0x00007fffffff0000`. It initially maps four pages. The higher-half direct map offset comes from the bootloader.
- The [syscall table](../syscall/syscall_table.c) mixes Linux-compatible operations with native interfaces. Check each structure layout and flag set before porting software. See [security boundaries](../SECURITY.md).

## Files and devices

File descriptors refer to open files. A live directory descriptor can anchor `openat`, `newfstatat` and `readlinkat` across a rename. The [page cache](../mm/pagecache.c) supports file-backed I/O. The tree includes tmpfs, ext4 via lwext4, FAT32, device and process filesystems.

`open` and `openat` accept `O_PATH` for metadata and directory traversal without opening a device or granting data access. Only `O_DIRECTORY`, `O_NOFOLLOW` and `O_CLOEXEC` modify a path-only open. Search permission is required on traversed directories. Use `fstat` or `newfstatat` with `AT_EMPTY_PATH` for metadata. With `O_NOFOLLOW`, a final symlink is itself the object and `readlinkat(fd, "", ...)` reads its target. The external mlibc build currently requires the raw `readlinkat` syscall.

Duplicates share the object and its immutable link target. tmpfs pins the inode. Other filesystems refresh metadata through the tracked name while mount, inode and type match. A detached name retains opening metadata, so later changes through other handles may be invisible. FAT32 aliases, synthetic inode numbers and mount replacement limit identity tracking. The VFS retains its 256-byte path buffer and 31-component depth limit. Native `open` and `fcntl` use Tsukasa constants. Syscall 257 takes Linux flags, which native libc translates. Linux and Tsukasa `fcntl` command numbers differ for status and descriptor flags. Hosted callers cannot assume Linux `fcntl` semantics. No new descriptor-relative operations are provided beyond the existing syscall set.

ATA, AHCI, VirtIO block and NVMe expose disks through the block layer. [Storage tests](AUTOMATED_TESTING.md) distinguish controller discovery from writes, installation, reboot persistence and host filesystem checks.

## A Vanilla frame

An application uses [libvanilla](../vanilla/libvanilla/) to communicate over `/tmp/vanilla.sock` and share surfaces with the [server](../vanilla/server/). The window manager processes input, focus and geometry. Configure acknowledgements coordinate surface changes. The compositor tracks damaged regions and uses the SSE2 blitter to update the framebuffer. PAT write combining accelerates framebuffer access on supported configurations.

The shell draws the panel, dock and launcher. Registry, clipboard and notification services run as separate processes. The SDL2 host emulator exercises rendering outside the OS. Guest testing also exercises device access, shared memory and IPC.

## Networking

The [network stack](../net/) integrates lwIP with drivers including E1000 and VirtIO-net. IP tools use the native network-call interface. The standard socket entry point currently accepts Unix-domain sockets. Programs expecting standard Internet sockets need additional porting work.
