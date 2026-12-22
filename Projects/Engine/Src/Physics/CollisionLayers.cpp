#include "PreCompiled.h"
#include "Physics/CollisionLayers.h"

#include "Core/Engine.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <unordered_set>

namespace RS
{
	namespace
	{
		using json = nlohmann::json;

		std::vector<CollisionLayer> s_Layers{ CollisionLayer{ CollisionLayers::DefaultName } };
		uint32 s_Version = 0;
		std::unordered_set<std::string> s_UnknownLayers;	// Logged.
		std::string s_LoadError;
		std::vector<std::string> s_LoadWarnings;

		std::string ReadName(const json& node)
		{
			if (!node.is_object() || !node.contains("name") || !node["name"].is_string() || node["name"].get<std::string>().empty())
				throw std::runtime_error("A layer has no \"name\".");
			return node["name"].get<std::string>();
		}
	}

	uint32 CollisionLayers::GetMask(std::initializer_list<const char*> names)
	{
		uint32 mask = 0;
		for (const char* name : names)
			mask |= GetMask(std::string(name));
		return mask;
	}

	uint32 CollisionLayers::GetMask(const std::string& name)
	{
		const int32 index = FindIndex(name);
		if (index >= 0)
			return 1u << index;
		if (s_UnknownLayers.insert(name).second)
			RS_LOG_WARNING("There is no collision layer '{}'. The project's are in '{}'.", name, GetFilePath());
		return 0;
	}

	const std::vector<CollisionLayer>& CollisionLayers::GetLayers()
	{
		return s_Layers;
	}

	void CollisionLayers::SetLayers(std::vector<CollisionLayer> layers)
	{
		if (layers.empty() || layers[0].name != DefaultName)
			layers.insert(layers.begin(), CollisionLayer{ DefaultName });
		if (layers.size() > MaxCount)
			layers.resize(MaxCount);
		for (size_t a = 0; a < layers.size(); ++a)
		{
			for (size_t b = 0; b < layers.size(); ++b)
			{
				if (!(layers[a].mask & (1u << b)))
					layers[b].mask &= ~(1u << a);
			}
		}
		s_Layers = std::move(layers);
		s_UnknownLayers.clear();
		++s_Version;
	}

	int32 CollisionLayers::FindIndex(const std::string& name)
	{
		for (size_t i = 0; i < s_Layers.size(); ++i)
		{
			if (s_Layers[i].name == name)
				return (int32)i;
		}
		return -1;
	}

	void CollisionLayers::SetCollides(std::vector<CollisionLayer>& layers, size_t a, size_t b, bool collides)
	{
		if (a >= layers.size() || b >= layers.size())
			return;
		const auto set = [&](size_t layer, size_t other)
			{
				if (collides)
					layers[layer].mask |= 1u << other;
				else
					layers[layer].mask &= ~(1u << other);
			};
		set(a, b);
		set(b, a);
	}

	void CollisionLayers::RemoveLayer(std::vector<CollisionLayer>& layers, size_t index)
	{
		if (index >= layers.size())
			return;
		layers.erase(layers.begin() + index);
		const uint32 below = (1u << index) - 1u;
		for (CollisionLayer& layer : layers) // The bit that becomes free is set: a new layer collides with everything.
			layer.mask = (layer.mask & below) | ((layer.mask >> 1) & ~below) | (1u << (MaxCount - 1));
	}

	uint32 CollisionLayers::GetVersion()
	{
		return s_Version;
	}

	json CollisionLayers::ToJson()
	{
		json layers = json::array();
		for (size_t a = 0; a < s_Layers.size(); ++a)
		{
			json node{ {"name", s_Layers[a].name} };
			for (size_t b = a; b < s_Layers.size(); ++b)
			{
				if (!(s_Layers[a].mask & (1u << b)))
					node["ignores"].push_back(s_Layers[b].name);
			}
			layers.push_back(std::move(node));
		}
		return json{ {"format", FormatName}, {"version", FormatVersion}, {"layers", std::move(layers)} };
	}

