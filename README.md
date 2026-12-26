# TX/OS 0.7 (prerelease)

TX/OS is a small, self-contained, DOS-flavoured text operating system for
i386-and-later PCs.  It boots straight from a 1.44 MiB floppy image or a hard
disk image under DOSBox-X, runs entirely in 32-bit protected mode without
paging, and presents a CP437 text console with a `TX>` command prompt.

The design goal is a coherent, readable system rather than a feature
checklist: a real FAT12/FAT16/FAT32 read/write filesystem, a real PS/2
keyboard path, real floppy and ATA PIO block drivers, and a simple
flat-binary executable format, with every layer behind a documented
interface.

## Status

Version **0.7** (`prerelease`).  Both the 1.44 MiB FAT12 floppy image
(`dist/TXOSFLOP.IMG`) and the 64 MiB FAT32 hard-disk image (`dist/TXOS.IMG`)
are built by `tools/build.ps1` and boot in DOSBox-X without editing any
configuration file.  The floppy also carries `SETUP.TXE`, which installs
TX/OS onto a partitioned FAT hard disk.

Version 0.7 adds application-facing VESA graphics modes, USB 1.1 HID
keyboard/mouse support on UHCI and OHCI controllers, and non-blocking
keyboard/pointer polling with key release events for `.TXE` programs.  The
VGA text console remains the system console, and PS/2 remains the fallback
input path.

## Features

- Two-stage BIOS bootloader (floppy and MBR hard disk) handing off to a
  Multiboot 1 kernel; flat GDT, no paging.
- i386 baseline CPU probe with optional CPUID/TSC/MSR/APIC/SSE reporting.
- HAL layers for CPU and port I/O, memory, IRQ/PIC, PIT timer, console,
  keyboard/pointer input, serial, block devices, audio, PCI and power.
- VGA/MDA text console with CP437 output, scrolling, tabs, cursor control
  and a polled COM1 serial-TTY fallback.  Output is flicker-reduced: scrolling
  copies rows directly in VGA memory, unchanged screen cells are skipped,
  cursor updates are batched, and full-screen apps repaint only what changed.
- PS/2 keyboard and three-byte mouse; PS/2 is the guaranteed input path.
- USB 1.1 host controllers: UHCI and OHCI are enumerated over PCI, their
  ports are scanned, and boot-protocol HID keyboards and mice feed the same
  HAL input queue as PS/2 (press and release events).  EHCI and xHCI
  controllers are detected and reported but not driven yet; USB storage is
  not implemented.
- VESA BIOS Extensions driver using a real-mode BIOS trampoline: probes VBE,
  caches usable linear-framebuffer modes (8/16/24/32 bpp) and switches modes
  on request.  The kernel console stays on VGA text; `.TXE` programs and games
  can enumerate modes, switch to a linear graphics mode, draw directly into
  the framebuffer and restore text mode (also done automatically on exit).
- Assembly implementations of the hot `kstring` routines and the VESA BIOS
  call trampoline, keeping the i386 baseline (no SSE/MMX).
- Drives use DOS letters: `A:` for the 1.44 MiB floppy (real 82077AA FDC
  driver), `C:` onward for ATA disks and partitions.
- FAT12, FAT16 and FAT32 read/write with 8.3 short names only, including
  superfloppy volumes (no partition table), MBR partitions such as TXHD
  images (type `04` at LBA 32), directory creation, recursive directory copy,
  wildcard enumeration, and free-space tracking.
- `SETUP.TXE` installer on the floppy: copies the source file tree, stage 2
  (LBA 1-8), the TXK1 header (LBA 9) and the kernel (LBA 10 onward) to an
  already partitioned FAT12/16/32 hard disk, then writes the MBR boot code
  while preserving the target partition table.
- Built-ins: `DIR CD TYPE DEL COPY MD REN CLS VER HELP CALC EDIT FDISK RUN
  MEM REBOOT SHUTDOWN`.
