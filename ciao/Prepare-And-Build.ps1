# SPDX-License-Identifier: GPL-3.0-or-later
# Run from an ordinary Windows terminal, or double-click Build-Ciao.cmd.
[CmdletBinding()]
param(
    [string]$MsysRoot='C:\msys64',
    [string]$InnoCompiler="${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    [switch]$CheckOnly
)
$ErrorActionPreference='Stop'
$CiaoRoot=Split-Path $PSScriptRoot -Parent
$Bash=Join-Path $MsysRoot 'usr\bin\bash.exe'
if (!(Test-Path -LiteralPath $Bash -PathType Leaf)) { throw "MSYS2 was not found at $MsysRoot. Supply its location with -MsysRoot." }
if (!(Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) { throw "Inno Setup 6 was not found. Supply ISCC.exe with -InnoCompiler." }
if ($CheckOnly) {
    Write-Output "Found MSYS2: $MsysRoot"
    Write-Output "Found Inno Setup: $InnoCompiler"
    exit 0
}
$CiaoWork=Join-Path $CiaoRoot 'work'
New-Item -ItemType Directory -Path $CiaoWork -Force | Out-Null
$TranscriptStarted=$false
$BuildExit=0
try {
    Start-Transcript -Path (Join-Path $CiaoWork 'Build-Ciao.log') -Append | Out-Null
    $TranscriptStarted=$true
    $env:MSYSTEM='CLANG64'
    $env:CHERE_INVOKING='1'
    Push-Location $CiaoRoot
    try {
        Write-Host 'Updating MSYS2. Downloads and compilation may take a while.'
        & $Bash -l -c 'pacman -Syu --noconfirm'
        # A core MSYS2 runtime update can end the first shell. Always retry in
        # a fresh process and require that second update to complete normally.
        if ($LASTEXITCODE) { Write-Host 'Rechecking the update in a fresh MSYS2 process.' }
        & $Bash -l -c 'pacman -Syu --noconfirm'
        if ($LASTEXITCODE) { throw 'MSYS2 update failed. Check the download/network errors above.' }
        Write-Host 'Installing the CLANG64 build packages.'
        & $Bash -l -c 'pacman -S --needed --noconfirm mingw-w64-clang-x86_64-toolchain mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja mingw-w64-clang-x86_64-python mingw-w64-clang-x86_64-pkgconf mingw-w64-clang-x86_64-libtool base-devel nasm git autoconf automake-wrapper libtool'
        if ($LASTEXITCODE) { throw 'Build-package installation failed. See the errors above.' }
        Write-Host 'Building Ciao, running its checks and creating the installer.'
        & (Join-Path $PSScriptRoot 'Build.ps1') -MsysRoot $MsysRoot -InnoCompiler $InnoCompiler -WorkDir $CiaoWork
        if ($LASTEXITCODE) { throw 'Ciao build failed. See the errors above.' }
        Write-Host "Installer ready: $(Join-Path $CiaoRoot 'dist\CiaoSetup.exe')"
    } finally { Pop-Location }
} catch {
    $BuildExit=1
    Write-Host $_.Exception.Message -ForegroundColor Red
} finally {
    if ($TranscriptStarted) { Stop-Transcript | Out-Null }
}
exit $BuildExit
