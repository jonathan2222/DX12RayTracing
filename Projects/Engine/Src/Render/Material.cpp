#include "PreCompiled.h"
#include "Render/Material.h"

#include "Core/Engine.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;

		struct Entry
		{
			std::shared_ptr<const Material> pMaterial;
			std::string error;
			std::shared_ptr<const Material> pSaved;	// What its file has.
		};

		std::unordered_map<std::string, Entry>& GetCache()
		{
			static std::unordered_map<std::string, Entry> s_Cache;
			return s_Cache;
		}

		Entry LoadEntry(const std::string& name)
		{
			Entry entry;
			Material material;
			const std::string path = Materials::FindFile(name);
			if (path.empty())
				entry.error = "There is no material '" + name + "' in the Materials folder.";
			else
			{
				std::vector<std::string> warnings;
				const json document = LevelSerializer::ReadJsonFile(path, entry.error);
				if (entry.error.empty() && !Materials::FromJson(document, material, &entry.error, &warnings))
					entry.error = "'" + path + "' cannot be used: " + entry.error;
				for (const std::string& warning : warnings)
					RS_LOG_WARNING("Material '{}': {}", name, warning);
			}
			if (!entry.error.empty())
			{
				RS_LOG_WARNING("{} It is drawn magenta.", entry.error);
				material = Material{};
				material.baseColor = glm::vec3(1.f, 0.f, 1.f);
			}
			entry.pMaterial = std::make_shared<const Material>(std::move(material));
			entry.pSaved = entry.pMaterial;
			return entry;
		}

		const Entry& GetEntry(const std::string& name)
		{
			auto it = GetCache().find(name);
			if (it == GetCache().end())
				it = GetCache().emplace(name, LoadEntry(name)).first;
			return it->second;
		}
	}

	std::shared_ptr<const Material> Materials::Get(const std::string& name)
	{
		return GetEntry(name).pMaterial;
	}

	std::string Materials::GetLoadError(const std::string& name)
	{
		return GetEntry(name).error;
	}

	void Materials::Set(const std::string& name, const Material& material)
	{
		GetEntry(name); // Keeps why it could not be loaded, so Save does not write over a broken file.
		GetCache()[name].pMaterial = std::make_shared<const Material>(material);
	}

	bool Materials::Save(const std::string& name, std::string* pError)
	{
		const Entry entry = GetEntry(name);
		std::string error = entry.error;
		if (error.empty())
		{
			std::string path = FindFile(name);
			if (path.empty()) // Deleted since it was loaded.
				path = Engine::GetDataFilePath(false) + Folder + name;
			LevelSerializer::WriteJsonFile(ToJson(*entry.pMaterial), path, &error);
		}
		if (error.empty())
		{
			GetCache()[name].pSaved = entry.pMaterial;
			return true;
		}
		RS_LOG_ERROR("Failed to save the material '{}': {}", name, error);
		if (pError)
			*pError = error;
		return false;
	}

	std::string Materials::Create(const std::string& name, const Material& material, std::string* pError)
	{
		std::string fileName = std::filesystem::path(name).lexically_normal().generic_string();
		if (fileName.ends_with(FileExtension))
			fileName.resize(fileName.size() - std::string(FileExtension).size());
		const std::string stem = std::filesystem::path(fileName).filename().string();
		const std::filesystem::path path(fileName);
		std::string error;
		if (stem.empty() || stem == "." || fileName.starts_with("..") || path.is_absolute() || path.has_root_name() ||
			fileName.find_first_of("<>:\"|?*") != std::string::npos)
			error = "'" + name + "' cannot be the name of a material.";
		fileName += FileExtension;
		if (error.empty() && !FindFile(fileName).empty())
			error = "There is already a material '" + fileName + "'.";
		if (error.empty() && LevelSerializer::WriteJsonFile(ToJson(material), Engine::GetDataFilePath(false) + Folder + fileName, &error))
		{
			const auto pMaterial = std::make_shared<const Material>(material);
			GetCache()[fileName] = Entry{ pMaterial, {}, pMaterial };
			return fileName;
		}
		if (pError)
			*pError = error;
		return {};
	}

	std::vector<std::string> Materials::ListFiles()
	{
		std::vector<std::string> names;
		for (bool internal : { false, true })
		{
			std::error_code error;
			const std::filesystem::path folder = Engine::GetDataFilePath(internal) + Folder;
			for (auto it = std::filesystem::recursive_directory_iterator(folder, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
			{
				const std::string name = it->path().lexically_relative(folder).generic_string();
				if (name.ends_with(FileExtension))
					names.push_back(name);
			}
		}
		std::sort(names.begin(), names.end());
		names.erase(std::unique(names.begin(), names.end()), names.end());
		return names;
	}

	std::string Materials::FindFile(const std::string& name)
	{
		if (name.empty())
			return {};
		for (bool internal : { false, true })
		{
			std::error_code error;
			const std::string path = Engine::GetDataFilePath(internal) + Folder + name;
			if (std::filesystem::is_regular_file(path, error))
				return path;
		}
		return {};
	}

	void Materials::Reload(const std::string& name)
	{
		const auto it = GetCache().find(name);
		if (it == GetCache().end())
			return;
		std::string error = it->second.error;
		const std::string path = FindFile(name);
		if (error.empty() && !path.empty())
		{
			Material material;
			const json document = LevelSerializer::ReadJsonFile(path, error);
			if (error.empty() && FromJson(document, material) && material == *it->second.pSaved)
				return;
		}
		GetCache().erase(it);
	}

	void Materials::Clear()
	{
		GetCache().clear();
	}

	nlohmann::json Materials::ToJson(const Material& material)
	{
		return json{ {"format", FormatName}, {"version", FormatVersion},
			{"material", ComponentReflection::ComponentToJson(GetInfo(), const_cast<Material*>(&material))} };
	}

	bool Materials::FromJson(const nlohmann::json& document, Material& outMaterial, std::string* pError, std::vector<std::string>* pWarnings)
	{
		std::string error;
		const auto version = document.is_object() ? document.find("version") : document.end();
		if (!document.is_object() || document.value("format", json()) != json(FormatName))
			error = std::string("\"format\" is not \"") + FormatName + "\".";
		else if (version == document.end() || !version->is_number_integer())
			error = "It has no \"version\".";
		else if (version->get<int>() > FormatVersion)
			error = "It is version " + version->dump() + "; this build reads up to version " + std::to_string(FormatVersion) + ".";
		else if (!document.contains("material") || !document["material"].is_object())
			error = "It has no \"material\".";
		if (!error.empty())
		{
			if (pError)
				*pError = error;
			return false;
		}
		outMaterial = Material{};
		std::vector<std::string> warnings = ComponentReflection::ReadKnownFields(GetInfo(), &outMaterial, document["material"]);
		if (pWarnings)
			*pWarnings = std::move(warnings);
		return true;
	}

	const ComponentInfo& Materials::GetInfo()
	{
		static const ComponentInfo s_Info = []()
			{
				ComponentInfo info;
				info.name = "Material";
				ComponentReflection::Builder<Material>(info)
					.Field("Base Color", &Material::baseColor, FieldHint::Color).Tooltip("Multiplied with the texture, and with the color of the Mesh component.")
					.Asset("Base Color Texture", &Material::baseColorTexture, AssetKind::Texture)
					.Field("Metallic", &Material::metallic, FieldHint::None, 0.01f).Range(0.f, 1.f).Tooltip("0: plastic, wood, stone. 1: metal.")
					.Field("Roughness", &Material::roughness, FieldHint::None, 0.01f).Range(0.f, 1.f).Tooltip("0: shiny. 1: dull.")
					.Asset("Metal/Rough Texture", &Material::metallicRoughnessTexture, AssetKind::Texture)
						.Tooltip("Roughness in green and metallic in blue, as in glTF files. Multiplied with the two values.")
					.Asset("Normal Texture", &Material::normalTexture, AssetKind::Texture).Tooltip("Small bumps. Green points up (OpenGL).")
					.Field("Normal Strength", &Material::normalStrength, FieldHint::None, 0.01f)
						.Tooltip("Negative values turn bumps into dents.")
					.Field("Emissive Color", &Material::emissiveColor, FieldHint::Color).Tooltip("Light of its own. It does not light other things.")
					.Field("Emissive Intensity", &Material::emissiveIntensity, FieldHint::None, 0.05f).Range(0.f)
					.Asset("Emissive Texture", &Material::emissiveTexture, AssetKind::Texture)
					.Field("Tiling", &Material::tiling, FieldHint::None, 0.05f).Tooltip("How many times the textures repeat.");
				return info;
			}();
		return s_Info;
	}

#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		std::string ReadMaterialName(const json& params)
		{
			std::string name = params.value("name", std::string());
			if (!name.ends_with(Materials::FileExtension))
				name += Materials::FileExtension;
			return name;
		}

		json Describe(const std::string& name)
		{
			return json{ {"name", name}, {"file", Materials::FindFile(name)}, {"fields", Materials::ToJson(*Materials::Get(name))["material"]} };
		}

		json GetMaterial(const json& params)
		{
			const std::string name = ReadMaterialName(params);
			if (const std::string error = Materials::GetLoadError(name); !error.empty())
				throw std::runtime_error(error);
			return Describe(name);
		}

		json SetMaterial(const json& params)
		{
			const std::string name = ReadMaterialName(params);
			const json fields = params.value("fields", json::object());
			ComponentReflection::ValidateComponentJson(Materials::GetInfo(), fields);
			const bool isNew = Materials::FindFile(name).empty();
			std::string error;
			Material material;
			if (!isNew)
			{
				if (error = Materials::GetLoadError(name); !error.empty())
					throw std::runtime_error(error);
				material = *Materials::Get(name);
			}
			ComponentReflection::ComponentFromJson(Materials::GetInfo(), &material, fields);
			if (isNew)
			{
				if (Materials::Create(name, material, &error).empty())
					throw std::runtime_error(error);
			}
			else
			{
				Materials::Set(name, material);
				if (!Materials::Save(name, &error))
					throw std::runtime_error(error);
			}
			json result = Describe(name);
			result["created"] = isNew;
			return result;
		}
	}
#endif

	void Materials::RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "material.list",
			"The materials meshes can use: files in the Materials asset folder of the application and of the engine.",
			R"({"type":"object","properties":{}})" },
			[](const json&, RemoteControl::Reply reply) { reply.Ok(json{ {"materials", ListFiles()} }); });
		RemoteControl::RegisterCommand({ "material.get",
			"The fields of a material.",
			R"({"type":"object","properties":{"name":{"type":"string","description":"As in material.list."}},"required":["name"]})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(GetMaterial(params)); });
		RemoteControl::RegisterCommand({ "material.set",
			"Changes fields of a material, or makes a new one. It is saved, and every mesh that uses it changes at once. A mesh uses it when its "
			"Mesh component has the name in \"Materials\" (one per material slot of the mesh; the last one is used for the rest). Fields that are not given stay as they are.",
			R"({"type":"object","properties":{"name":{"type":"string","description":"For example Stone.material.json."},)"
			R"("fields":{"type":"object","description":"Field names to values, as material.get returns them."}},"required":["name"]})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(SetMaterial(params)); });
		RemoteControl::RegisterCommand({ "material.reload",
			"Reads the materials again, after their files were changed.",
			R"({"type":"object","properties":{}})" },
			[](const json&, RemoteControl::Reply reply) { Clear(); reply.Ok(json{ {"materials", ListFiles()} }); });
#endif
	}

	void Materials::UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		for (const char* pName : { "material.list", "material.get", "material.set", "material.reload" })
			RemoteControl::UnregisterCommand(pName);
#endif
	}
}