- `COPY source destination` copies files or whole directory trees; `MD dir`
  creates a directory; `DIR A:` reports the correct drive and directory;
  typing `A:` or `C:` alone switches the current drive.
- `FDISK [disk|drive:]` lists every attached block device with its mapped
  drive letter, shows and edits the partition table, and can create, delete,
  activate, retype and write partitions.  It protects LBA 0-2047 (the TX/OS
  loader area) and shows FAT superfloppies as view-only.
- Full-screen calculator with integer fixed-point arithmetic, parentheses,
  four operations, postfix percent, and four memory keys.
- Full-screen CP437 editor with insert/delete, scrolling, Save (F2), Save As
  (F4, prefilled dialog), and a dirty-buffer exit prompt.
- `.TXE` flat executables loaded into conventional memory and serviced by
  an `INT 0x30` API with file handles, directory iteration, disk information,
  raw sector I/O, allocation, timing and console calls, plus non-blocking
  keyboard/pointer polling and VESA mode access.
- Optional AdLib/OPL2 FM and MPU-401 MIDI output.
- ACPI RSDP/FADT discovery for S5 shutdown and reset-register reboot.
- PCI enumeration for USB host controllers, driving UHCI and OHCI HID
  boot keyboards and mice; PS/2 and ATA remain the baseline input/storage
  paths.

## Booting (no config editing needed)

Double-click one of these launchers in the repository root; each finds
DOSBox-X automatically (in `C:\DOSBox-X`, next to the launcher, or on
`PATH`) and passes the needed `-c` commands on the command line:

- `BOOT-FLOPPY.BAT` — mounts `dist\TXOSFLOP.IMG` as a 1.44 MiB floppy and
  boots `A:`.  The floppy contains `README.TXT`, `HELLO.TXE`, `SETUP.TXE`
  and `DOCS\NOTES.TXT`.
- `BOOT-HDD.BAT` — mounts the floppy as `A:` and `dist\TXOS.IMG` as a
  64 MiB hard disk, then boots `C:`.  Both `A:` and `C:` are available.
- `BOOT-GAMES.BAT` — boots `dist\TXOS.IMG` as `C:` and mounts the 1.44 MiB
  game floppy `dist\GAMES.IMG` as `A:`.

Manual equivalents (run from the repository root):

```
dosbox-x -c "imgmount a dist\TXOSFLOP.IMG -t floppy" -c "boot A:"
dosbox-x -c "imgmount a dist\TXOSFLOP.IMG -t floppy" -c "imgmount 2 dist\TXOS.IMG -t hdd -fs none" -c "boot C:"
```

Mount the floppy image with `imgmount a ... -t floppy` so TX/OS sees it as
`A:`.  `mount` is for directories, not disk images.

## Installing to a hard disk (`SETUP.TXE`)

`SETUP.TXE` is on the floppy.  It installs TX/OS to a hard-disk partition that
is already partitioned (MBR) and formatted with FAT12, FAT16 or FAT32; it does
not partition or format a disk.  The target partition must start at LBA 205 or
later for the current kernel (LBA 2048 is standard).  A target image made by
`tools/make_disk.py` already has a partition table and FAT filesystem.

Boot from the floppy with the target disk attached.  For example:

```
dosbox-x -c "imgmount a dist\TXOSFLOP.IMG -t floppy" -c "imgmount 2 target.img -t hdd -fs none" -c "boot A:"
```

Then at the `TX>` prompt:

```
TX> A:
TX> SETUP
```

`SETUP` lists the mounted drives, asks for the target drive, shows the source
and target, and asks for Y/N confirmation.  To skip the prompts:

```
TX> SETUP /Y C:
TX> SETUP /Y C: A:
```

The syntax is `SETUP [/Y] [target [source]]`.  `source` is optional; TX/OS
looks for `SETUP.TXE` on `A:`/`B:` first, then the current drive, then the
remaining mounted drives.  `SETUP /?` shows the usage text.

What SETUP does after confirmation:

