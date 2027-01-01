# Booting Tsukasa with QEMU

Tsukasa boots on `x86_64` hardware and emulators via the Limine v8 bootloader (supporting both Legacy BIOS and UEFI).

## Prerequisites

For a manual boot, install `qemu-system-x86_64` and `qemu-img` (`qemu-utils` on Debian/Ubuntu).
Building the ISO also requires the project toolchain: `make`, Clang/LLD (or GCC/binutils), NASM,
LZ4 or the bundled packer, `xorriso`, `mtools`, `dosfstools`, and Git for the first Limine fetch.
`make check` additionally needs a host C compiler and Python 3; the QMP visual, storage, and
installer scripts need Python 3. Optional filesystem checks use `e2fsck` and `fsck.fat`.

### Linux / Fedora
```bash
sudo dnf install -y qemu-system-x86 qemu-img
```
Or run `./setup_fedora.sh` to install the full build, emulation, and filesystem check toolchain.

### Linux / Debian / Ubuntu / WSL2
```bash
sudo apt-get install -y qemu-system-x86 qemu-utils
```
Or run `./setup_wsl.sh`.

### Windows
- **Chocolatey:** `choco install qemu`
- **Scoop:** `scoop install qemu`
- **Installer:** https://www.qemu.org/download/#windows

Optional for UEFI testing: install OVMF firmware (`edk2-ovmf` on Fedora, `ovmf` on Debian/Ubuntu).

---

## Quick Launch

From the directory containing `tsukasa.iso`, start a live desktop with no writable disk attached.

```sh
timeout 30m qemu-system-x86_64 -cdrom tsukasa.iso -m 512 -smp 2 -vga std -no-reboot -serial stdio
```

The Linux examples use GNU timeout. The VM stops when its time limit expires. For a guided installation test, use the [disposable installer harness](docs/AUTOMATED_TESTING.md). The installer erases its target. Never supply a physical disk or a valuable image.

## Storage Controller Configurations

Use a new scratch directory containing only the ISO. Create this blank image once. Remove `-display none` for a graphical session and allow enough time for installation.

```bash
test ! -e disk.img && qemu-img create -f raw disk.img 256M
```

### 1. Default PC / IDE + E1000 Network
```bash
timeout --foreground 120 qemu-system-x86_64 \
    -cdrom tsukasa.iso -hda disk.img -boot d \
    -m 256 -smp 2 -vga std -serial stdio \
    -display none -no-reboot \
    -netdev user,id=u1 -device e1000,netdev=u1
```

### 2. Q35 + AHCI SATA (`/dev/sda`)
```bash
timeout --foreground 120 qemu-system-x86_64 \
    -machine q35 -cdrom tsukasa.iso -boot d \
    -drive if=none,id=d0,file=disk.img,format=raw \
    -device ahci,id=ahci -device ide-hd,drive=d0,bus=ahci.0 \
    -m 256 -smp 2 -vga std -serial stdio -display none -no-reboot \
    -netdev user,id=u1 -device e1000,netdev=u1
```

### 3. Q35 + VirtIO-blk (`/dev/vda`)
```bash
timeout --foreground 120 qemu-system-x86_64 \
    -machine q35 -cdrom tsukasa.iso -boot d \
    -drive if=none,id=d0,file=disk.img,format=raw \
    -device virtio-blk-pci,drive=d0 \
    -m 256 -smp 2 -vga std -serial stdio -display none -no-reboot
```

### 4. Q35 + NVMe (`/dev/nvme0n1`)
```bash
timeout --foreground 120 qemu-system-x86_64 \
    -machine q35 -cdrom tsukasa.iso -boot d \
    -drive if=none,id=d0,file=disk.img,format=raw \
    -device nvme,serial=DEADCAFE,drive=d0 \
    -m 256 -smp 2 -vga std -serial stdio -display none -no-reboot
```

---

## Booting Directly from an Installed Disk (No ISO)

After installing to a disposable AHCI image and shutting down the guest, reuse the same disk without the ISO. Do not recreate the disk.

