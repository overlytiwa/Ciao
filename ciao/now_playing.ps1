# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param([int]$ParentProcessId=0,[string]$Channel,[switch]$ValidateOnly,[switch]$ProbeSystemMedia,[switch]$ProbeAirPlayBackground,[switch]$ShowSettings,[string]$BuildExecutable)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Windows.Forms
try {
    if($PSVersionTable.PSEdition -eq 'Core') { throw 'Use Windows PowerShell 5.1.' }
    Add-Type -AssemblyName System.Runtime.WindowsRuntime,Microsoft.CSharp
    $parameters=New-Object System.CodeDom.Compiler.CompilerParameters
    $parameters.GenerateInMemory=$true
    $parameters.TreatWarningsAsErrors=$true
    $parameters.CompilerOptions='/optimize+'
    if($BuildExecutable) {
        $parameters.GenerateExecutable=$true
        $parameters.GenerateInMemory=$false
        $parameters.OutputAssembly=$BuildExecutable
        $icon=Join-Path $PSScriptRoot 'assets\Ciao.ico'
        $parameters.CompilerOptions='/optimize+ /target:winexe /win32icon:"'+$icon+'"'
    }
    $references=@('System.dll','System.Core.dll','System.Drawing.dll','System.Windows.Forms.dll','System.Runtime.Serialization.dll','System.Security.dll','System.Xml.dll')
    $references+=@(Get-ChildItem -LiteralPath "$env:SystemRoot\System32\WinMetadata" -Filter '*.winmd' | ForEach-Object FullName)
    foreach($name in @('System.Runtime','System.Threading.Tasks','System.Runtime.InteropServices.WindowsRuntime','System.Runtime.WindowsRuntime')) {
        $assembly=[Reflection.Assembly]::LoadWithPartialName($name)
        if(!$assembly) { throw "Windows component missing: $name" }
        $references+=$assembly.Location
    }
    foreach($reference in $references) { [void]$parameters.ReferencedAssemblies.Add($reference) }
    $provider=New-Object Microsoft.CSharp.CSharpCodeProvider
    try { $result=$provider.CompileAssemblyFromSource($parameters,[IO.File]::ReadAllText((Join-Path $PSScriptRoot 'now_playing.cs'))) }
    finally { $provider.Dispose() }
    if($result.Errors.Count) { throw (($result.Errors | ForEach-Object { $_.ToString() }) -join "`n") }
    if($BuildExecutable) { exit 0 }
    [void]$result.CompiledAssembly
    if($ValidateOnly) { [CiaoNowPlaying.Program]::Validate(); exit 0 }
    if($ProbeSystemMedia) { [CiaoNowPlaying.Program]::ProbeSystemMedia((Join-Path $PSScriptRoot 'CiaoNowPlaying.exe')); exit 0 }
    if($ProbeAirPlayBackground) { [CiaoNowPlaying.Program]::ProbeAirPlayBackground((Join-Path $PSScriptRoot 'CiaoNowPlaying.exe')); exit 0 }
    if($ParentProcessId -le 0 -or $Channel -notmatch '^Local\\Ciao\.NowPlaying\.\{[0-9A-Fa-f-]{36}\}$') {
        throw 'Open Now Playing from the Ciao tray menu.'
    }
    [CiaoNowPlaying.Program]::Run($ParentProcessId,$Channel,$ShowSettings.IsPresent)
} catch {
    if($ValidateOnly -or $ProbeSystemMedia -or $ProbeAirPlayBackground -or $BuildExecutable) { Write-Error $_; exit 1 }
    if($ShowSettings) {
        [void][Windows.Forms.MessageBox]::Show('Ciao could not open Playback settings. Try reinstalling Ciao if it keeps happening.',
            'Ciao Playback Settings','OK','Error')
    }
    exit 1
}
