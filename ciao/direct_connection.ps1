# SPDX-License-Identifier: GPL-3.0-or-later
# Windows PowerShell 5.1 provides the built-in .NET Framework WinRT projection.
[CmdletBinding()]
param([int]$ParentProcessId=0, [switch]$Probe, [switch]$ValidateOnly, [ValidateRange(1,30)][int]$SmokeSeconds=5, [switch]$Smoke)
$ErrorActionPreference='Stop'
try {
    if ($PSVersionTable.PSEdition -eq 'Core') { throw 'Run this helper with Windows PowerShell 5.1, not PowerShell 7.' }
    Add-Type -AssemblyName System.Runtime.WindowsRuntime,Microsoft.CSharp,System.Windows.Forms
    [Windows.Devices.WiFiDirect.WiFiDirectAdvertisementPublisher,Windows.Devices,ContentType=WindowsRuntime] | Out-Null
    $parameters=New-Object System.CodeDom.Compiler.CompilerParameters
    $parameters.GenerateInMemory=$true
    $parameters.TreatWarningsAsErrors=$true
    $parameters.CompilerOptions='/optimize+'
    $references=@('System.dll','System.Core.dll','System.Drawing.dll','System.Windows.Forms.dll','Microsoft.CSharp.dll','System.Security.dll','System.ServiceProcess.dll',
        "$env:SystemRoot\System32\WinMetadata\Windows.Devices.winmd",
        "$env:SystemRoot\System32\WinMetadata\Windows.Foundation.winmd",
        "$env:SystemRoot\System32\WinMetadata\Windows.Security.winmd",
        "$env:SystemRoot\System32\WinMetadata\Windows.Networking.winmd")
    foreach ($name in @('System.Runtime','System.Threading.Tasks','System.Runtime.InteropServices.WindowsRuntime','System.Runtime.WindowsRuntime')) {
        $assembly=[Reflection.Assembly]::LoadWithPartialName($name)
        if (!$assembly) { throw "Windows component missing: $name" }
        $references+=$assembly.Location
    }
    foreach ($reference in $references) { [void]$parameters.ReferencedAssemblies.Add($reference) }
    $provider=New-Object Microsoft.CSharp.CSharpCodeProvider
    try { $result=$provider.CompileAssemblyFromSource($parameters,@([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'direct_connection.cs')),[IO.File]::ReadAllText((Join-Path $PSScriptRoot 'wifi_qr_code.cs')))) }
    finally { $provider.Dispose() }
    if ($result.Errors.HasErrors) { throw (($result.Errors | ForEach-Object { $_.ToString() }) -join "`n") }
    [void]$result.CompiledAssembly
    if ($ValidateOnly) { [CiaoDirect.Program]::Validate(); exit 0 }
    if ($Probe) { [CiaoDirect.Program]::Probe(); exit 0 }
    if ($Smoke) { [CiaoDirect.Program]::Smoke($SmokeSeconds); exit 0 }
    $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
    $principal=New-Object Security.Principal.WindowsPrincipal($identity)
    if (!$principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Open Connect without a router from Ciao and allow the Windows prompt. Administrator access is needed for a firewall rule limited to this local connection.'
    }
    $receiver=Join-Path $PSScriptRoot 'Ciao.exe'
    if (!(Test-Path -LiteralPath $receiver -PathType Leaf)) { throw 'Keep this helper beside Ciao.exe.' }
    [CiaoDirect.Program]::Run($receiver,$ParentProcessId,$identity.User.Value)
} catch {
    if ($Probe -or $Smoke -or $ValidateOnly) { Write-Error $_; exit 1 }
    $failure=$_.Exception.GetBaseException()
    $message=switch ($failure.HResult) {
        -2147023143 { 'A Windows service is unavailable (0x800706D9). Check Windows Defender Firewall and the RPC services in Services (services.msc).' }
        default {
            if ($failure.Message -match '^(Open Connect|Keep this helper)') { $failure.Message }
            elseif ('CiaoDirect.Program' -as [type]) { [CiaoDirect.Program]::DescribeLaunchError($failure) }
            else { 'Ciao could not load its direct connection helper. Reinstall Ciao if the error continues. (0x{0:X8})' -f $failure.HResult }
        }
    }
    [void][Windows.Forms.MessageBox]::Show($message,'Ciao direct connection','OK','Error')
    exit 1
}
