# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$MsysRoot,
    [string]$InnoCompiler = "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    [string]$WorkDir = '',
    [switch]$SkipDependencies,
    [ValidatePattern('^$|^[0-9A-Fa-f]{40}$')][string]$SigningCertificateThumbprint='',
    [string]$SignToolPath=''
)
$ErrorActionPreference = 'Stop'
$CiaoRoot = Split-Path $PSScriptRoot -Parent
$CiaoWork = if ($WorkDir) { [IO.Path]::GetFullPath($WorkDir) } else { Join-Path $CiaoRoot 'work' }
$CiaoDist = Join-Path $CiaoRoot 'dist'
New-Item -ItemType Directory -Force $CiaoWork,$CiaoDist | Out-Null
$Bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
$Python = Join-Path $MsysRoot 'clang64\bin\python.exe'
if (!(Test-Path $Bash) -or !(Test-Path $Python)) { throw 'Use an MSYS2 CLANG64 installation with the packages listed in ciao/BUILDING.txt.' }
if (!(Test-Path $InnoCompiler)) { throw 'Inno Setup 6 is required to produce CiaoSetup.exe.' }
$WindowsPowerShell=Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
& $WindowsPowerShell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'direct_connection.ps1') -ValidateOnly
if ($LASTEXITCODE) { throw 'Direct connection helper validation failed.' }
& $WindowsPowerShell -NoProfile -STA -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'now_playing.ps1') -ValidateOnly
if ($LASTEXITCODE) { throw 'Now Playing helper validation failed.' }
& $WindowsPowerShell -NoProfile -STA -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'now_playing.ps1') -BuildExecutable (Join-Path $CiaoWork 'CiaoNowPlaying.exe')
if ($LASTEXITCODE) { throw 'Now Playing executable build failed.' }
$Vendor = Join-Path $PSScriptRoot 'vendor'
$Deps = Join-Path $CiaoWork 'deps-src'
$Prefix = Join-Path $CiaoWork 'deps-prefix'
New-Item -ItemType Directory -Force $Vendor,$Deps,$Prefix | Out-Null
$Inputs = Import-Csv (Join-Path $PSScriptRoot 'dependencies.csv')
foreach ($InputRow in $Inputs) {
    $Archive = Join-Path $Vendor ($InputRow.Name + '.tar.gz')
    if (!(Test-Path $Archive)) { Invoke-WebRequest -UseBasicParsing -Uri $InputRow.Url -OutFile $Archive }
    if ((Get-FileHash $Archive -Algorithm SHA256).Hash -ne $InputRow.SHA256) { throw "Source archive hash mismatch: $($InputRow.Name)" }
    $Source = Join-Path $Deps $InputRow.Name
    if (!(Test-Path $Source)) {
        New-Item -ItemType Directory $Source | Out-Null
        & tar -xf $Archive -C $Source --strip-components=1
        if ($LASTEXITCODE) { throw "Unable to extract $Archive" }
    }
}
[IO.File]::WriteAllText((Join-Path $Deps 'libplist\.tarball-version'),'2.8.1',[Text.UTF8Encoding]::new($false))
$env:MSYSTEM='CLANG64'
$BuildScript=(Join-Path $PSScriptRoot 'build.sh').Replace('\','/')
& $Bash -l $BuildScript $CiaoRoot.Replace('\','/') $CiaoWork.Replace('\','/') $Prefix.Replace('\','/') $(if($SkipDependencies){'skip'}else{'build'})
if ($LASTEXITCODE) { throw 'Ciao native build failed. See the compiler output.' }
Copy-Item -LiteralPath (Join-Path $CiaoWork 'CiaoNowPlaying.exe') -Destination (Join-Path $CiaoWork 'build\CiaoNowPlaying.exe') -Force
& $Python (Join-Path $PSScriptRoot 'package.py') $CiaoRoot $CiaoWork $MsysRoot $CiaoDist
if ($LASTEXITCODE) { throw 'Packaging validation failed.' }
$CiaoInnoArgs=@("/DStageDir=$CiaoWork\stage","/DOutputPath=$CiaoDist")
if($SigningCertificateThumbprint){
    if(!$SignToolPath){$SignToolPath=Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName}
    & (Join-Path $PSScriptRoot 'Sign.ps1') -Files (Join-Path $CiaoDist 'Ciao.exe') -CertificateThumbprint $SigningCertificateThumbprint -SignToolPath $SignToolPath
    Copy-Item -LiteralPath (Join-Path $CiaoDist 'Ciao.exe') -Destination (Join-Path $CiaoWork 'stage\Ciao.exe') -Force
    $CiaoSignCommand='$q'+$SignToolPath+'$q sign /sha1 '+$SigningCertificateThumbprint+' /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 /d Ciao $f'
    $CiaoInnoArgs+=@('/DCiaoSignEnabled',('/SCiaoSign='+$CiaoSignCommand))
}
& $InnoCompiler @CiaoInnoArgs (Join-Path $PSScriptRoot 'CiaoSetup.iss')
if ($LASTEXITCODE) { throw 'Inno Setup compilation failed.' }
if($SigningCertificateThumbprint){
    & $SignToolPath verify /pa (Join-Path $CiaoDist 'CiaoSetup.exe')
    if($LASTEXITCODE){throw 'Installer signature validation failed.'}
}
Get-FileHash (Join-Path $CiaoDist 'Ciao.exe'),(Join-Path $CiaoDist 'CiaoSetup.exe'),(Join-Path $CiaoDist 'Ciao-source.zip') -Algorithm SHA256
