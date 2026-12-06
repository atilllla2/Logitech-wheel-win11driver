param(
    [string]$Plan = (Join-Path (Split-Path -Parent $PSScriptRoot) 'artifacts\forza-fix\plan.json'),
    [switch]$Restore
)
$ErrorActionPreference = 'Stop'
if(Get-Process -Name ForzaHorizon5 -ErrorAction SilentlyContinue) { throw 'Close Forza Horizon 5 first' }
$planData = Get-Content -LiteralPath $Plan -Raw | ConvertFrom-Json
if($planData.schema -ne 1 -or $planData.device -ne '0x046dc294') { throw 'Unexpected compatibility plan' }
$target = [IO.Path]::GetFullPath($planData.source)
if([IO.Path]::GetFileName($target) -ne 'inputmappingprofiles.zip') { throw 'Unexpected target archive name' }
foreach($entry in @(
    @($planData.backup,$planData.original_sha256),
    @($planData.patched,$planData.patched_sha256)
)) {
    if((Get-FileHash -LiteralPath $entry[0] -Algorithm SHA256).Hash -ne $entry[1]) { throw 'Prepared archive/backup hash mismatch' }
}
$current = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
$expected = if($Restore){$planData.patched_sha256}else{$planData.original_sha256}
$desired = if($Restore){$planData.original_sha256}else{$planData.patched_sha256}
if($current -eq $desired) { Write-Output 'The requested profile archive is already installed.'; return }
if($current -ne $expected) { throw 'The game archive changed since preparation. Refusing to overwrite an update or another modification.' }
$source = if($Restore){$planData.backup}else{$planData.patched}
try {
    Copy-Item -LiteralPath $source -Destination $target -Force
    if((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ne $desired) { throw 'Installed archive verification failed' }
} catch {
    if(-not $Restore) { Copy-Item -LiteralPath $planData.backup -Destination $target -Force }
    throw
}
[pscustomobject]@{
    applied_at=[DateTimeOffset]::Now.ToString('o'); restored=[bool]$Restore
    target=$target; sha256=$desired
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path (Split-Path -Parent $Plan) 'last-application.json') -Encoding utf8
Write-Output $(if($Restore){'Original FH5 input profile archive restored.'}else{'Formula Force EX profile extension installed and hash-verified. Existing profiles retained.'})
