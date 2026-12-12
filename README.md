# TX/OS

TX/OS is a small, self-contained, DOS-flavoured text operating system for
i386-and-later PCs.  It boots as a Multiboot 1 kernel, runs entirely in
32-bit protected mode without paging, and presents a CP437 text console with
a `TX>` command prompt.

The design goal is a coherent, readable system rather than a feature
checklist: a real FAT32 read/write filesystem, a real PS/2 keyboard path, a
real ATA PIO block driver, and a simple flat-binary executable format, with
every layer behind a documented interface.

## Status

Version 0.1 (`initial`) is a source-complete first pass.  It has not been
built or run in this repository snapshot.  The major subsystems are present;
VESA mode setting and USB transfers are deliberately documented stubs with
stable interfaces.

## Features

- Multiboot 1 entry stub, flat GDT, 1 MiB kernel image, no paging.
- i386 baseline CPU probe with optional CPUID/TSC/MSR/APIC/SSE reporting.
- HAL layers for CPU and port I/O, memory, IRQ/PIC, PIT timer, console,
  keyboard/pointer input, serial, block devices, audio, PCI and power.
- VGA/MDA text console with CP437 output, scrolling, tabs, cursor control
  and a polled COM1 serial-TTY fallback.
- PS/2 keyboard and three-byte mouse; PS/2 is the guaranteed input path.
- Polled ATA PIO disks (`LBA28` and `LBA48`), registered with the block HAL.
- FAT32 read/write with 8.3 short names only, directory create/scan,
  wildcard enumeration, timestamps as written by the volume, and FSInfo
  free-space updates.
- DOS drive letters (`C:` onward), backslash paths, per-drive current
  directories, and case-insensitive 8.3 lookups.
- Built-ins: `DIR CD TYPE DEL COPY REN CLS VER HELP CALC EDIT RUN MEM
  REBOOT SHUTDOWN`.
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

## Source layout

```
boot/           Multiboot header, entry stub, linker script, boot snapshot
include/        Public types, errors, strings, formatting, CP437, .TXE API
kernel/         kmain, boot info, shell, applications, executable loader
hal/            CPU/memory/IRQ/timer/console/input/serial/block/audio/power
drivers/        VGA, VESA, PS/2, COM, ATA, OPL, MPU-401, USB, PCI
fs/fat32/       FAT32 core, directory layer, on-disk structures
docs/           Architecture and .TXE ABI notes
```

## Expected build properties

The source assumes a freestanding 32-bit build with no hosted C library:

```
-m32 -march=i386 -ffreestanding -fno-builtin -fno-pic -fno-stack-protector
-ffreestanding -nostdlib -Wall -Wextra
```

The exact compiler, assembler and linker commands are intentionally not
committed as a Makefile.  When a build script is added it must compile the
C files, assemble `boot/boot.S`, `hal/irq/isr.S` and
`kernel/exec/txe_entry.S`, and link with `boot/linker.ld`.  `grub-mkrescue`
or any Multiboot 1 loader can then produce a bootable image.

## Using the shell

```
TX> VER
TX> DIR
TX> CD \DOCS
TX> TYPE README.TXT
TX> EDIT NOTES.TXT
TX> CALC
TX> RUN HELLO arg1 arg2
```

- Paths use drive letters and backslashes; `/` is accepted as an alias.
- `RUN` and command lookup append `.TXE` when the name has no extension.
- `EDIT` creates a new file if the path does not exist.  F2 saves, F4 opens
  the prefilled save-path dialog, F10 or Esc exits with a dirty prompt.
- `CALC` uses F1 = M+, F2 = M-, F3 = MR, F4 = MC, Delete clears, and
  Enter evaluates.
- `REBOOT` uses the ACPI reset register, then the keyboard controller, then
  a triple fault.  `SHUTDOWN` uses ACPI S5 and otherwise prints the
  traditional "safe to turn off" message.

## Documentation

- `docs/ARCHITECTURE.md` — boot flow, memory model, HAL layering, filesystem
  design, and known limitations.
- `docs/TXE.md` — flat executable layout, entry state, system calls and a
  minimal assembly example.
