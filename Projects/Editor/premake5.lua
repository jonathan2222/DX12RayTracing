project "Editor"
	kind "ConsoleApp"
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

	UseEngine()

project "*"