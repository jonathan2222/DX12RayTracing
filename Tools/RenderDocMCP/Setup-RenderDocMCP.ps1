<#
    Builds the renderdoc-mcp server (https://github.com/JiaboLi-GitHub/renderdoc-mcp) and registers it for
    Claude Code in <repo>/.mcp.json, so Claude can open and inspect RenderDoc captures (.rdc).

    The project has no prebuilt Windows binary (v0.3.1 ships source only), so this script follows the
    project's own release workflow (.github/workflows/release.yml):
      1. clones renderdoc-mcp at the given tag,
      2. clones the RenderDoc source at the version renderdoc-mcp asks for (renderdoc-version.txt),
      3. builds RenderDoc (renderdoc.dll + renderdoc.lib) with MSBuild, configuration Development,
      4. builds renderdoc-mcp with CMake and installs it, with the matching renderdoc.dll, to build/install/bin,
      5. checks that the server answers an MCP initialize request,
      6. writes .mcp.json in the repository root pointing at the installed renderdoc-mcp.exe.
    Steps that are already done (RenderDoc built, sources cloned) are skipped when the script runs again.

    Requires: git, Visual Studio 2022 or 2026 (C++; its bundled CMake is used when cmake is not on PATH), and RenderDoc v1.43+ installed to take captures.
    Usage (from anywhere):  powershell -ExecutionPolicy Bypass -File Tools\RenderDocMCP\Setup-RenderDocMCP.ps1
#>
param(
    [string]$Tag = "v0.3.1",
    # RenderDoc version to build against. Captures can only be opened by the same or a newer RenderDoc, so by default
    # this is the installed RenderDoc (the one the engine injects with -injectRenderDoc). Falls back to the version
    # renderdoc-mcp pins in renderdoc-version.txt when RenderDoc is not installed.
    [string]$RenderDocVersion = "",
    [string]$WorkDir = (Join-Path $PSScriptRoot "build")
)
$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path

function Require-Tool($name) {
    if (-not (Get-Command $name -ErrorAction SilentlyContinue)) { throw "'$name' was not found on PATH. Install it and run the script again." }
}
Require-Tool git

# Visual Studio: MSBuild, the C++ toolset matching its version, and its bundled CMake.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) { throw "vswhere.exe was not found. Install Visual Studio 2022 or 2026 with the C++ workload." }
$vsPath = & $vswhere -latest -requires Microsoft.Component.MSBuild -property installationPath
$vsMajor = (& $vswhere -latest -requires Microsoft.Component.MSBuild -property installationVersion).Split('.')[0]
$msbuild = & $vswhere -latest -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
if (-not $msbuild) { throw "MSBuild.exe was not found. Install Visual Studio 2022 or 2026 with the C++ workload." }
$toolsets = @{ "17" = "v143"; "18" = "v145" }
$PlatformToolset = $toolsets[$vsMajor]
if (-not $PlatformToolset) { throw "Visual Studio $vsMajor is not supported. Add its platform toolset to `$toolsets in this script." }

# Use the CMake that ships with Visual Studio when none is on PATH.
if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    $vsCmake = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
    if (Test-Path (Join-Path $vsCmake "cmake.exe")) { $env:PATH = "$vsCmake;$env:PATH" }
}
Require-Tool cmake

New-Item -ItemType Directory -Force $WorkDir | Out-Null
$McpDir = Join-Path $WorkDir "renderdoc-mcp"

if (-not (Test-Path $McpDir)) {
    Write-Host "Cloning renderdoc-mcp $Tag..."
    git clone --depth 1 --branch $Tag https://github.com/JiaboLi-GitHub/renderdoc-mcp.git $McpDir
    if ($LASTEXITCODE -ne 0) { throw "git clone of renderdoc-mcp failed." }
}

