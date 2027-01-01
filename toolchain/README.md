# Tsukasa cross-compiler and hosted runtime

This package compiles and links x86_64 ELF objects for ABI development. Its
default sysroot contains placeholder libc and libm functions. They can return
dummy results even for successful calls. It includes no dynamic loader.
**Do not install this sysroot into a guest or use it for application builds.**

The drivers invoke host Clang and LLD with the x86_64 Linux musl ABI.
The public driver name and `-dumpmachine` use `x86_64-tsukasa`. Clang's
internal target triple remains `x86_64-unknown-linux-musl`. The drivers define
`__TSUKASA__` and `__unix__`, remove Linux macros and request `/usr/lib/ld.so`
for dynamically linked executables. CMake uses Linux platform conventions
for ELF linking. The Meson cross file template uses the Tsukasa system name.
Replace `@TC_ROOT@` with the absolute extracted prefix before using it.

## Build on Linux

Install Bash, Clang and LLVM utilities, LLD, Ninja, CMake, Python 3, GNU tar
and xz. Testing used Clang 22 and CMake 3.31. Use an LLVM source checkout
at `llvmorg-19.1.7` containing cmake, llvm/cmake, compiler-rt, runtimes,
libunwind, libcxxabi and libcxx. The script performs no downloads.

```sh
bash toolchain/build_toolchain.sh --llvm-src /path/to/llvm-project \
    --output /tmp/tsukasa-bootstrap.tar.xz --verify
dest=$(mktemp -d)
tar -C "$dest" -xf /tmp/tsukasa-bootstrap.tar.xz
bash toolchain/tests/verify_toolchain.sh "$dest/x86_64-tsukasa"
```

Use an empty directory for `--prefix`. The default build uses four Ninja
jobs. Set `JOBS` to adjust it. A supplied `--work-dir` is retained.
Use `--sysroot` to seed a fresh prefix with a separate target sysroot,
including headers, startup objects and libraries, in place of the stubs.
That path requires independent runtime verification.

## Guest runtime checks

Use a compiler prefix containing real mlibc, its dynamic loader and the
LLVM shared runtimes. The default bootstrap cannot run these tests. The
guest kernel needs Linux-compatible openat and newfstatat.

```sh
make hosted-check HOSTED_PREFIX=/path/to/x86_64-tsukasa
```

This builds a separate image in `build/hosted` and runs the regression
suite plus dynamically linked C, C++ exception and thread and shared-library probes.
The libc program checks directory-relative openat, symbolic link contents, environment variables, decimal formatting,
dlopen, directory enumeration, realpath, terminal settings and pthread
synchronization with thread-local errno. Inspect `build/hosted/guest.log`
for individual results. The test requires QEMU and qemu-img.

## What the compiler-only verification covers

The `--verify` and `verify_toolchain.sh` checks trace C11 and C++17 headers, link C17 and C++20 programs,
inspect PIE and shared library metadata, and exercise archive and strip
tools. The C++ probe uses containers and exceptions. These compiler-only tests do not
execute the binaries, validate TLS at runtime or establish libc conformance.

## Testing an external mlibc sysroot

For ABI testing, use an unpacked mlibc 6.3.1 source tree with its pinned
frigg, freestnd-c-hdrs and freestnd-cxx-hdrs subprojects already populated.
Install Meson and supply exported x86_64 Linux UAPI headers containing
`asm`, `asm-generic` and `linux`. Choose new output directories outside the
source tree and leave enough temporary space for the source and build.

```sh
bash toolchain/build_mlibc.sh /path/to/mlibc /path/to/uapi "$PWD/mlibc-root"
bash toolchain/build_toolchain.sh --llvm-src /path/to/llvm-project \
    --sysroot "$PWD/mlibc-root" --output /tmp/tsukasa-mlibc.tar.xz --verify
```

This uses upstream mlibc's Linux syscall backend. Only programs that use
compatible kernel interfaces can run on Tsukasa. In particular, the loader
needs Linux-style openat. The builder copies the source to temporary storage
and disables Meson downloads. It installs the interpreter at `/usr/lib/ld.so`
with a relative symlink at `/lib/ld.so`. libc++ localization is unavailable
with this configuration because mlibc 6.3 lacks the required message catalogs.
Keep this sysroot separate from the default OS image.

To run the guest tests with the archive built above, extract it into a fresh directory.

```sh
runtime=$(mktemp -d)
tar -C "$runtime" -xf /tmp/tsukasa-mlibc.tar.xz
make hosted-check HOSTED_PREFIX="$runtime/x86_64-tsukasa"
```

The default ISO still uses tsukasa-libc. The hosted tests exercise a subset of the Linux ABI. `openat`, `newfstatat` and `readlinkat` resolve relative names from live directory descriptors on tmpfs and ext4.

The mlibc 6.3.1 Linux backend implements `readlink` using `SYS_readlinkat` with `AT_FDCWD`. Its separate `readlinkat` wrapper returns `ENOSYS`, so the hosted test uses `syscall(SYS_readlinkat, dirfd, path, buf, size)`. An empty path returns `EBADF` for an invalid descriptor and `ENOENT` for ordinary files, directories and `AT_FDCWD`. Reading a symlink descriptor this way requires `O_PATH | O_NOFOLLOW`. Tsukasa does not support `O_PATH` yet.
