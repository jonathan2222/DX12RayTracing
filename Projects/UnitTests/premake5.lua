project "UnitTests"
	kind "ConsoleApp"
	language "C++"

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

    -- Files to include
	files { GetFiles("Src/") }

    includedirs { "Src", "%{wks.location}/Projects/Games/Game1/Module" }
	links { "Game1Module" }

	defines
	{
		-- Absolute path to the engine assets, so the tests do not depend on the working directory.
		"RS_TEST_ENGINE_ASSETS_PATH=\"" .. RepositoryRoot .. "/Assets/\""
	}

	UseEngine()

project "*"