# ---------------------------------------------------------------- Patch: protocol version negotiation ----------------------------------------------------------------
# renderdoc-mcp v0.3.1 rejects any client whose MCP protocol version is not exactly 2025-03-26, so newer clients
# (Claude Code asks for 2025-11-25) fail with "Unsupported protocol version". The MCP spec says the server should
# instead answer with the version it supports and let the client decide. This rewrites the check to do that.
$serverSource = Join-Path $McpDir "src\mcp\mcp_server.cpp"
$source = [System.IO.File]::ReadAllText($serverSource)
$strictCheck = [regex]'(?s)if \(params\.contains\("protocolVersion"\)\) \{\s*std::string clientVersion = params\["protocolVersion"\]\.get<std::string>\(\);\s*if \(clientVersion != kSupportedProtocolVersion\) \{.*?\}\s*\}'
if ($strictCheck.IsMatch($source)) {
    $negotiation = '// Patched by Setup-RenderDocMCP.ps1: answer with our version and let the client decide (MCP version negotiation).' + "`n" +
                   '    (void)params;'
    $source = $strictCheck.Replace($source, $negotiation, 1)
    [System.IO.File]::WriteAllText($serverSource, $source, (New-Object System.Text.UTF8Encoding $false))
    Write-Host "Patched $serverSource to negotiate the MCP protocol version."
} elseif ($source -notmatch 'Patched by Setup-RenderDocMCP.ps1') {
    Write-Warning "Could not find the protocol version check in $serverSource. If clients fail with 'Unsupported protocol version', patch it by hand."
}

# ---------------------------------------------------------------- Patch: constant buffer contents ----------------------------------------------------------------
# renderdoc-mcp v0.3.1 asks RenderDoc for constant buffer contents without saying which buffer is bound
# (ResourceId() / 0 / 0). RenderDoc does not look the buffer up itself, so every buffer backed cbuffer reads as zeros.
# This passes the buffer bound at the event, found through the event's descriptor accesses.
$cbufferSource = Join-Path $McpDir "src\core\cbuffer.cpp"
$source = [System.IO.File]::ReadAllText($cbufferSource)
$emptyBuffer = 'entryPoint, cbufferIndex,' + "`n" + '        ::ResourceId(), 0, 0);'
$sourceLF = $source -replace "`r`n", "`n"
if ($sourceLF.Contains($emptyBuffer)) {
    # Uses GetDescriptorAccess/GetDescriptors (virtual, so they work across the DLL boundary). PipeState helpers such
    # as GetConstantBlock are not exported from renderdoc.dll.
    $boundBuffer = @'
entryPoint, cbufferIndex,
        boundBuffer, boundOffset, boundSize);
'@
    $lookup = @'
    // Patched by Setup-RenderDocMCP.ps1: find the buffer bound to this constant block. RenderDoc does not resolve
    // it when given ResourceId(), so without this every buffer backed constant buffer reads as zeros.
    ::ResourceId boundBuffer;
    uint64_t boundOffset = 0, boundSize = 0;
    for (const ::DescriptorAccess& access : ctrl->GetDescriptorAccess()) {
        if (access.stage != rdcStage || access.type != ::DescriptorType::ConstantBuffer || access.index != cbufferIndex)
            continue;
        rdcarray<::DescriptorRange> ranges;
        ranges.push_back(::DescriptorRange(access));
        rdcarray<::Descriptor> descriptors = ctrl->GetDescriptors(access.descriptorStore, ranges);
        if (!descriptors.empty()) {
            boundBuffer = descriptors[0].resource;
            boundOffset = descriptors[0].byteOffset;
            boundSize = descriptors[0].byteSize;
        }
        break;
    }

    rdcarray<::ShaderVariable> vars = ctrl->GetCBufferVariableContents(
'@
    $boundBuffer = $boundBuffer -replace "`r`n", "`n"
    $lookup = $lookup -replace "`r`n", "`n"
    $sourceLF = $sourceLF.Replace("    rdcarray<::ShaderVariable> vars = ctrl->GetCBufferVariableContents(`n", $lookup)
    $sourceLF = $sourceLF.Replace($emptyBuffer, $boundBuffer)
    [System.IO.File]::WriteAllText($cbufferSource, $sourceLF, (New-Object System.Text.UTF8Encoding $false))
    Write-Host "Patched $cbufferSource to read the bound constant buffer."
} elseif ($source -notmatch 'Patched by Setup-RenderDocMCP.ps1') {
    Write-Warning "Could not find the constant buffer read in $cbufferSource. Constant buffer contents may read as zeros."
}

