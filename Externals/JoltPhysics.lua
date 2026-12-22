-- Jolt Physics has no Premake script of its own, and the submodule is left as it is.
-- Only Src/Physics in the engine includes Jolt's headers. Both sides must be compiled with the same JPH_* defines, or their
-- types do not match: DefineJolt is for both.
function DefineJolt()
	defines
	{
		-- Every CPU with a DX12 GPU has these. No AVX: its instructions could spread to code outside Jolt.
		"JPH_USE_SSE4_1",
		"JPH_USE_SSE4_2",
	}
	filter "configurations:Debug"
		defines { "JPH_DEBUG", "JPH_ENABLE_ASSERTS" }
	filter {}
end

project "JoltPhysics"
	kind "StaticLib"
	language "C++"
	warnings "Off"

	targetdir ("%{wks.location}/Build/bin/" .. outputdir .. "/%{prj.name}")
	objdir ("%{wks.location}/Build/obj/" .. outputdir .. "/%{prj.name}")

	files
	{
		"JoltPhysics/Jolt/**.h",
		"JoltPhysics/Jolt/**.inl",
		"JoltPhysics/Jolt/**.cpp",
	}
	-- Reading and writing objects as text, and compute shaders for hair: neither is used.
	removefiles
	{
		"JoltPhysics/Jolt/ObjectStream/ObjectStream*.cpp",
		"JoltPhysics/Jolt/ObjectStream/TypeDeclarations.cpp",
		"JoltPhysics/Jolt/Compute/CPU/**",
		"JoltPhysics/Jolt/Compute/DX12/**",
		"JoltPhysics/Jolt/Compute/MTL/**",
		"JoltPhysics/Jolt/Compute/VK/**",
		"JoltPhysics/Jolt/Shaders/**",
	}
	includedirs { "JoltPhysics" }
	DefineJolt()
