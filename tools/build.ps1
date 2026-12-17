# TX/OS build script (MinGW PE/COFF path).
#
# Builds the flat kernel, the two real-mode boot stages, the sample .TXE
# program, a 64 MiB hard-disk image with a FAT partition, and a bootable
# 1.44 MiB FAT12 floppy image.
#
# Usage:
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Clean
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Trace
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Fstype fat16
#   powershell -ExecutionPolicy Bypass -File tools\build.ps1 -NoFloppy
#
# Requirements: MinGW-w64 GCC/binutils on PATH and Python 3 (py -3).

[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$Trace,
    [switch]$NoFloppy,
    [ValidateSet("fat16", "fat32")]
    [string]$Fstype = "fat32",
    [int]$SizeMB = 64,
    [string]$ImagePath = "",
    [string]$FloppyPath = ""
)

# Native compilers write warnings to stderr; do not let PowerShell turn
# those into terminating errors.  Explicit exit-code checks handle failures.
$ErrorActionPreference = "Continue"

$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$build = Join-Path $root "build"
$objDir = Join-Path $build "obj"
$bootDir = Join-Path $build "boot"
$sampleDir = Join-Path $build "sample"
$diskRoot = Join-Path $build "diskroot"
if (-not $ImagePath) {
    $ImagePath = Join-Path $root "dist\TXOS.IMG"
}
if (-not $FloppyPath) {
    $FloppyPath = Join-Path $root "dist\TXOSFLOP.IMG"
}

function Find-Tool([string]$Name) {
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if (-not $cmd) {
        throw "Required tool '$Name' was not found on PATH."
    }
    return $cmd.Source
}

$gcc = Find-Tool "gcc"
$ld = Find-Tool "ld"
$objcopy = Find-Tool "objcopy"
$py = Get-Command "py" -ErrorAction SilentlyContinue
if ($py) {
    $python = @($py.Source, "-3")
} else {
    $pythonExe = Find-Tool "python"
    $python = @($pythonExe)
}
$pythonExe = $python[0]
$pythonPrefix = @()
if ($python.Count -gt 1) {
    $pythonPrefix = $python[1..($python.Count - 1)]
}

$cflags = @(
    "-m32", "-march=i386", "-std=c99", "-O2",
    "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
    "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
    "-fno-unwind-tables", "-mno-sse", "-mno-sse2", "-mno-mmx",
    "-mno-80387", "-msoft-float", "-fno-leading-underscore",
    "-mno-stack-arg-probe", "-Wall", "-Wextra",
    "-I", (Join-Path $root "include"), "-I", $root
)
if ($Trace) {
    $cflags += "-DTXOS_BOOT_TRACE"
}

function Invoke-Tool([string]$FilePath, [string[]]$Arguments) {
    $toolOutput = & $FilePath @Arguments 2>&1
    $code = $LASTEXITCODE
    if ($toolOutput) {
        $toolOutput | ForEach-Object { Write-Host "  $_" }
    }
    if ($code -ne 0) {
        throw "$FilePath failed with exit code $code"
    }
}

function Reset-Directory([string]$Path) {
    if (Test-Path $Path) {
        Remove-Item -Recurse -Force $Path
    }
    New-Item -ItemType Directory -Force -Path $Path | Out-Null
}

if ($Clean) {
    foreach ($dir in @($objDir, $bootDir, $sampleDir, $diskRoot)) {
        if (Test-Path $dir) {
            Remove-Item -Recurse -Force $dir
        }
    }
    if (Test-Path $ImagePath) {
        Remove-Item -Force $ImagePath
    }
    if (Test-Path $FloppyPath) {
        Remove-Item -Force $FloppyPath
    }
}
New-Item -ItemType Directory -Force -Path $objDir, $bootDir, $sampleDir | Out-Null
Reset-Directory $diskRoot

Write-Host "TX/OS build"
Write-Host "  root: $root"
Write-Host "  gcc:  $gcc"