	bool CollisionLayers::FromJson(const json& document, std::string* pError, std::vector<std::string>* pWarnings)
	{
		std::vector<CollisionLayer> layers{ CollisionLayer{ DefaultName } };
		std::vector<std::string> warnings;
		try
		{
			if (!document.is_object() || !document.contains("format") || document["format"] != FormatName)
				throw std::runtime_error(std::string("\"format\" is not \"") + FormatName + "\".");
			if (!document.contains("version") || !document["version"].is_number_integer())
				throw std::runtime_error("There is no \"version\".");
			if (document["version"].get<int>() > FormatVersion)
				throw std::runtime_error("It is version " + document["version"].dump() + "; this build reads up to version " + std::to_string(FormatVersion) + ".");
			const json nodes = document.value("layers", json::array());
			if (!nodes.is_array())
				throw std::runtime_error("\"layers\" is not an array.");

			const auto find = [&](const std::string& name)
				{
					return (size_t)(std::find_if(layers.begin(), layers.end(), [&](const CollisionLayer& layer) { return layer.name == name; }) - layers.begin());
				};
			std::unordered_set<std::string> seen;
			for (const json& node : nodes)
			{
				const std::string name = ReadName(node);
				if (!seen.insert(name).second)
					warnings.push_back("There is more than one layer '" + name + "'.");
				else if (name == DefaultName)
					continue;
				else if (layers.size() == MaxCount)
					warnings.push_back("There are more than " + std::to_string(MaxCount) + " layers, so '" + name + "' is left out.");
				else
					layers.push_back(CollisionLayer{ name });
			}
			for (const json& node : nodes)
			{
				if (!node.contains("ignores"))
					continue;
				const std::string name = ReadName(node);
				if (!node["ignores"].is_array())
					throw std::runtime_error("\"ignores\" of the layer '" + name + "' is not an array.");
				for (const json& ignored : node["ignores"])
				{
					const size_t other = ignored.is_string() ? find(ignored.get<std::string>()) : layers.size();
					if (other == layers.size())
						warnings.push_back("The layer '" + name + "' ignores the unknown layer " + ignored.dump() + ".");
					else
						SetCollides(layers, find(name), other, false);
				}
			}
		}
		catch (const std::exception& e)
		{
			if (pError)
				*pError = e.what();
			return false;
		}
		SetLayers(std::move(layers));
		if (pWarnings)
			*pWarnings = std::move(warnings);
		return true;
	}

	std::string CollisionLayers::GetFilePath()
	{
		return Engine::GetDataFilePath(false) + "Physics.json";
	}

	bool CollisionLayers::Load()
	{
		Clear();
		const std::string path = GetFilePath();
		std::error_code ec;
		if (!std::filesystem::exists(path, ec))
			return true;
		const json document = LevelSerializer::ReadJsonFile(path, s_LoadError);
		if (s_LoadError.empty() && !FromJson(document, &s_LoadError, &s_LoadWarnings))
			s_LoadError = "'" + path + "' cannot be used: " + s_LoadError;
		if (!s_LoadError.empty())
			RS_LOG_ERROR("Failed to load the collision layers: {}", s_LoadError);
		for (const std::string& warning : s_LoadWarnings)
			RS_LOG_WARNING("Collision layers: {}", warning);
		return s_LoadError.empty();
	}

	bool CollisionLayers::Save(std::string* pError)
	{
		std::string error;
		if (!LevelSerializer::WriteJsonFile(ToJson(), GetFilePath(), &error))
		{
			RS_LOG_ERROR("Failed to save the collision layers: {}", error);
			if (pError)
				*pError = error;
			return false;
		}
		s_LoadError.clear();
		s_LoadWarnings.clear();
		return true;
	}

	void CollisionLayers::Clear()
	{
		SetLayers({});
		s_LoadError.clear();
		s_LoadWarnings.clear();
	}

	const std::string& CollisionLayers::GetLoadError()
	{
		return s_LoadError;
	}

	const std::vector<std::string>& CollisionLayers::GetLoadWarnings()
	{
		return s_LoadWarnings;
	}
}
