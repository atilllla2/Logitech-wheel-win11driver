param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'Visual Studio Installer / vswhere was not found. Finish installing Build Tools first.'
}
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $installation) {
    throw 'No complete Visual Studio installation with MSVC x86/x64 was found.'
}
$installation = ($installation | Select-Object -First 1).Trim()
$cmake = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ctest = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
if (-not (Test-Path -LiteralPath $cmake) -or -not (Test-Path -LiteralPath $ctest)) {
    throw 'The C++ CMake tools component is missing.'
}
$source = Join-Path $PSScriptRoot 'devcheck'
$results = @()
foreach ($architecture in @('x64', 'Win32')) {
    $build = Join-Path $projectRoot "build\devcheck-$architecture"
    & $cmake -S $source -B $build -G 'Visual Studio 17 2022' -A $architecture "-DCMAKE_GENERATOR_INSTANCE=$installation"
    if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed for $architecture" }
    & $cmake --build $build --config Release
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $architecture" }
    & $ctest --test-dir $build -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "SDK/runtime check failed for $architecture" }
    $results += [pscustomobject]@{ architecture = $architecture; passed = $true }
}
$artifacts = Join-Path $projectRoot 'artifacts'
New-Item -ItemType Directory -Path $artifacts -Force | Out-Null
[pscustomobject]@{
    installation = $installation
    checked_at = [DateTimeOffset]::Now.ToString('o')
    checks = $results
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $artifacts 'development-environment.json') -Encoding utf8
Write-Output 'MSVC, Windows SDK, HID and DirectInput checks passed for x64 and x86.'
