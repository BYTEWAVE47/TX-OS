TX/OS 0.5 (prerelease) - Text Executive / Operating System

This disk image is a complete TX/OS system: boot code, kernel, and a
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
  COPY A:\HELLO.TXE C:\HELLO.TXE
  COPY A:\DOCS C:\DOCS
  MD TESTDIR
  CALC
  EDIT TEST.TXT
  FDISK
  FDISK C:
  HELP

Drives use DOS letters: A: is the 1.44 MiB floppy, C: is the first ATA
disk partition.  FDISK lists every attached disk with its drive letter
and can create, delete, activate, retype and write partitions; LBA 0-2047
is reserved for the TX/OS loader area.

HELP lists every built-in command.  File names use the 8.3 form only;
long names are not supported.
