# GPU debugging with RenderDoc

## Taking captures

The engine talks to RenderDoc through its in-application API (`Projects/Engine/Src/Core/RenderDoc.*`).

| How | What it does |
| --- | --- |
| Start the app from the RenderDoc UI | RenderDoc is already loaded; captures work right away. |
| `-injectRenderDoc` | The app loads `renderdoc.dll` itself, from the install path in the registry or from `C:\Program Files\RenderDoc`. |
| **F10** (or the `RenderDoc.Capture` console command) | Captures the next frame. |
| `-renderDocCaptureFrame N` | Captures frame N automatically. Good for scripted runs. |
| `-renderDocNoUI` | Does not open the RenderDoc UI after a capture. |
| `-quitAfterFrames N` | Closes the app after N frames. Use it with `-renderDocCaptureFrame`. |
| `-shaderDebug` | Embeds debug info and reflection in compiled shaders, in any build configuration. RenderDoc can then show HLSL source and variable names, and step through shaders. Without it, captures show constant buffers as unnamed raw values. |

Captures are written to `<working directory>/Captures/`. The log prints the path of each capture.

Example: capture frame 60 of the Sandbox, then exit.

```powershell
cd Projects\Sandbox
..\..\Build\bin\Debug-windows-x86_64-x64\Sandbox\Sandbox.exe -injectRenderDoc -shaderDebug -renderDocCaptureFrame 60 -renderDocNoUI -quitAfterFrames 90
```

Each command context and draw group is a named event (`RS_RHI_SCOPED_EVENT`), so the frame is easy to read in RenderDoc.

## Other debug flags

| Flag | Effect |
| --- | --- |
| `-noDebugLayer` | Turns off the D3D12 debug layer. It is on by default in Debug builds. |
| `-gpuValidation` | Turns on GPU-based validation. This is slow. |

Debug-layer messages are written to the log. With a debugger attached, the app breaks on D3D12 errors.

## Letting Claude inspect captures (renderdoc-mcp)

[renderdoc-mcp](https://github.com/JiaboLi-GitHub/renderdoc-mcp) is an MCP server. With it, Claude Code can:

- open `.rdc` files
- list draws
- read pipeline state, shaders and constant buffers
- debug pixels
- export render targets

It has no prebuilt Windows binary, so it must be built from source. Run:

```powershell
powershell -ExecutionPolicy Bypass -File Tools\RenderDocMCP\Setup-RenderDocMCP.ps1
```

The script clones renderdoc-mcp and the RenderDoc source into `Tools/RenderDocMCP/build/`, which is git-ignored. It builds RenderDoc, then the server, and installs the server to `build/install/bin/`. It then adds the server to `.mcp.json` in the repository root. Restart Claude Code afterwards.

RenderDoc can only open captures made by the same version or an older one. So the script builds against the **installed** RenderDoc version, the one `-injectRenderDoc` loads, and not the v1.43 that renderdoc-mcp pins. After upgrading RenderDoc, run the script again. To build a specific version, use `-RenderDocVersion v1.43`.

The script applies three fixes to renderdoc-mcp v0.3.1 after cloning:
- **Protocol version:** the server refuses MCP clients newer than protocol version 2025-03-26, which includes Claude Code. The patch makes it answer with the version it supports and let the client decide, as the MCP spec describes.
- **Constant buffers:** `get_cbuffer_contents` did not tell RenderDoc which buffer was bound, so every constant buffer read as zeros. The patch looks up the bound buffer first.
- **Swap chain exports:** `export_render_target` and `export_texture` kept the alpha of swap chain buffers, which is usually 0, so the PNG was fully transparent and viewers showed it as white. The patch writes swap chain buffers as RGB PNGs, and reports the PNG's size in `byteSize`.

Rerunning the script while Claude Code is connected is fine. It moves the running `renderdoc-mcp.exe` aside, and you then reconnect with `/mcp`.

Claude Code starts the server itself, when a session starts, and stops it when the session ends. You never run it by hand. To restart it, use `/mcp` in Claude Code or start a new session.

Requirements: git, Visual Studio 2022 or 2026 with the C++ workload (its bundled CMake is used when CMake is not on PATH), and RenderDoc v1.43 or later.