# ---------------------------------------------------------------------------
# Kernel image: every C and assembly source except the real-mode boot sectors.
# ---------------------------------------------------------------------------
$sourceDirs = @("boot", "kernel", "hal", "drivers", "fs")
$sources = @()
foreach ($dir in $sourceDirs) {
    $sources += Get-ChildItem -Path (Join-Path $root $dir) -Recurse -File |
        Where-Object {
            ($_.Extension -eq ".c" -or $_.Extension -eq ".S") -and
            $_.FullName -notmatch "\\boot\\floppy\\"
        }
}
$sources = $sources | Sort-Object FullName

$objects = @()
$failed = 0
foreach ($src in $sources) {
    $relative = $src.FullName.Substring($root.Length).TrimStart("\")
    $object = Join-Path $objDir (($relative -replace "[\\/]", "_") + ".o")
    $objects += $object
    $flags = $cflags
    if ($src.Extension -eq ".S") {
        $flags = $cflags | Where-Object { $_ -ne "-std=c99" }
    }
    $compilerText = & $gcc @flags -c $src.FullName -o $object 2>&1
    if ($LASTEXITCODE -ne 0) {
        $failed++
        Write-Host "FAIL $relative" -ForegroundColor Red
        $compilerText | Select-Object -First 12 | ForEach-Object { Write-Host "  $_" }
    } elseif ($compilerText) {
        # Keep warnings visible without failing the build.
        Write-Host "warn $relative" -ForegroundColor Yellow
        $compilerText | Select-Object -First 6 | ForEach-Object { Write-Host "  $_" }
    }
}
if ($failed -ne 0) {
    throw "$failed source file(s) failed to compile."
}
Write-Host "  compiled $($sources.Count) source files"

$kernelExe = Join-Path $bootDir "txos.exe"
$kernelBin = Join-Path $bootDir "txos.bin"
$linkArguments = @(
    "-m", "i386pe", "--image-base", "0x10000", "--disable-reloc-section",
    "-T", (Join-Path $root "boot\linker-pe.ld"),
    "-o", $kernelExe
) + $objects
Invoke-Tool $ld $linkArguments
Invoke-Tool $objcopy @("-O", "binary", $kernelExe, $kernelBin)
$kernelSize = (Get-Item $kernelBin).Length

# ---------------------------------------------------------------------------
# Real-mode stages.
# ---------------------------------------------------------------------------
function Build-Stage([string]$Name, [string]$Source, [string]$Script) {
    $object = Join-Path $bootDir "$Name.o"
    $exe = Join-Path $bootDir "$Name.exe"
    $bin = Join-Path $bootDir "$Name.bin"
    $flags = $cflags | Where-Object { $_ -ne "-std=c99" }
    Invoke-Tool $gcc ($flags + @("-c", $Source, "-o", $object))
    Invoke-Tool $ld @(
        "-m", "i386pe", "--image-base", "0x1000", "--disable-reloc-section",
        "-T", $Script, "-o", $exe, $object
    )
    Invoke-Tool $objcopy @("-O", "binary", $exe, $bin)
    return $bin
}

$stage1 = Build-Stage "stage1" (Join-Path $root "boot\floppy\stage1.S") `
    (Join-Path $root "boot\floppy\stage1-pe.ld")
$stage1Fat = Build-Stage "stage1-fat" (Join-Path $root "boot\floppy\stage1-fat.S") `
    (Join-Path $root "boot\floppy\stage1-pe.ld")
$stage2 = Build-Stage "stage2" (Join-Path $root "boot\floppy\stage2.S") `
    (Join-Path $root "boot\floppy\stage2-pe.ld")

# ---------------------------------------------------------------------------
# Sample .TXE program and the files copied into the FAT32 partition.
# ---------------------------------------------------------------------------
$helloObject = Join-Path $sampleDir "hello.o"
$helloExe = Join-Path $sampleDir "hello.exe"
$helloTxe = Join-Path $sampleDir "HELLO.TXE"
$asmFlags = $cflags | Where-Object { $_ -ne "-std=c99" }
Invoke-Tool $gcc ($asmFlags + @(
    "-c", (Join-Path $root "samples\hello.S"), "-o", $helloObject
))
# The PE image base is kept small; samples/txe-pe.ld places the flat
# image at TXE_LOAD_BASE (0x20000) so objcopy emits a compact raw binary.
Invoke-Tool $ld @(
    "-m", "i386pe", "--image-base", "0x1000", "--disable-reloc-section",
    "-T", (Join-Path $root "samples\txe-pe.ld"),
    "-o", $helloExe, $helloObject
)
Invoke-Tool $objcopy @("-O", "binary", $helloExe, $helloTxe)

# SETUP.TXE is a C .TXE program.  The hard-disk MBR boot code (the first
# 446 bytes of stage1) is embedded into it at build time.
$setupHeader = Join-Path $sampleDir "setup_stage1.h"
Invoke-Tool $pythonExe ($pythonPrefix + @(
    (Join-Path $root "tools\bin2c.py"),
    $stage1, $setupHeader, "setup_mbr_code", "--limit", "446"
))
$setupObject = Join-Path $sampleDir "setup.o"
$setupEntryObject = Join-Path $sampleDir "setup_entry.o"
$setupExe = Join-Path $sampleDir "setup.exe"
$setupTxe = Join-Path $sampleDir "SETUP.TXE"
Invoke-Tool $gcc ($cflags + @(
    "-I", $sampleDir,
    "-c", (Join-Path $root "samples\setup.c"), "-o", $setupObject
))
Invoke-Tool $gcc ($asmFlags + @(
    "-c", (Join-Path $root "samples\setup_entry.S"), "-o", $setupEntryObject
))
Invoke-Tool $ld @(
    "-m", "i386pe", "--image-base", "0x1000", "--disable-reloc-section",
    "-T", (Join-Path $root "samples\txe-pe.ld"),
    "-o", $setupExe, $setupEntryObject, $setupObject
)
Invoke-Tool $objcopy @("-O", "binary", $setupExe, $setupTxe)

Copy-Item -Path (Join-Path $root "disk\*") -Destination $diskRoot -Recurse -Force
Copy-Item -Path $helloTxe -Destination (Join-Path $diskRoot "HELLO.TXE") -Force
Copy-Item -Path $setupTxe -Destination (Join-Path $diskRoot "SETUP.TXE") -Force

# ---------------------------------------------------------------------------
# Disk image.
# ---------------------------------------------------------------------------
$imageArguments = @(
    "--stage1", $stage1,
    "--stage2", $stage2,
    "--kernel", $kernelBin,
    "--files", $diskRoot,
    "--output", $ImagePath,
    "--size-mb", $SizeMB.ToString(),
    "--fstype", $Fstype
)
Write-Host ("  output: [" + $ImagePath + "]")
Write-Host ("  image args: " + ($imageArguments -join " "))
$makeDisk = Join-Path $root "tools\make_disk.py"
Invoke-Tool $pythonExe ($pythonPrefix + @($makeDisk) + $imageArguments)

if (-not $NoFloppy) {
    $floppyArguments = @(
        "--stage1-floppy", $stage1Fat,
        "--stage2", $stage2,
        "--kernel", $kernelBin,
        "--files", $diskRoot,
        "--output", $FloppyPath,
        "--floppy"
    )
    Write-Host ("  floppy: [" + $FloppyPath + "]")
    Invoke-Tool $pythonExe ($pythonPrefix + @($makeDisk) + $floppyArguments)
}

Write-Host ""
Write-Host "Build complete: $ImagePath"
if (-not $NoFloppy) {
    Write-Host "         floppy: $FloppyPath"
}
Write-Host ("  kernel: {0} bytes" -f $kernelSize)
Write-Host ("  stage1: {0} bytes" -f (Get-Item $stage1).Length)
Write-Host ("  stage1-fat: {0} bytes" -f (Get-Item $stage1Fat).Length)
Write-Host ("  stage2: {0} bytes" -f (Get-Item $stage2).Length)
Write-Host ("  HELLO.TXE: {0} bytes" -f (Get-Item $helloTxe).Length)
Write-Host ("  SETUP.TXE: {0} bytes" -f (Get-Item $setupTxe).Length)

