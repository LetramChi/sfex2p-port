<#
  build.ps1 - compila Street Fighter EX2 Plus en Windows usando MSYS2 MinGW64.

  Requisitos (una vez):
    1. Instalar MSYS2 desde https://www.msys2.org (ruta por defecto C:\msys64)
    2. Este script instala los paquetes que faltan con pacman.

  Uso (PowerShell, en la carpeta del repo):
    .\build.ps1 -Disc "D:\PS1\Street Fighter EX2 Plus (USA).cue" -Bios "D:\PS1\SCPH1001.BIN"
    (-Disc tambien acepta un .chd)

  -Bios es opcional: el port trae OpenBIOS. Con ella, la de Sony tambien se
  puede elegir en Settings.

  Opcional: -GekkoNet para compilar con el netplay en desarrollo.
#>
param(
    [Parameter(Mandatory = $true)][string]$Disc,
    [string]$Bios = "",
    [string]$Msys = "C:\msys64",
    [switch]$GekkoNet
)
$ErrorActionPreference = "Stop"

$bash = Join-Path $Msys "usr\bin\bash.exe"
if (-not (Test-Path $bash)) {
    Write-Host "No encuentro MSYS2 en $Msys. Instalalo desde https://www.msys2.org" -ForegroundColor Red
    exit 1
}
if (-not (Test-Path $Disc)) { Write-Host "No existe el disco: $Disc" -ForegroundColor Red; exit 1 }
if ($Bios -and -not (Test-Path $Bios)) { Write-Host "No existe la BIOS: $Bios" -ForegroundColor Red; exit 1 }

# Con el juego abierto Windows no deja reemplazar el .exe y el build fallaria
# recien al final (Permission denied).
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

Write-Host "== Paquetes de MSYS2 (toolchain, cmake, ninja, python, git)"
& $bash -lc "pacman -S --needed --noconfirm mingw-w64-x86_64-toolchain mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-python mingw-w64-x86_64-ccache git"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$repo = To-Posix $PSScriptRoot
$discP = To-Posix $Disc
$biosP = if ($Bios) { To-Posix $Bios } else { "" }
$gk = if ($GekkoNet) { "ON" } else { "OFF" }

# La toolchain de MinGW64 va primero en PATH (ver psxrecomp/docs/WINDOWS_TOOLCHAIN_TRAPS.md)
$cmd = "export PATH=/mingw64/bin:`$PATH; export SFEX_GEKKONET=$gk; cd '$repo' && ./build.sh '$discP' '$biosP'"
& $bash -lc $cmd
exit $LASTEXITCODE
