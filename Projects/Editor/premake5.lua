-- Everything in the editor except main(), so each game can have an editor with its own module (EditorExecutable).
project "EditorLib"
	kind "StaticLib"
	language "C++"

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

    -- Files to include
	files { GetFiles("Src/") }

    --includedirs { "Src" }

	-- ImGuizmo (the gizmo of the selected entity) is compiled into the editor by Src/ImGuizmoBuild.cpp.
	files { "%{wks.location}/Externals/ImGuizmo/src/ImGuizmo.h" }
	externalincludedirs { "%{wks.location}/Externals/ImGuizmo/src" }

	-- Not UseEngine: a static library must not link the engine, or its contents could be merged in twice.
	EngineIncludes()
	DefineEngineRoot()

-- The editor without a game.
EditorExecutable("Editor", { GetFiles("Main/") }, {})

project "*"