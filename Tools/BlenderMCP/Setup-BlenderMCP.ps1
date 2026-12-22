<#
    Installs Blender Lab's official MCP server (https://projects.blender.org/lab/blender_mcp), so Claude can work in a
    running Blender. The server is registered as "blender-mcp" in <repo>/.mcp.json.

      1. clones blender_mcp at the given tag into build/blender_mcp,
      2. creates a Python environment in build/venv with the Python that ships with Blender,
      3. installs the server into it (editable, so the bundled Blender docs are read from the clone).
    Close Claude Code sessions that use the server before running this again: a running server locks its files.
    Run it again after upgrading Blender, since the environment uses Blender's own Python.

    This only installs the server. Blender also needs the "MCP" add-on, version matching -Tag, from the Blender Lab
    extension repository (https://www.blender.org/lab/mcp-server/), with its bridge server started.

    Requires: git and Blender 5.1+.
    Usage (from anywhere):  powershell -ExecutionPolicy Bypass -File Tools\BlenderMCP\Setup-BlenderMCP.ps1
#>
param(
    [string]$Tag = "v1.0.3",
    [string]$BlenderDir = "C:\Program Files\Blender Foundation\Blender 5.3"
)
$ErrorActionPreference = "Stop"
$WorkDir = Join-Path $PSScriptRoot "build"
$SourceDir = Join-Path $WorkDir "blender_mcp"
$VenvDir = Join-Path $WorkDir "venv"

if (-not (Get-Command git -ErrorAction SilentlyContinue)) { throw "'git' was not found on PATH." }
$python = Get-ChildItem (Join-Path $BlenderDir "*\python\bin\python.exe") -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $python) { throw "Blender's Python was not found in $BlenderDir. Pass the install folder with -BlenderDir." }

New-Item -ItemType Directory -Force $WorkDir | Out-Null
if (-not (Test-Path $SourceDir)) {
    git -c advice.detachedHead=false clone --quiet --depth 1 --branch $Tag https://projects.blender.org/lab/blender_mcp.git $SourceDir
    if ($LASTEXITCODE -ne 0) { throw "git clone of blender_mcp failed." }
} else {
    git -C $SourceDir fetch --quiet --depth 1 origin "refs/tags/$($Tag):refs/tags/$Tag"
    if ($LASTEXITCODE -ne 0) { throw "git fetch of $Tag failed." }
    git -C $SourceDir -c advice.detachedHead=false checkout --quiet $Tag
    if ($LASTEXITCODE -ne 0) { throw "git checkout of $Tag failed." }
}

& $python.FullName -m venv --clear $VenvDir
if ($LASTEXITCODE -ne 0) { throw "Creating the Python environment failed." }
& (Join-Path $VenvDir "Scripts\python.exe") -m pip install --quiet --disable-pip-version-check -e (Join-Path $SourceDir "mcp")
if ($LASTEXITCODE -ne 0) { throw "Installing the server failed." }

$exe = Join-Path $VenvDir "Scripts\blender-mcp.exe"
if (-not (Test-Path $exe)) { throw "blender-mcp.exe was not installed to $exe." }
Write-Host "Installed: $exe"
