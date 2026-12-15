# TX/OS 0.5 (prerelease)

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

Version **0.5** (`prerelease`).  Both the 1.44 MiB FAT12 floppy image
(`dist/txosflop.img`) and the 64 MiB FAT32 hard-disk image (`dist/txos.img`)
are built by `tools/build.ps1` and boot in DOSBox-X without editing any
configuration file.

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
- Drives use DOS letters: `A:` for the 1.44 MiB floppy (real 82077AA FDC
  driver), `C:` onward for ATA disks and partitions.
- FAT12, FAT16 and FAT32 read/write with 8.3 short names only, including
  superfloppy volumes (no partition table), MBR partitions such as TXHD
  images (type `04` at LBA 32), directory creation, recursive directory copy,
  wildcard enumeration, and free-space tracking.
- Built-ins: `DIR CD TYPE DEL COPY MD REN CLS VER HELP CALC EDIT FDISK RUN
  MEM REBOOT SHUTDOWN`.
- `COPY source destination` copies files or whole directory trees; `MD dir`
  creates a directory; `DIR A:` reports the correct drive and directory.
- `FDISK [disk|drive:]` lists every attached block device with its mapped
  drive letter, shows and edits the partition table, and can create, delete,
  activate, retype and write partitions.  It protects LBA 0-2047 (the TX/OS
  loader area) and shows FAT superfloppies as view-only.
- Full-screen calculator with integer fixed-point arithmetic, parentheses,
  four operations, postfix percent, and four memory keys.
- Full-screen CP437 editor with insert/delete, scrolling, Save (F2), Save As
  (F4, prefilled dialog), and a dirty-buffer exit prompt.
- `.TXE` flat executables loaded into conventional memory and serviced by
  an `INT 0x30` API with file handles, directory operations, allocation,
  timing and console calls.
- Optional AdLib/OPL2 FM and MPU-401 MIDI output.
- ACPI RSDP/FADT discovery for S5 shutdown and reset-register reboot.
- PCI enumeration for USB host controllers; USB HID/storage transport is a
  stub, so PS/2 and ATA remain the usable paths.

## Booting (no config editing needed)

Double-click one of these launchers in the repository root; each finds
DOSBox-X automatically (in `C:\DOSBox-X`, next to the launcher, or on
`PATH`) and passes the needed `-c` commands on the command line:

- `BOOT-FLOPPY.BAT` — mounts `dist\txosflop.img` as a 1.44 MiB floppy and
  boots `A:`.  The floppy contains `README.TXT`, `HELLO.TXE` and `DOCS\NOTES.TXT`.
- `BOOT-HDD.BAT` — mounts the floppy as drive 0 and `dist\txos.img` as a
  64 MiB hard disk, then boots `C:`.  Both `A:` and `C:` are available.

Manual equivalents:

```
dosbox-x -c "imgmount 0 dist\txosflop.img -t floppy -fs none" -c "boot A:"
dosbox-x -c "imgmount 0 dist\txosflop.img -t floppy -fs none" -c "imgmount 2 dist\txos.img -t hdd -fs none" -c "boot C:"
```

## Building

On Windows with a MinGW-w64 i386 toolchain and Python 3, double-click
`REBUILD.BAT` (or run the PowerShell command directly):

```
powershell -ExecutionPolicy Bypass -File tools\build.ps1
```

The build compiles the bootloader and kernel, then rebuilds **both**
`dist\txos.img` (64 MiB FAT32, MBR partition type `0C` at LBA 2048) and
`dist\txosflop.img` (1.44 MiB FAT12 superfloppy) every time, including the
contents of `build\diskroot` (`README.TXT`, `HELLO.TXE`, `DOCS\NOTES.TXT`).
`tools\build.ps1` accepts `-Fstype fat16` or `fat32` for the hard-disk image.

## Source layout

```
boot/           stage1/stage2 boot code, MBR helpers, linker script
include/        Public types, errors, strings, formatting, CP437, .TXE API
kernel/         kmain, boot info, shell, applications, executable loader
hal/            CPU/memory/IRQ/timer/console/input/serial/block/audio/power
drivers/        VGA, VESA, PS/2, COM, FDC, ATA, OPL, MPU-401, USB, PCI
fs/fat32/       FAT12/FAT16/FAT32 core, directory layer, on-disk structures
disk/           Files copied into the floppy/DiskRoot image at build time
tools/          build.ps1, make_disk.py, image and test helpers
dist/           Built images: txos.img (HDD) and txosflop.img (floppy)
```

## Using the shell

```
TX> VER
TX> DIR
TX> DIR A:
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
```

- Paths use drive letters and backslashes; `/` is accepted as an alias.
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
- USB HID/storage and VESA graphics remain interface stubs.
- The kernel is a flat single-address-space build with no paging or
  multitasking; `.TXE` programs are flat binaries sharing that address space.