# ---------------------------------------------------------------- Patch: swap chain PNG export ----------------------------------------------------------------
# renderdoc-mcp v0.3.1 exports textures to PNG with their alpha. Swap chain buffers often have alpha 0 (it is ignored at
# present), so the PNG is fully transparent and viewers show it as plain white. RenderDoc's AlphaMapping::Discard only
# applies to BMP and JPG, so the saved PNG of a swap chain buffer is rewritten without alpha. Also reports the PNG's
# size (byteSize was always 0 for render target and texture exports).
$exportSource = Join-Path $McpDir "src\core\export.cpp"
$source = [System.IO.File]::ReadAllText($exportSource)
$sourceLF = $source -replace "`r`n", "`n"
$anchors = @(
    "#include <renderdoc_replay.h>`n",
    "} // namespace`n`n",
    "    // Retrieve texture dimensions.`n",
    "    result.resourceId  = toResourceId(rtResourceId);`n",
    "    ExportResult result;`n    result.outputPath = outputPath;`n",
    "    result.layer      = layer;`n"
)
$allFound = ($anchors | Where-Object { -not $sourceLF.Contains($_) }).Count -eq 0
if ($sourceLF -notmatch 'Patched by Setup-RenderDocMCP.ps1' -and $allFound) {
    $helper = @'
// Patched by Setup-RenderDocMCP.ps1: swap chain buffers often have alpha 0, which is ignored at present. A PNG that
// keeps it is fully transparent and viewers show it as white, so swap chain exports are rewritten as RGB.
bool isSwapBuffer(IReplayController* ctrl, ::ResourceId id) {
    for (const auto& tex : ctrl->GetTextures())
        if (tex.resourceId == id)
            return bool(tex.creationFlags & TextureCategory::SwapBuffer);
    return false;
}

void dropAlpha(const std::string& path) {
    int w = 0, h = 0, comps = 0;
    unsigned char* rgb = stbi_load(path.c_str(), &w, &h, &comps, 3);
    if (!rgb)
        return;
    stbi_write_png(path.c_str(), w, h, 3, rgb, w * 3);
    stbi_image_free(rgb);
}

} // namespace

'@ -replace "`r`n", "`n"
    $sourceLF = $sourceLF.Replace($anchors[0], $anchors[0] + "#include `"stb_image.h`"`n#include `"stb_image_write.h`"`n")
    # The end of the file's anonymous namespace; the file's last line is "} // namespace renderdoc::core".
    $sourceLF = $sourceLF.Replace($anchors[1], $helper + "`n")
    $sourceLF = $sourceLF.Replace($anchors[2], "    if (isSwapBuffer(ctrl, rtResourceId))`n        dropAlpha(outputPath);`n`n" + $anchors[2])
    $sourceLF = $sourceLF.Replace($anchors[3], $anchors[3] + "    result.byteSize    = static_cast<uint64_t>(fs::file_size(outputPath));`n")
    $sourceLF = $sourceLF.Replace($anchors[4], "    if (isSwapBuffer(ctrl, rdcId))`n        dropAlpha(outputPath);`n`n" + $anchors[4])
    $sourceLF = $sourceLF.Replace($anchors[5], $anchors[5] + "    result.byteSize   = static_cast<uint64_t>(fs::file_size(outputPath));`n")
    [System.IO.File]::WriteAllText($exportSource, $sourceLF, (New-Object System.Text.UTF8Encoding $false))
    Write-Host "Patched $exportSource to export swap chain buffers without alpha."
} elseif ($sourceLF -notmatch 'Patched by Setup-RenderDocMCP.ps1') {
    Write-Warning "Could not find the PNG export in $exportSource. Swap chain exports may come out white."
}

