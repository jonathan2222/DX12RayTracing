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
		"%{includeDir.freetype2}"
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
			"%{libDir.freetype2}windows/x64/DebugStatic/freetype.lib"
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
			"%{libDir.freetype2}windows/x64/ReleaseStatic/freetype.lib"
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
			"%{libDir.freetype2}windows/x64/ReleaseStatic/freetype.lib"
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

-- For executables only. Static libraries use EngineIncludes. One without the engine's root finds it in another way.
function UseEngine(withoutRoot)
	links "Engine"
	EngineIncludes()
	if not withoutRoot then
		DefineEngineRoot()
	end

	filter {"system:windows"}
		--D:\Dev\Projects\C++\DirectX\DX12Projects\RayTracingProject\Projects\Sandbox
		postbuildcommands {"xcopy /y /d %{dllDir.dxc}dxil.dll %{wks.location}Build\\bin\\" .. outputdir .. "\\%{prj.name}\\"}
		postbuildcommands {"xcopy /y /d %{dllDir.dxc}dxcompiler.dll %{wks.location}Build\\bin\\" .. outputdir .. "\\%{prj.name}\\"}
	filter {}
end

-- An editor executable: 'sourceFiles' has its main(), which calls RSE::RunEditor (Projects/Editor/Src/EditorApp.h).
-- 'libraries' are linked too, for example the game's module. 'projectFile' (optional) is the game's project, from the root
-- of the repository, for the define RS_DEFAULT_PROJECT. The project stays selected, to add settings to it.
function EditorExecutable(name, sourceFiles, libraries, projectFile)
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
	if projectFile then
		defines { "RS_DEFAULT_PROJECT=\"" .. RepositoryRoot .. "/" .. projectFile .. "\"" }
	end
end

-- A game without the editor: 'sourceFiles' has its main(), which calls RS::RunGame (Projects/Engine/Src/Project/GameApp.h).
-- 'libraries' and 'projectFile' are as for EditorExecutable. The project stays selected, to add settings to it.
-- Build Game in the editor makes a packaged game of the Production build of "<Module>Player".
function GameExecutable(name, sourceFiles, libraries, projectFile)
	project(name)
	kind "ConsoleApp"
	language "C++"

	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	files(sourceFiles)
	links(libraries)
	UseEngine(true)

	filter "configurations:not Production"
		defines
		{
			"RS_ENGINE_ROOT=\"" .. RepositoryRoot .. "\"",
			"RS_DEFAULT_PROJECT=\"" .. RepositoryRoot .. "/" .. projectFile .. "\"",
		}
	filter "configurations:Production"
		-- Only the game's window, but still started from main().
		kind "WindowedApp"
		entrypoint "mainCRTStartup"

		-- The executable is given to players, so it has no paths of this PC. Here it finds them in a file next to it, which
		-- is not packaged (Projects/Engine/Src/Project/PackagedGame.h).
		defines { "RS_ENGINE_ROOT=\"\"", "RS_DEFAULT_PROJECT=\"\"" }
		postbuildcommands
		{
			"(echo " .. RepositoryRoot .. "&& echo " .. RepositoryRoot .. "/" .. projectFile .. ")> \"%{wks.location}Build\\bin\\" .. outputdir .. "\\%{prj.name}\\Development.txt\"",
		}

		-- A packaged game has its shaders compiled, and no compiler.
		links { "delayimp.lib" }
		linkoptions { "/DELAYLOAD:dxcompiler.dll" }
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
