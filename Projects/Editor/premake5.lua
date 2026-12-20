project "Editor"
	kind "ConsoleApp"
	language "C++"

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

    -- Files to include
	files { GetFiles("Src/") }

    --includedirs { "Src" }

	-- ImGuizmo (the gizmo of the selected entity) is compiled into the editor.
	files { "%{wks.location}/Externals/ImGuizmo/src/ImGuizmo.cpp", "%{wks.location}/Externals/ImGuizmo/src/ImGuizmo.h" }
	externalincludedirs { "%{wks.location}/Externals/ImGuizmo/src" }
	filter "files:**/ImGuizmo.cpp"
		warnings "Off"
		undefines { "_CRTDBG_MAP_ALLOC" } -- Its debug _malloca macros do not build here.
	filter {}

	UseEngine()

project "*"