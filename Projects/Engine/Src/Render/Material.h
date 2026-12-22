#pragma once

#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <vector>

namespace RS
{
	struct ComponentInfo;

	/*
		What the surface of a mesh looks like. Colors are sRGB, as they were picked. Textures are files in the Textures folder,
		or textures the application made ("@Name"); an empty one changes nothing.
	*/
	struct Material
	{
		glm::vec3	baseColor = glm::vec3(1.f);			// Multiplied with the texture and with MeshComponent::color.
		std::string	baseColorTexture;
		float		metallic = 0.f;						// 0: plastic, wood, stone... 1: metal.
		float		roughness = 0.5f;					// 0: a mirror, 1: dull.
		std::string	metallicRoughnessTexture;			// Multiplied: roughness in green, metallic in blue (as glTF has it).
		std::string	normalTexture;						// Green is up (OpenGL).
		float		normalStrength = 1.f;
		glm::vec3	emissiveColor = glm::vec3(1.f);		// Its own light. It does not light other things.
		float		emissiveIntensity = 0.f;
		std::string	emissiveTexture;
		glm::vec2	tiling = glm::vec2(1.f);			// How many times the textures repeat.

		bool operator==(const Material&) const = default;
	};

	/*
		The materials of the project: files (".material.json") in the Materials folder of the application, else of the engine.
		Components name them by their path in that folder ("Stone.material.json"). Game thread only.

		Loaded when first used, and kept. Set changes a material everywhere it is used, from the next frame on; Save writes it.
	*/
	class Materials
	{
	public:
		static constexpr const char* FormatName = "RSMaterial";
		static constexpr int FormatVersion = 1;
		static constexpr const char* FileExtension = ".material.json";
		static constexpr const char* Folder = "Materials/";

		// Never null: one that cannot be loaded is magenta, and logged once.
		static std::shared_ptr<const Material> Get(const std::string& name);
		// Why it could not be loaded. Empty if it could.
		static std::string GetLoadError(const std::string& name);

		static void Set(const std::string& name, const Material& material);
		// To the file it was loaded from, else to the application's folder. Not one that could not be loaded.
		static bool Save(const std::string& name, std::string* pError = nullptr);
		// A new material with its file. 'name' may be without the extension; the full one is returned. Empty, with an error,
		// if it exists or the name cannot be used.
		static std::string Create(const std::string& name, const Material& material = {}, std::string* pError = nullptr);

		static std::vector<std::string> ListFiles();		// The names of all, sorted.
		static std::string FindFile(const std::string& name);	// The path of its file. Empty if there is none.
		// If its file has something else than what was loaded or saved last, it is loaded again the next time, without what
		// was not saved.
		static void Reload(const std::string& name);
		// All are loaded again the next time, without what was not saved.
		static void Clear();

		static nlohmann::json ToJson(const Material& material);
		// Returns false, with an error, if it is not a material. What is unknown or does not fit is left out, with a warning.
		static bool FromJson(const nlohmann::json& document, Material& outMaterial, std::string* pError = nullptr, std::vector<std::string>* pWarnings = nullptr);

		// The fields, for files, remote commands and widgets.
		static const ComponentInfo& GetInfo();

		// The material.* commands.
		static void RegisterCommands();
		static void UnregisterCommands();
	};
}
