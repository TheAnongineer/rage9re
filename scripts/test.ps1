[CmdletBinding()]
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$repository = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $repository "build\$($Configuration.ToLowerInvariant())"
if (-not (Test-Path -LiteralPath $buildDirectory)) {
    throw "Build directory not found. Run scripts/build.ps1 first."
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$ctest = $null
if (Test-Path -LiteralPath $vswhere) {
    $installation = & $vswhere -latest -products * `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -property installationPath
    if ($installation) {
        $ctest = Join-Path $installation `
            "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"
    }
}
if (-not $ctest -or -not (Test-Path -LiteralPath $ctest)) {
    $ctestCommand = Get-Command ctest.exe -ErrorAction SilentlyContinue
    if (-not $ctestCommand) {
        throw "CTest was not found."
    }
    $ctest = $ctestCommand.Source
}

& $ctest --test-dir $buildDirectory --output-on-failure
if ($LASTEXITCODE -ne 0) {
    throw "Tests failed."
}