$rdVersionFile = Join-Path $McpDir "renderdoc-version.txt"
$pinnedVersion = if (Test-Path $rdVersionFile) { (Get-Content $rdVersionFile -Raw).Trim() } else { "v1.43" }
$installedDll = "C:\Program Files\RenderDoc\renderdoc.dll"
$rdVersion = $RenderDocVersion
if (-not $rdVersion -and (Test-Path $installedDll)) {
    $v = (Get-Item $installedDll).VersionInfo.FileVersion -split '\.'
    $rdVersion = "v$($v[0]).$($v[1])"
    Write-Host "Found installed RenderDoc $rdVersion. Building against it so its captures can be opened."
}
if (-not $rdVersion) { $rdVersion = $pinnedVersion }
if ($rdVersion -ne $pinnedVersion) {
    Write-Warning "renderdoc-mcp $Tag is tested with RenderDoc $pinnedVersion, building with $rdVersion. Use -RenderDocVersion $pinnedVersion if the build fails."
}
$RdDir = Join-Path $WorkDir "renderdoc-$rdVersion"

if (-not (Test-Path $RdDir)) {
    Write-Host "Cloning RenderDoc source ($rdVersion)..."
    git clone --depth 1 --branch $rdVersion https://github.com/baldurk/renderdoc.git $RdDir
    if ($LASTEXITCODE -ne 0) { throw "git clone of RenderDoc ($rdVersion) failed. Check renderdoc-version.txt in $McpDir." }
}

# ---------------------------------------------------------------- Build RenderDoc ----------------------------------------------------------------
# renderdoc-mcp links against renderdoc.lib, which only exists after building RenderDoc itself.
$RdBuildDir = Join-Path $RdDir "x64\Development"
if (-not (Test-Path (Join-Path $RdBuildDir "renderdoc.lib"))) {
    Write-Host "Building RenderDoc $rdVersion (Development, x64). This takes several minutes..."
    $projects = @(
        "renderdoc\3rdparty\breakpad\client\windows\common.vcxproj",
        "renderdoc\3rdparty\breakpad\client\windows\crash_generation\crash_generation_client.vcxproj",
        "renderdoc\3rdparty\breakpad\client\windows\handler\exception_handler.vcxproj",
        "renderdoc\renderdoc.vcxproj"
    )
    foreach ($project in $projects) {
        Write-Host "  $project"
        & $msbuild (Join-Path $RdDir $project) /p:Configuration=Development /p:Platform=x64 /p:PlatformToolset=$PlatformToolset "/p:SolutionDir=$RdDir\" /m /nologo /v:minimal
        if ($LASTEXITCODE -ne 0) { throw "MSBuild failed for $project." }
    }
}
if (-not (Test-Path (Join-Path $RdBuildDir "renderdoc.lib"))) { throw "RenderDoc was built but renderdoc.lib is missing in $RdBuildDir." }
Write-Host "RenderDoc library: $RdBuildDir\renderdoc.lib"

# ---------------------------------------------------------------- Build renderdoc-mcp ----------------------------------------------------------------
Write-Host "Building renderdoc-mcp..."
# One CMake build folder per RenderDoc version: the CMake cache remembers RenderDoc paths.
$McpBuildDir = Join-Path $McpDir "build-$rdVersion"
$InstallDir = Join-Path $WorkDir "install"
# -DRENDERDOC_LIB clears a 'not found' result cached by an earlier run.
cmake -S $McpDir -B $McpBuildDir -DRENDERDOC_DIR="$RdDir" -DRENDERDOC_BUILD_DIR="$RdBuildDir" -DRENDERDOC_LIB="$RdBuildDir\renderdoc.lib"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed. See $McpDir\README.md for build requirements." }
cmake --build $McpBuildDir --config Release --target renderdoc-mcp renderdoc-cli
if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }
# Claude Code may be running the server right now. A running exe cannot be overwritten, but it can be renamed,
# so the old one is moved aside. The running server keeps working; reconnect it (/mcp) to use the new one.
$installedExe = Join-Path $InstallDir "bin\renderdoc-mcp.exe"
if (Test-Path $installedExe) {
    Get-ChildItem (Join-Path $InstallDir "bin") -Filter "renderdoc-mcp.exe.old*" | Remove-Item -Force -ErrorAction SilentlyContinue
    Rename-Item $installedExe ("renderdoc-mcp.exe.old-" + (Get-Date -Format "yyyyMMddHHmmss"))
}
cmake --install $McpBuildDir --config Release --prefix $InstallDir
if ($LASTEXITCODE -ne 0) { throw "CMake install failed." }

