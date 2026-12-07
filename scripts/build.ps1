[CmdletBinding()]
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$Fresh,
    [string]$PackageDirectory = ""
)

$ErrorActionPreference = "Stop"
$repository = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $repository "build\$($Configuration.ToLowerInvariant())"

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw "Visual Studio Installer's vswhere.exe was not found."
}

$installation = & $vswhere -latest -products * `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
    -property installationPath
if (-not $installation) {
    throw "Visual C++ Build Tools are not installed."
}

$developerCommandPrompt = Join-Path $installation "Common7\Tools\VsDevCmd.bat"
if (-not (Test-Path -LiteralPath $developerCommandPrompt)) {
    throw "Visual Studio's developer command environment was not found."
}

$environment = & $env:ComSpec /d /s /c `
    "`"$developerCommandPrompt`" -arch=x64 -host_arch=x64 -no_logo >nul && set"
foreach ($line in $environment) {
    $separator = $line.IndexOf("=")
    if ($separator -le 0) {
        continue
    }
    $name = $line.Substring(0, $separator)
    $value = $line.Substring($separator + 1)
    Set-Item -Path "Env:$name" -Value $value
}

$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if ($cmakeCommand) {
    $cmake = $cmakeCommand.Source
} else {
    $cmake = Join-Path $installation `
        "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
}
if (-not (Test-Path -LiteralPath $cmake)) {
    throw "CMake was not found."
}

$ninjaCommand = Get-Command ninja.exe -ErrorAction SilentlyContinue
if ($ninjaCommand) {
    $ninja = $ninjaCommand.Source
} else {
    $ninja = Join-Path $installation `
        "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
    if (-not (Test-Path -LiteralPath $ninja)) {
        throw "Ninja was not found."
    }
    $env:PATH = "$(Split-Path -Parent $ninja);$env:PATH"
}

$configureArguments = @(
    "-S", $repository,
    "-B", $buildDirectory,
    "-G", "Ninja",
    "-DCMAKE_BUILD_TYPE=$Configuration",
    "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
)
if ($Fresh) {
    $configureArguments += "--fresh"
}
if ($PackageDirectory) {
    $resolvedPackage = (Resolve-Path -LiteralPath $PackageDirectory).Path
    $configureArguments += "-DRAGE9RE_PACKAGE_DIR=$resolvedPackage"
}

& $cmake @configureArguments
if ($LASTEXITCODE -ne 0) {
    throw "CMake configuration failed."
}

& $cmake --build $buildDirectory --target rage9re --parallel
if ($LASTEXITCODE -ne 0) {
    throw "Build failed."
}

Write-Host "Built $(Join-Path $buildDirectory 'rage9re.exe')"

