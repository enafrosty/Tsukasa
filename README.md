<div align="center">
![logo](https://i.imgur.com/wLbsOuT.png)
  
# Project Tsukasa

**An experimental x86_64 operating system with its own graphical desktop**

[![Build and test main](https://github.com/enafrosty/Tsukasa/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/enafrosty/Tsukasa/actions/workflows/build.yml)
[![License GPLv3](https://img.shields.io/badge/license-GPLv3-355477)](LICENSE)

[Download a build](https://github.com/enafrosty/Tsukasa/releases) · [Boot in QEMU](BOOT_QEMU.md) · [Roadmap](ROADMAP.md) · [Wiki](https://github.com/enafrosty/Tsukasa/wiki) · [Website](https://tsukasa.heyfrosty.space)

</div>

![Vanilla desktop running in QEMU with a top panel, application windows and dock](docs/vanilla-desktop.png)

Tsukasa boots through Limine into a kernel written in C and NASM. Its desktop, **Vanilla**, runs in user space. Open a terminal, explore the live filesystem in File Manager and watch processes in Task Manager. The same repository builds the kernel, C library, shell, applications and bootable ISO.

**Development focus · UNIX application compatibility.** The default image uses Tsukasa’s own libc. A separate test image runs dynamically linked C and C++ programs against mlibc. Current work includes directory-relative file operations, shell behavior and moving more utilities onto the hosted runtime. See [what works and what remains](ROADMAP.md).

## Try the desktop

Download an ISO from [Releases](https://github.com/enafrosty/Tsukasa/releases) or build one below. In a Linux terminal with QEMU installed, run this from the directory containing `tsukasa.iso`.

```sh
timeout 30m qemu-system-x86_64 -cdrom tsukasa.iso \
  -m 512 -smp 2 -vga std -serial stdio -no-reboot
```

This boots a live session with no writable disk attached. Changes in the RAM filesystem disappear on shutdown. The timeout closes QEMU after 30 minutes. Use a disposable virtual disk for [installation and persistence tests](BOOT_QEMU.md). The installer repartitions its target.

In Vanilla’s terminal, try `uname -a`, `ls -l /bin` and `ps`. The [changelog](CHANGELOG.md) distinguishes recent work on main from the published images.

## Build from source

```sh
git clone https://github.com/enafrosty/Tsukasa.git
cd Tsukasa
# Choose one setup script for your host.
./setup_wsl.sh           # Debian, Ubuntu or WSL2
# ./setup_fedora.sh      # Fedora
make -j4 iso-x86_64
```

The setup scripts install host packages with administrator privileges. The first ISO build fetches Limine. The default LLVM build produces `tsukasa.iso` and `tsukasa_x64.elf`. For GCC, use `make -j4 TOOLCHAIN=gcc iso-x86_64`.

| Goal | Command |
|---|---|
| Boot headlessly and verify serial milestones | `bash scripts/ci/boot-test.sh tsukasa.iso boot.log` |
| Run host and guest regression suites | `make check` |
| Prototype the desktop with SDL2 | `make -C vanilla host-run` |
| Exercise desktop interactions in QEMU | `make visual-test` |
| Test an external runtime | [Build a hosted toolchain](toolchain/README.md) and run `make hosted-check HOSTED_PREFIX=/path/to/x86_64-tsukasa` |

Use a fresh checkout for testing. Some harnesses create or overwrite scratch disks. See [automated testing](docs/AUTOMATED_TESTING.md) for dependencies, logs and additional scenarios.

## Explore the system

| Area | What you can inspect |
|---|---|
| [Processes](proc/) and [memory](mm/) | Per-CPU scheduling, copy-on-write fork, demand paging, futexes and shared memory |
| [Program loading](loader/) and [system calls](syscall/) | ELF64, PIE, interpreter loading, signals, file descriptors and PTYs |
| [Storage](fs/) and [drivers](drv/) | LZ4 initramfs, tmpfs, ext4 and FAT32 with ATA, AHCI, VirtIO block and NVMe drivers |
| [Vanilla](vanilla/) | A shared-memory compositor, window manager, desktop services, widgets and applications |
| [Userland](tsukasa-coreutils/) | The tsh shell, file and process utilities, [native libc](tsukasa-libc/) and [ports](tsukasa-ports/) |
| [Networking](net/) | lwIP, network tools and a project-specific IP interface. Standard socket creation currently supports Unix-domain sockets. |

## Work on Tsukasa

Start with the [architecture guide](docs/ARCHITECTURE.md) and [contribution instructions](CONTRIBUTING.md). Report reproducible bugs through [GitHub Issues](https://github.com/enafrosty/Tsukasa/issues). Use the [private reporting instructions](SECURITY.md) for security issues.

Tsukasa is experimental. Test in a VM before considering physical hardware. See [GPLv3](LICENSE) and [third-party sources](docs/THIRD_PARTY.md).
