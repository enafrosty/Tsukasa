# Project Tsukasa roadmap

**Current focus · UNIX application compatibility.** The live desktop and persistent installation path work in QEMU. The next goal is to run more of the tools in the normal image against a shared C library. Multicore reliability remains under observation.

This roadmap describes development on main. A tagged ISO contains the source at its tag. See the [changelog](CHANGELOG.md) for the differences and [GitHub Actions](https://github.com/enafrosty/Tsukasa/actions/workflows/build.yml) for current build results.

## What works today

| Area | Available on main | How to check |
|---|---|---|
| Boot and storage | Limine BIOS and UEFI boot, a compressed live image, GPT installation with an ext4 root and FAT32 system partition, ATA, AHCI, VirtIO block and NVMe | [Boot and disk guide](BOOT_QEMU.md) |
| Kernel | Per-CPU scheduling, copy-on-write fork, file-backed mappings, execve, signals, clone threads, futexes, high-resolution clocks and timer descriptors | [Architecture](docs/ARCHITECTURE.md) and [guest tests](docs/AUTOMATED_TESTING.md) |
| Terminal and tools | PTYs, termios, job control, the tsh shell, pipelines, file permissions, symbolic links and directory listings beyond a single batch | [Core utilities](tsukasa-coreutils/src/) |
| Desktop | Vanilla compositor, shell, clipboard, notifications, terminal, file manager, editor, settings, calculator and task manager | [Desktop tests](docs/AUTOMATED_TESTING.md) |
| Hosted programs | A separate QEMU image exercises C, C++ exceptions, shared libraries, PIE, dynamic loading and pthreads using an external mlibc sysroot | [Toolchain and runtime guide](toolchain/README.md) |

## Work in progress

### Reliability

Keep testing under CPU contention. An intermittent guest stall has occurred during a hosted workload. Repeated runs have completed without reproducing it. Preserve the failing image, serial log, CPU configuration and debugger state if it recurs. A later passing run alone cannot explain a stall.

Continue checking shutdown, filesystem integrity, service recovery and desktop behavior under load. Virtual hardware results apply to the configurations tested. Physical hardware coverage remains limited.

### UNIX compatibility

- Extend the directory identity support used by `openat` to metadata and link lookups. On main, `newfstatat` and `readlinkat` still have limits for nonempty paths relative to an open directory.
- Finish file timestamp operations and validate shell scripts, job control and core utilities on tmpfs and ext4.
- Build and relocate a reproducible compiler and runtime package. Keep the placeholder bootstrap sysroot out of guest images.
- Move utilities and then desktop applications to dynamic linking as their dependencies become available. Test the installed image as well as the separate hosted image.

**Completion test** — Build a C and C++ application and a shared library outside the source tree, install them on a fresh system and run them from the shell after reboot.

## Next capabilities

| Priority | Goal | Evidence of completion |
|---|---|---|
| Internet connectivity | Standard IPv4 and IPv6 sockets, blocking and nonblocking I/O, DNS, TLS and network settings | Run concurrent TCP and UDP clients, download a file over HTTPS and reject an untrusted certificate |
| Accounts and system services | Login sessions, user and group management, permissions, service recovery and stronger kernel isolation | Verify separate users cannot read each other’s private files and failed services can restart |
| Vanilla and applications | Consistent themes and scaling, keyboard navigation, richer widgets, application discovery, file dialogs and improved default apps | Complete a file editing workflow across apps using keyboard, clipboard and drag and drop |
| Hardware and audio | xHCI, USB input and mass storage, audio drivers and mixing, VirtIO GPU and display modes | Test installation, playback and input on documented devices |
| Software distribution | Signed package indexes, dependency handling, updates, rollback and a graphical software center | Install, launch, update and remove a package without rebuilding the ISO |
| Graphics and ports | SDL applications, software 3D, optional acceleration and a broader set of developer and desktop tools | Run representative workloads with a software fallback and publish measured results |
| Release qualification | Reproducible images, checksums, recovery instructions and compatibility notes | Verify a fresh install, update and recovery against the same release candidate |

These are development goals. Timing depends on the interfaces and hardware each feature needs. See [Contributing](CONTRIBUTING.md) for the review and verification process.
