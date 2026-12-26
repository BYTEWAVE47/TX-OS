TX/OS 0.7 (prerelease) - Text Executive / Operating System

This floppy image is a complete TX/OS system: boot code, kernel, and a
FAT12 filesystem.  Hard-disk images use FAT16 or FAT32 instead; TX/OS
reads and writes all three.

Try these commands:
  VER
  DIR
  TYPE README.TXT
  CD DOCS
  DIR
  TYPE NOTES.TXT
  CD \
  RUN HELLO.TXE
  MD TESTDIR
  CALC
  EDIT TEST.TXT
  FDISK
  FDISK C:
  HELP

Installing TX/OS on a hard disk:
  SETUP.TXE is on this floppy.  The target must be an already partitioned
  and FAT-formatted disk (FAT12, FAT16 or FAT32), such as C:.  Its
  partition must start at or after LBA 205 (LBA 2048 is standard).
  Boot from this floppy with the target disk attached, switch to A:,
  then run:
    SETUP
  SETUP lists the mounted drives, asks for the target drive, shows the
  plan and asks for Y/N confirmation.  To skip the prompts, run:
    SETUP /Y C:
    SETUP /Y C: A:
  SETUP copies the files and folders, stage 2 (LBA 1-8), the TXK1
  header (LBA 9), the kernel (LBA 10 onward), and writes the hard-disk
  MBR boot code while preserving the target partition table.  It
  refuses superfloppy targets and a source/target on the same disk.
  There is no FORMAT command: prepare a partitioned FAT disk image
  first, for example with tools/make_disk.py on the host.

Drives use DOS letters: A: is the 1.44 MiB floppy, C: is the first ATA
disk partition.  Typing A: or C: alone switches the current drive.
FDISK lists every attached disk with its drive letter and can create,
delete, activate, retype and write partitions; LBA 0-2047 is reserved
for the TX/OS loader area.

HELP lists every built-in command.  File names use the 8.3 form only;
long names are not supported.

Version 0.7 adds application-facing VESA graphics modes (switched through
the .TXE API; the text console returns when the program exits), USB 1.1 HID
keyboard/mouse support for UHCI and OHCI controllers alongside PS/2, and
non-blocking .TXE input polling with key release events.