# The server loads RenderDoc from its own folder; these are RenderDoc's runtime dependencies.
$binDir = Join-Path $InstallDir "bin"
foreach ($file in @("renderdoc.dll", "renderdoc.json", "d3dcompiler_47.dll", "dbghelp.dll", "symsrv.dll", "symsrv.yes")) {
    $source = Join-Path $RdBuildDir $file
    $target = Join-Path $binDir $file
    if (Test-Path $source) {
        # Skip unchanged files: a running server keeps renderdoc.dll loaded and locked.
        $same = (Test-Path $target) -and ((Get-FileHash $source).Hash -eq (Get-FileHash $target).Hash)
        if (-not $same) { Copy-Item -Force $source $binDir }
    }
    elseif ($file -eq "renderdoc.dll") { throw "renderdoc.dll is missing in $RdBuildDir." }
    else { Write-Warning "$file was not found in $RdBuildDir; continuing without it." }
}

$exe = Get-Item (Join-Path $binDir "renderdoc-mcp.exe") -ErrorAction SilentlyContinue
if (-not $exe) { throw "renderdoc-mcp.exe was not installed to $binDir." }
Write-Host "Installed: $($exe.FullName)"

# ---------------------------------------------------------------- Smoke test ----------------------------------------------------------------
$smokeTest = Join-Path $McpDir "scripts\smoke-test.ps1"
if (Test-Path $smokeTest) {
    Write-Host "Checking that the server answers an MCP initialize request..."
    & $smokeTest -ExePath $exe.FullName
    if (-not $?) { throw "The renderdoc-mcp smoke test failed." }
}

# Register the server for Claude Code (project scope). Keeps other servers already in .mcp.json.
$mcpJsonPath = Join-Path $RepoRoot ".mcp.json"
$config = if (Test-Path $mcpJsonPath) { [System.IO.File]::ReadAllText($mcpJsonPath) | ConvertFrom-Json } else { [pscustomobject]@{ mcpServers = [pscustomobject]@{} } }
if (-not $config.mcpServers) { $config | Add-Member -NotePropertyName mcpServers -NotePropertyValue ([pscustomobject]@{}) }
# Relative to the repository root (Claude Code starts servers there), so the checked-in .mcp.json works on any clone.
# A -WorkDir outside the repository keeps the absolute path.
$repoPrefix = $RepoRoot.TrimEnd('\') + '\'
$command = if ($exe.FullName.StartsWith($repoPrefix, [System.StringComparison]::OrdinalIgnoreCase)) { $exe.FullName.Substring($repoPrefix.Length) } else { $exe.FullName }
$server = [pscustomobject]@{ command = $command; args = @() }
$config.mcpServers | Add-Member -NotePropertyName "renderdoc-mcp" -NotePropertyValue $server -Force
# Written without a byte order mark (PowerShell 5's -Encoding utf8 adds one, which JSON parsers can reject).
[System.IO.File]::WriteAllText($mcpJsonPath, ($config | ConvertTo-Json -Depth 10), (New-Object System.Text.UTF8Encoding $false))
Write-Host "Registered renderdoc-mcp in $mcpJsonPath. Restart Claude Code to load it."
