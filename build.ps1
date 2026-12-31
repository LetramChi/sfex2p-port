<#
  build.ps1 - builds Street Fighter EX2 Plus on Windows using MSYS2 MinGW64.

  Requirements (once):
    1. Install MSYS2 from https://www.msys2.org (default path C:\msys64)
    2. This script installs the missing packages with pacman.

  Usage (PowerShell, in the repo folder):
    .\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue"
    (-Disc does not accept a .chd: that format is only for playing)

#>
param(
    [Parameter(Mandatory = $true)][string]$Disc,
    [string]$Msys = "C:\msys64"
)
$ErrorActionPreference = "Stop"

$bash = Join-Path $Msys "usr\bin\bash.exe"
if (-not (Test-Path $bash)) {
    Write-Host "MSYS2 not found in $Msys. Install it from https://www.msys2.org" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path $Disc)) { Write-Host "The disc does not exist: $Disc" -ForegroundColor Red; exit 1 }

# With the game open Windows does not allow replacing the .exe and the build would fail
# only at the end (Permission denied).
$exe = Join-Path $PSScriptRoot "build-release\Street_Fighter_EX2_Plus.exe"
if (Test-Path $exe) {
    try { [System.IO.File]::Open($exe, "Open", "ReadWrite", "None").Close() }
    catch {
        Write-Host "The game is still open (or its .exe is in use). Close it and run this again:" -ForegroundColor Red
        Write-Host "  $exe" -ForegroundColor Red
        exit 1
    }
}

$env:MSYSTEM = "MINGW64"
$env:CHERE_INVOKING = "1"

function To-Posix([string]$p) {
    $full = (Resolve-Path $p).Path
    return (& $bash -lc "cygpath -u '$($full -replace "'", "'\''")'").Trim()
}

Write-Host "== MSYS2 packages (toolchain, cmake, ninja, python, git)"
& $bash -lc "pacman -S --needed --noconfirm mingw-w64-x86_64-toolchain mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-python mingw-w64-x86_64-ccache git"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$repo = To-Posix $PSScriptRoot
$discP = To-Posix $Disc

# The MinGW64 toolchain goes first in PATH (see psxrecomp/docs/WINDOWS_TOOLCHAIN_TRAPS.md)
$cmd = "export PATH=/mingw64/bin:`$PATH; cd '$repo' && ./build.sh '$discP'"
& $bash -lc $cmd
exit $LASTEXITCODE
