#pragma once

#include <Utils/EnumDefines.h>

namespace RS
{
	RS_ENUM_FLAGS(uint32, ShaderTypeFlag,
		Vertex,		// Vertex shader
		Pixel,		// Pixel shader
		Compute,	// Compute shader
		Geometry,	// Geometry shader
		Domain,		// Domain shader
		Hull,		// Hull shader
		Auto		// Let the shader find all the shader types.
	);

	class Shader
	{
	public:
		struct Description
		{
			bool isInternalPath = false;
			std::string path;
			ShaderTypeFlags	typeFlags = ShaderTypeFlag::Auto;
			// If typeFlags is AUTO, it will load all shader types it sees and put them into the same shader.
			// If it is something else, it will only load the specific types, even though there might be more in the source!
			// TODO: Make it able to combine different Shader objects into one, if the user choose to load one shader part per shader instance?
			std::vector<std::pair<ShaderTypeFlag, std::string>> customEntryPoints;
			std::vector<std::string> defines; // Example: { "USE_BINDLESS", "COUNT 2", ... }
		};

	public:
		static std::string GetDiskPathFromVirtualPath(const std::string& virtualPath, bool isInternal);

		Shader();
		~Shader();
		bool Create(const Description& description);
		void Release();
		void Invalidate();

		const std::string& GetPath() const;
		const std::string& GetVirtualPath() const;
		const Description& GetDescription() const;
		ShaderTypeFlags GetTypes() const;

		void* GetInternalShader()
		{
			return m_pInternalShader;
		}

	private:
		friend class GraphicsPSO;
		void* m_pInternalShader = nullptr;
	};
}