1. Recursively copies every file and folder from the source root (for the
   floppy: `DOCS\NOTES.TXT`, `HELLO.TXE`, `README.TXT` and `SETUP.TXE`) into
   the target root, creating missing folders and overwriting files.
2. Copies stage 2 (LBA 1-8), the TXK1 kernel header (LBA 9) and the kernel
   (LBA 10 onward) from the source disk to the target disk.
3. Writes the embedded 446-byte hard-disk MBR boot code to target LBA 0,
   preserving bytes 446-511 (the partition table and `55 AA` signature).
4. Reads back the MBR and TXK1 header to verify the install.

SETUP refuses a superfloppy target (no partition table), a source and target
on the same physical disk, a read-only target, or a target partition that
overlaps the loader area.  To boot the installed disk afterwards:

```
dosbox-x -c "imgmount 2 target.img -t hdd -fs none" -c "boot C:"
```

`BOOT-HDD.BAT` boots the non-bundled `dist\TXOS.IMG`, which already contains the
same files and can also be reinstalled from the floppy with `SETUP /Y C:`.

## Building

On Windows with a MinGW-w64 i386 toolchain and Python 3, double-click
`REBUILD.BAT` (or run the PowerShell command directly):

```
powershell -ExecutionPolicy Bypass -File tools\build.ps1
```

The build compiles the bootloader, kernel, `HELLO.TXE` and `SETUP.TXE`, then
rebuilds **both** `dist\TXOS.IMG` (64 MiB FAT32, MBR partition type `0C` at
LBA 2048) and `dist\TXOSFLOP.IMG` (1.44 MiB FAT12 superfloppy) every time,
including the contents of `build\diskroot` (`README.TXT`, `HELLO.TXE`,
`SETUP.TXE`, `DOCS\NOTES.TXT`).  `SETUP.TXE` is built from `samples\setup.c`
and `samples\setup_entry.S`; the 446-byte hard-disk MBR code is extracted from
`stage1.bin` into `setup_stage1.h` by `tools\bin2c.py` at build time.
`tools\build.ps1` accepts `-Fstype fat16` or `fat32` for the hard-disk image.

The standalone game sample lives outside the system images.  Run

```
powershell -ExecutionPolicy Bypass -File games\build.ps1
```

to build `SNAKE.TXE` from `games\snake.c` and pack it into a standard
1.44 MiB FAT12 floppy image, `dist\GAMES.IMG`.  It does not modify
`dist\TXOS.IMG` or `dist\TXOSFLOP.IMG`.

Double-click `BOOT-GAMES.BAT`, or boot the hard-disk image with the game
floppy attached as `A:`:

```
dosbox-x -c "imgmount a dist\GAMES.IMG -t floppy" -c "imgmount 2 dist\TXOS.IMG -t hdd -fs none" -c "boot C:"
```

At the `TX>` prompt:

```
TX> A:
TX> RUN SNAKE.TXE
```

Use the arrow keys or `W`/`A`/`S`/`D` to start the game, `P` to pause and
`Esc` or `Q` to exit.  Leaving the game restores the VGA text console.

## Testing in VirtualBox

The images can also be used in VirtualBox, but VirtualBox must be configured
for the legacy PC hardware TX/OS targets:

- Use Legacy BIOS boot, not EFI.  TX/OS boots through the BIOS MBR/stage2
  chain.
- Attach `TXOS.IMG` as an IDE disk, not SATA/AHCI.  Convert it first with
  `VBoxManage convertfromraw dist\TXOS.IMG TXOS.vdi --format VDI`, then add
  the VDI to an IDE controller in the VM settings.
- Attach `GAMES.IMG` as a standard 1.44 MiB floppy image to get `A:`.
- Choose `VBoxVGA` or `VBoxSVGA` with 3D acceleration disabled so the VirtualBox
  BIOS exposes VBE modes; check for the `[vesa] VBE ... linear graphics modes`
  log line at boot.  Use at least 16 MiB of RAM.
