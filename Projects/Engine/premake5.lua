project "Engine"
	kind "StaticLib"
	language "C++"

    -- Pre-Compiled Headers
    pchheader "PreCompiled.h"
    pchsource "Src/PreCompiled.cpp"

    forceincludes
	{
		"PreCompiled.h"
	}

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

    -- Files to include
	files { GetFiles("Src/") }

    EngineIncludes()

	-- Not in EngineIncludes: the rest of the engine and the games use Src/Physics, not Jolt, and Src/Audio, not miniaudio.
	externalincludedirs { "%{includeDir.jolt}", "%{includeDir.miniaudio}" }
	DefineJolt()

	EngineLinks()

project "*"