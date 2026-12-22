project "Game1"
	kind "ConsoleApp"
	language "C++"

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

    -- Files to include
	files { GetFiles("Src/") }

    --includedirs { "Src" }

	UseEngine()

-- Game1's components for levels made in the editor. The game above does not use it.
GameModuleProject("Game1")

-- The editor with Game1's module, which opens Game1.rsproject.
EditorExecutable("Game1Editor", { GetFiles("EditorMain/") }, { "Game1Module" })
	includedirs { "Module" }
	defines { "RS_DEFAULT_PROJECT=\"" .. RepositoryRoot .. "/Projects/Games/Game1/Game1.rsproject\"" }

-- The same levels without the editor. Replaces the game above when it can do as much.
GameExecutable("Game1Player", { GetFiles("PlayerMain/") }, { "Game1Module" })
	includedirs { "Module" }
	defines { "RS_DEFAULT_PROJECT=\"" .. RepositoryRoot .. "/Projects/Games/Game1/Game1.rsproject\"" }

project "*"