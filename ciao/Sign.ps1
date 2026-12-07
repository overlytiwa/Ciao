# SPDX-License-Identifier: GPL-3.0-or-later
[CmdletBinding()]
param(
 [Parameter(Mandatory=$true)][string[]]$Files,
 [Parameter(Mandatory=$true)][ValidatePattern('^[0-9A-Fa-f]{40}$')][string]$CertificateThumbprint,
 [string]$SignToolPath='',
 [string]$TimestampUrl='http://timestamp.digicert.com'
)
$ErrorActionPreference='Stop'
$CiaoCertificate=Get-Item -LiteralPath ('Cert:\CurrentUser\My\'+$CertificateThumbprint)
if(!$CiaoCertificate.HasPrivateKey -or $CiaoCertificate.NotAfter -le (Get-Date)){throw 'A current code-signing certificate with its private key is required.'}
if(!$SignToolPath){
 $SignToolPath=Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if(!$SignToolPath -or !(Test-Path -LiteralPath $SignToolPath)){throw 'Install the Windows SDK Signing Tools or pass -SignToolPath.'}
foreach($CiaoFile in $Files){
 & $SignToolPath sign /sha1 $CertificateThumbprint /fd SHA256 /tr $TimestampUrl /td SHA256 /d Ciao $CiaoFile
 if($LASTEXITCODE){throw "Signing failed: $CiaoFile"}
 & $SignToolPath verify /pa $CiaoFile
 if($LASTEXITCODE){throw "Trusted signature validation failed: $CiaoFile"}
}
