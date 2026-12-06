[CmdletBinding()]
param([ValidateSet('Install','Uninstall','Status','Plan')][string]$Action='Status')
$ErrorActionPreference='Stop'
& (Join-Path $PSScriptRoot 'Register-Driver.ps1') -Action $Action -Model G27 -PackageRoot $PSScriptRoot
