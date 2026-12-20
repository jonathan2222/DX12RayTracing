-- EngineMCP: MCP server (stdio) that lets AI agents control running engine applications. See Docs/EngineMCP.md.
-- It does not link the engine; it only shares the wire protocol header (Core/Remote/RemoteProtocol.h).
project "EngineMCP"
	kind "ConsoleApp"
	language "C++"

	-- Targets
	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	-- Files to include
	files { GetFiles("Src/") }

	includedirs { "%{wks.location}/Projects/Engine/Src" }
	externalincludedirs { "%{includeDir.json}" }

	links { "Ws2_32.lib" }

project "*"