### Legacy BIOS (SeaBIOS)
```bash
timeout --foreground 120 qemu-system-x86_64 \
    -machine q35 -boot c \
    -drive if=none,id=d0,file=disk.img,format=raw \
    -device ahci,id=ahci -device ide-hd,drive=d0,bus=ahci.0 \
    -m 256 -smp 2 -vga std -serial stdio -display none -no-reboot
```

### UEFI (OVMF)
Copy `OVMF_VARS.fd` to a writable scratch copy first:
```bash
cp /usr/share/edk2/ovmf/OVMF_VARS.fd ./OVMF_VARS.fd
timeout --foreground 120 qemu-system-x86_64 \
    -machine q35 \
    -drive if=pflash,format=raw,readonly=on,file=/usr/share/edk2/ovmf/OVMF_CODE.fd \
    -drive if=pflash,format=raw,file=./OVMF_VARS.fd \
    -drive if=none,id=d0,file=disk.img,format=raw \
    -device ahci,id=ahci -device ide-hd,drive=d0,bus=ahci.0 \
    -m 256 -smp 2 -vga std -serial stdio -display none -no-reboot
```

*(On Debian/Ubuntu, OVMF files typically live under `/usr/share/OVMF/`.)*

---

## Parameter Reference

| Flag | Purpose |
| :--- | :--- |
| `-cdrom tsukasa.iso` | Attaches the hybrid BIOS/UEFI Limine ISO containing `tsukasa_x64.elf` and `initrd.tar.lz4` |
| `-boot d` / `-boot c` | Forces CD-ROM boot (`d`) when an MBR/GPT disk is also attached, or hard-disk boot (`c`) |
| `-m 256` | Allocates 256 MiB RAM |
| `-smp 2` | Exposes 2 CPU cores for LAPIC/IOAPIC/SMP verification |
| `-vga std` | Configures Bochs/VESA 32bpp linear framebuffer (`1280x800x32` default; required by Vanilla) |
| `-serial stdio` | Streams COM1 kernel and daemon diagnostics to your terminal |
| `-no-reboot` | Exits cleanly instead of looping on CPU reset if a fault occurs |

---

## Wayland / Hyprland & Small Screen Tips

Tsukasa currently uses a relative PS/2 mouse at `1280x800x32`. On Wayland compositors (such as Hyprland with Quickshell panels) or laptops with small screens or fractional scaling, QEMU's default GTK backend can clip the viewport or mis-scale relative pointer grabs.

1. **Use the SDL display backend** (recommended on Wayland/Hyprland):
   ```bash
   SDL_VIDEODRIVER=wayland timeout 30m qemu-system-x86_64 -cdrom tsukasa.iso -m 512 -smp 2 -vga std -no-reboot -display sdl
   ```
   Click inside the VM to capture the pointer, press `Ctrl+Alt+G` to release it, and `Ctrl+Alt+F` to toggle fullscreen.

2. **Or force XWayland GTK with `zoom-to-fit`**:
   ```bash
   GDK_BACKEND=x11 timeout 30m qemu-system-x86_64 -cdrom tsukasa.iso -m 512 -smp 2 -vga std -no-reboot -display gtk,zoom-to-fit=on
   ```

---

## Headless, Kernel Selftests & GDB Debugging

### Headless Serial-Only Run
```bash
timeout --foreground 120 qemu-system-x86_64 -cdrom tsukasa.iso -hda disk.img -m 256 -smp 2 \
    -vga std -display none -no-reboot -serial stdio
```

### Automated Boot + Kernel Selftest Run
```bash
bash scripts/ci/boot-test.sh tsukasa.iso boot.log
```
The smoke test creates a scratch disk.img in the working directory and selects kernel self-tests with `-fw_cfg name=opt/org.tsukasa.selftest,string=1`. Keep installed images elsewhere. The separate `make check` guest run selects the regression driver.

### Remote GDB Attach
```bash
timeout 30m qemu-system-x86_64 -cdrom tsukasa.iso -m 512 -smp 2 -vga std -s -S -no-reboot -serial stdio
```
Then in another terminal:
```text
gdb tsukasa_x64.elf
(gdb) target remote localhost:1234
(gdb) break kernel_main_x64
(gdb) continue
```
