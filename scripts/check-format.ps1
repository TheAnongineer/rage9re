[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$repository = Split-Path -Parent $PSScriptRoot
$formatter = Get-Command clang-format.exe -ErrorAction SilentlyContinue
if (-not $formatter) {
    throw "clang-format was not found. Install clang-format 18.1.8 or newer."
}

$files = Get-ChildItem -LiteralPath (Join-Path $repository "src") -Recurse -File |
    Where-Object { $_.Extension -in @(".h", ".cc") } |
    Select-Object -ExpandProperty FullName
if (-not $files) {
    throw "No C++ source files were found."
}

& $formatter.Source --dry-run --Werror -style=file $files
if ($LASTEXITCODE -ne 0) {
    throw "Formatting violations were found. Run scripts/format.ps1."
}

