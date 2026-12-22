function EngineIncludes()
	-- Main source files
	includedirs { "%{wks.location}/Projects/Engine/Src" }
	
	-- External files
    externalincludedirs
	{
		"%{includeDir.glm}",
		"%{includeDir.dxc}",
		"%{includeDir.imgui}",
		"%{includeDir.spdlog}",
		"%{includeDir.stb}",
		"%{includeDir.json}",
		"%{includeDir.glfw}",
		"%{includeDir.renderdoc}",
		"%{includeDir.freetype2}",
		"%{includeDir.PortAudio}"
	}
end

function EngineLinks()
    filter "configurations:Debug"
		links
		{
			"glfw",
			"imgui",
			"JoltPhysics",
			"d3d12.lib",
			"dxgi.lib",
			"dbghelp.lib", -- Callstacks in the log.
			"dxguid.lib",
			"%{libDir.dxc}dxcompiler.lib",
			"%{libDir.freetype2}windows/x64/DebugStatic/freetype.lib",
			"%{libDir.PortAudio}Debug/portaudio_static_x64.lib"
		}

	filter "configurations:Release"
		links
		{
			"glfw",
			"imgui",
			"JoltPhysics",
			"d3d12.lib",
			"dxgi.lib",
			"dbghelp.lib", -- Callstacks in the log.
			"dxguid.lib", -- IIDs and DXGI_DEBUG_ALL are used in every configuration.
			"%{libDir.dxc}dxcompiler.lib",
			"%{libDir.freetype2}windows/x64/ReleaseStatic/freetype.lib",
			"%{libDir.PortAudio}Release/portaudio_static_x64.lib"
		}
	filter "configurations:Production"
		links
		{
			"glfw",
			"imgui",
			"JoltPhysics",
			"d3d12.lib",
			"dxgi.lib",
			"dbghelp.lib", -- Callstacks in the log.
			"dxguid.lib", -- IIDs and DXGI_DEBUG_ALL are used in every configuration.
			"%{libDir.dxc}dxcompiler.lib",
			"%{libDir.freetype2}windows/x64/ReleaseStatic/freetype.lib",
			"%{libDir.PortAudio}Release/portaudio_static_x64.lib"
		}
	filter {}
end

-- The repository's absolute path with forward slashes, for defines. Not %{wks.location}: Premake makes a path that comes
-- from a token relative to the project.
RepositoryRoot = path.translate(_MAIN_SCRIPT_DIR, "/")

-- So development builds find the engine's assets from any working directory.
function DefineEngineRoot()
	defines { "RS_ENGINE_ROOT=\"" .. RepositoryRoot .. "\"" }
end

-- For executables only. Static libraries use EngineIncludes.
function UseEngine()
	links "Engine"
	EngineIncludes()
	DefineEngineRoot()

	filter {"system:windows"}
		--D:\Dev\Projects\C++\DirectX\DX12Projects\RayTracingProject\Projects\Sandbox
		postbuildcommands {"xcopy /y /d %{dllDir.dxc}dxil.dll %{wks.location}Build\\bin\\" .. outputdir .. "\\%{prj.name}\\"}
		postbuildcommands {"xcopy /y /d %{dllDir.dxc}dxcompiler.dll %{wks.location}Build\\bin\\" .. outputdir .. "\\%{prj.name}\\"}
	filter {}
end

-- An editor executable: 'sourceFiles' has its main(), which calls RSE::RunEditor (Projects/Editor/Src/EditorApp.h).
-- 'libraries' are linked too, for example the game's module. The project stays selected, to add settings to it.
function EditorExecutable(name, sourceFiles, libraries)
	project(name)
	kind "ConsoleApp"
	language "C++"

	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	files(sourceFiles)
	includedirs { "%{wks.location}/Projects/Editor/Src" }

	links { "EditorLib" }
	links(libraries)
	UseEngine()
end

-- A game without the editor: 'sourceFiles' has its main(), which calls RS::RunGame (Projects/Engine/Src/Project/GameApp.h).
-- 'libraries' are linked too, for example the game's module. The project stays selected, to add settings to it.
function GameExecutable(name, sourceFiles, libraries)
	project(name)
	kind "ConsoleApp"
	language "C++"

	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	files(sourceFiles)
	links(libraries)
	UseEngine()

	-- Only the game's window, but still started from main().
	filter "configurations:Production"
		kind "WindowedApp"
		entrypoint "mainCRTStartup"
	filter {}
end

-- The static library "<name>Module" with a game's code (RS::GameModule), from the folder Module/ next to the calling
-- script. The project stays selected, to add settings to it.
function GameModuleProject(name)
	project(name .. "Module")
	kind "StaticLib"
	language "C++"

	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	files { GetFiles("Module/") }
	EngineIncludes()
end

function GetFiles(path)
	return path .. "**.hpp", path .. "**.h", path .. "**.cpp", path .. "**.c"
end
