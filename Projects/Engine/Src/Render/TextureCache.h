#pragma once

#include "Graphics/RHI/RHI.h"

#include <string>
#include <unordered_map>

namespace RS
{
	/*
		Textures by name, for components that name their texture (SpriteComponent, MeshComponent). Game thread only.
		- A file name loads the file from the Textures folder (the application's, then the engine's) the first time.
		  A file that cannot be loaded gives a magenta texture (and one warning).
		- A name starting with '@' is a texture the application made and registered with SetNamed, for example one a
		  compute pass writes ("@SandboxPattern"). Until it is registered it is magenta.
	*/
	class TextureCache
	{
	public:
		const RHI::Ref<RHI::Texture>& Get(const std::string& name);
		// The same with mip levels, for surfaces seen from far away or at an angle (meshes). It is a texture of its own.
		// Application textures are as they were made.
		const RHI::Ref<RHI::Texture>& GetWithMips(const std::string& name);
		// Registers (or replaces, or with null removes) a texture made by the application. 'name' starts with '@'.
		void SetNamed(const std::string& name, const RHI::Ref<RHI::Texture>& pTexture);
		const RHI::Ref<RHI::Texture>& GetWhite();
		// Reads the file again the next time.
		void Reload(const std::string& name);
		void Clear();

	private:
		const RHI::Ref<RHI::Texture>& GetMissing();
		RHI::Ref<RHI::Texture> Load(const std::string& name, bool withMips);

		std::unordered_map<std::string, RHI::Ref<RHI::Texture>> m_Files;
		std::unordered_map<std::string, RHI::Ref<RHI::Texture>> m_FilesWithMips;
		std::unordered_map<std::string, RHI::Ref<RHI::Texture>> m_Named;
		RHI::Ref<RHI::Texture> m_pWhite;
		RHI::Ref<RHI::Texture> m_pMissing;
	};
}
