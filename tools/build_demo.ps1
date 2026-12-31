<#
.SYNOPSIS
Makes the demo: one ZIP to send to people, with the levels of demo/demo.json.

.DESCRIPTION
Edit the list in the developer tools' Demo tab. The levels are taken from the
Maker as they are saved on this computer.

    powershell -ExecutionPolicy Bypass -File tools\build_demo.ps1
#>
[CmdletBinding()]
param(
    # Where the ZIP goes.
    [string]$OutputDirectory
)

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $root "out\demo-package" }

function Invoke-Checked([string]$What, [scriptblock]$Command) {
    Write-Host "== $What"
    & $Command
    if ($LASTEXITCODE -ne 0) { throw "$What failed (exit code $LASTEXITCODE)." }
}

# The compiler's environment, unless this is a developer prompt already.
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "Visual Studio with the C++ tools is needed to build the demo." }
    $studio = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $studio) { throw "Visual Studio has no C++ tools installed." }
    cmd /c "`"$studio\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        $name, $value = $_ -split "=", 2
        if ($name -and $value) { Set-Item -LiteralPath "Env:$name" -Value $value }
    }
}

Push-Location $root
try {
    Invoke-Checked "Configuring" { cmake --preset demo }
    Invoke-Checked "Building the game and its content" { cmake --build --preset demo }
    Invoke-Checked "Packing" { cpack --preset demo }
    $made = Join-Path $root "out\demo\Sokoban 3D Demo.zip"
    New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
    $zip = Join-Path $OutputDirectory "Sokoban 3D Demo $(Get-Date -Format yyyy-MM-dd).zip"
    Move-Item -LiteralPath $made -Destination $zip -Force
    Write-Host ""
    Write-Host ("The demo is ready ({0:N0} MB): {1}" -f ((Get-Item -LiteralPath $zip).Length / 1MB), $zip)
} finally {
    Pop-Location
}
