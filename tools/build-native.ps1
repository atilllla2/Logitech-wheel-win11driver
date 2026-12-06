param()
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $installation) { throw 'MSVC x86/x64 was not found' }
$installation = ($installation | Select-Object -First 1).Trim()
$cmake = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ctest = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe'
foreach ($architecture in @('x64', 'Win32')) {
    $build = Join-Path $projectRoot "build\native-$architecture"
    & $cmake -S $projectRoot -B $build -G 'Visual Studio 17 2022' -A $architecture "-DCMAKE_GENERATOR_INSTANCE=$installation"
    if ($LASTEXITCODE -ne 0) { throw "Configure failed: $architecture" }
    & $cmake --build $build --config Release
    if ($LASTEXITCODE -ne 0) { throw "Build failed: $architecture" }
    & $ctest --test-dir $build -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Tests failed: $architecture" }
}
Write-Output 'Native x64/x86 driver builds and tests passed. No driver registration was changed.'