- PS/2 keyboard and mouse work through VirtualBox's normal emulation.  To
  exercise the USB HID path, enable the USB 1.1 controller and capture a USB
  keyboard or mouse (boot-protocol HID).  EHCI/xHCI controllers and USB storage
  are not supported.

VESA, ATA and PS/2 are the low-risk paths in VirtualBox.  Real UHCI/OHCI USB
hardware still needs a physical-machine check because emulated controllers do
not expose every timing or transfer quirk.

## Source layout

```
boot/           stage1/stage2 boot code, MBR helpers, linker script
include/        Public types, errors, strings, formatting, CP437, .TXE API
kernel/         kmain, boot info, shell, applications, executable loader
hal/            CPU/memory/IRQ/timer/console/input/serial/block/audio/power
drivers/        VGA, VESA, PS/2, COM, FDC, ATA, OPL, MPU-401, USB, PCI
fs/fat32/       FAT12/FAT16/FAT32 core, directory layer, on-disk structures
disk/           Files copied into the floppy/diskroot image at build time
samples/        HELLO.TXE and SETUP.TXE sources
games/          SNAKE.TXE source and the add-on games image builder
docs/           .TXE API reference (TXE.md)
tools/          build.ps1, make_disk.py, bin2c.py, image and test helpers
dist/           Built images: TXOS.IMG (HDD) and TXOSFLOP.IMG (floppy)
BOOT-*.BAT      Zero-config DOSBox-X launchers
REBUILD.BAT     Rebuilds the kernel and both images
```

## Using the shell

```
TX> VER
TX> DIR
TX> A:
TX> DIR
TX> TYPE README.TXT
TX> C:
TX> TYPE A:\README.TXT
TX> COPY A:\DOCS C:\DOCS
TX> COPY A:\HELLO.TXE C:\HELLO.TXE
TX> MD C:\GAMES
TX> CD \DOCS
TX> TYPE NOTES.TXT
TX> EDIT NOTES.TXT
TX> CALC
TX> RUN HELLO arg1 arg2
TX> FDISK
TX> FDISK C:
TX> A:
TX> SETUP /Y C:
```

- Paths use drive letters and backslashes; `/` is accepted as an alias.
- Typing a drive letter and colon (`A:`, `C:`) switches the current drive.
- `RUN` and command lookup append `.TXE` when the name has no extension.
- `COPY dir dest` creates the destination directory and recursively copies
  every file below it; `COPY file existing_dir` copies into that directory.
- `EDIT` creates a new file if the path does not exist.  F2 saves, F4 opens
  the prefilled save-path dialog, F10 or Esc exits with a dirty prompt.
- `CALC` uses F1 = M+, F2 = M-, F3 = MR, F4 = MC, Delete clears, and
  Enter evaluates.
- `FDISK` accepts a 0-based disk number, a drive letter such as `C:`, or no
  argument (auto-selects the first non-removable disk).  Inside FDISK the
  disk list shows each block device's mapped drive letter, and `6` switches
  between disks.  Writes happen only after explicit confirmation.
- `REBOOT` uses the ACPI reset register, then the keyboard controller, then
  a triple fault.  `SHUTDOWN` uses ACPI S5 and otherwise prints the
  traditional "safe to turn off" message.
- `HELP` lists all built-ins; `HELP FDISK` prints the partitioning key guide.

## Known limitations

- 8.3 short file names only; VFAT long names are not created or displayed.
- Newly created files use a fixed timestamp rather than the CMOS clock.
- There is no `FORMAT`/`mkfs` command; `SETUP` installs onto an existing FAT
  filesystem and does not create one.
- USB support covers boot-protocol HID keyboards and mice on UHCI/OHCI
  controllers only; EHCI/xHCI and USB storage are not implemented.
- VESA modes are application-facing linear framebuffer graphics only; the
  kernel console remains VGA text, and VBE calls require a BIOS that
  provides VBE (DOSBox-X with `svga_s3` does).
- The kernel is a flat single-address-space build with no paging or
  multitasking; `.TXE` programs are flat binaries sharing that address space.
