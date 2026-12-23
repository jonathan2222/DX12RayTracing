workspace "RayTracingProjectD3D12"
	startproject "Sandbox"
	architecture "x64"
	warnings "extra"
	multiprocessorcompile "On"
	
	cppdialect "C++20"
	systemversion "latest"
	
	-- Disable C4201 nonstandard extension used: nameless struct/union
	disablewarnings { "4201" }

	-- Link warning suppression
	-- LNK4006: Sympbol already defined in another library will pick first definition
	-- LNK4099: Debugging Database file (pdb) missing for given obj
	-- LNK4098: defaultlib 'library' conflicts with use of other libs; use /NODEFAULTLIB:library
	linkoptions { "-IGNORE:4006,4099,4098" }

	-- Should use: usestandardpreprocessor 'On', but does not work for some reason. So setting it manualy.
	buildoptions { "/Zc:preprocessor" }

	-- Platform
	platforms
	{
		"x64"
	}

	-- Configurations
	configurations
	{
		"Debug",
		"Release",
		"Production",
	}

	filter "configurations:Debug"
		symbols "on"
		runtime "Debug"
		defines
		{
			"RS_CONFIG_DEBUG",
			"RS_PROFILER_ENABLED=1",
		}
	filter "configurations:Release"
		symbols "on"
		runtime "Release"
		optimize "Full"
		defines
		{
			"RS_CONFIG_RELEASE",
			"RS_PROFILER_ENABLED=1",
		}
		-- Disable C100 Unused parameter
		disablewarnings { "4100" }
	filter "configurations:Production"
		symbols "off"
		runtime "Release"
		optimize "Full"
		defines
		{
			"RS_CONFIG_PRODUCTION",
			"RS_PROFILER_ENABLED=0", -- The profiler compiles out in Production.
		}
		-- Disable C100 Unused parameter
		disablewarnings { "4100" }
		-- A game runs on a PC without the redistributable of Visual C++.
		staticruntime "On"
		-- Nor does it tell where it was built: __FILE__ is relative to this folder.
		buildoptions { '/d1trimfile:"' .. path.translate(os.getcwd(), "\\") .. '"' }
	filter {}

	-- Compiler option
	filter "action:vs*"
		defines
		{
			"RS_VISUAL_STUDIO",
			"_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING",
			"_CRT_SECURE_NO_WARNINGS",
		}
	filter { "action:vs*", "configurations:Debug" }
		defines
		{
			"_CRTDBG_MAP_ALLOC",
		}

	filter "system:windows"
		defines
		{
			"RS_PLATFORM_WINDOWS",
		}

	filter {}

function FixSlashes(s)
	return s:gsub("\\", "/")
end

outputdir = "%{cfg.buildcfg}-%{cfg.system}-%{cfg.architecture}-%{cfg.platform}"

wksLocation = "%{wks.location}"

includeDir = {}
includeDir["glfw"] 				= "%{wks.location}/Externals/glfw/include"
includeDir["dxc"] 				= "%{wks.location}/Externals/dxc/inc"
includeDir["imgui"] 			= "%{wks.location}/Externals/imgui"
includeDir["glm"] 				= "%{wks.location}/Externals/glm/"
includeDir["spdlog"] 			= "%{wks.location}/Externals/spdlog/include"
includeDir["stb"] 				= "%{wks.location}/Externals/stb/"
includeDir["json"] 				= "%{wks.location}/Externals/json/single_include"
includeDir["renderdoc"] 		= "%{wks.location}/Externals/renderdoc/includes/"
includeDir["freetype2"] 		= "%{wks.location}/Externals/freetype2/includes/"
includeDir["miniaudio"] 		= "%{wks.location}/Externals/miniaudio/"
includeDir["jolt"] 				= "%{wks.location}/Externals/JoltPhysics/"

libDir = {}
libDir["dxc"]					= "%{wks.location}/Externals/dxc/lib/"
libDir["freetype2"]				= "%{wks.location}/Externals/freetype2/libs/"

dllDir = {}
dllDir["dxc"]					= "%{wks.location}\\Externals\\dxc\\Bin\\"

group "Externals"
	include "Externals/glfw"
	include "Externals/imgui"
	include "Externals/JoltPhysics.lua"
group ""

include "premake5-helper.lua"
include "Projects/Engine"
include "Projects/Editor"
include "Projects/Sandbox"
include "Projects/UnitTests"

-- Every game: File > New Game in the editor adds one.
for _, script in ipairs(os.matchfiles("Projects/Games/*/premake5.lua")) do
	include(path.getdirectory(script))
end

group "Tools"
	include "Tools/EngineMCP"
group ""