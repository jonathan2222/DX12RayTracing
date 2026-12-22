#include "PreCompiled.h"
#include "Assets/AssetReferences.h"

#include "Render/Material.h"
#include "Scene/LevelSerializer.h"

#include <nlohmann/json.hpp>

namespace RS
{
	using json = nlohmann::json;

	void AssetRenames::Add(AssetKind kind, const std::string& from, const std::string& to)
	{
		m_Names[{ kind, Assets::NormalizeName(kind, from) }] = to;
		m_All.push_back({ { kind, from }, { kind, to } });
	}

	std::optional<std::string> AssetRenames::Find(AssetKind kind, const std::string& name) const
	{
		if (name.empty())
			return std::nullopt;
		const auto it = m_Names.find({ kind, Assets::NormalizeName(kind, name) });
		return it != m_Names.end() ? std::optional(it->second) : std::nullopt;
	}

	std::optional<std::string> AssetRenames::FindPath(const std::string& path) const
	{
		const std::optional<AssetKind> kind = Assets::GetKindOfFile(path);
		const std::optional<std::string> name = kind ? Find(*kind, path) : std::nullopt;
		return name ? std::optional(Assets::GetFolder(*kind) + *name) : std::nullopt;
	}

	namespace
	{
		struct Walk
		{
			const AssetReferences::Visitor& visitor;
			bool changed = false;

			void Name(json& value, AssetKind kind, const std::string& where)
			{
				if (!value.is_string() || value.get_ref<const std::string&>().empty())
					return;
				if (const std::optional<std::string> renamed = visitor({ kind, value.get<std::string>() }, where); renamed && value != *renamed)
				{
					value = *renamed;
					changed = true;
				}
			}

			// A value that no description tells about.
			void Unknown(json& value, const std::string& where)
			{
				if (value.is_structured())
				{
					for (json& element : value)
						Unknown(element, where);
				}
				else if (value.is_string())
				{
					if (const std::optional<AssetKind> kind = Assets::GetKindOfFile(value.get_ref<const std::string&>()))
						Name(value, *kind, where);
				}
			}

			void Fields(json& fields, const ComponentInfo* pInfo, const std::string& where)
			{
				if (!pInfo || !fields.is_object())
				{
					Unknown(fields, where);
					return;
				}
				for (auto& [name, value] : fields.items())
				{
					const FieldInfo* pField = pInfo->FindField(name);
					const std::string fieldWhere = where + "." + name;
					if (!pField)
						Unknown(value, fieldWhere);
					else if (pField->type == FieldType::Asset)
						Name(value, pField->assetKind, fieldWhere);
					else if (pField->type == FieldType::List && pField->pList->element.type == FieldType::Asset && value.is_array())
					{
						for (json& element : value)
							Name(element, pField->pList->element.assetKind, fieldWhere);
					}
				}
			}

			// An entity, or what differs on one of a prefab instance ("entities").
			void Node(json& node, const std::string& parentName)
			{
				if (!node.is_object())
					return;
				const auto nameIt = node.find("name");
				const std::string name = nameIt != node.end() && nameIt->is_string() ? nameIt->get<std::string>() : parentName;
				if (const auto it = node.find("prefab"); it != node.end())
					Name(*it, AssetKind::Prefab, name);
				for (const char* pKey : { "components", "addedComponents" })
				{
					const auto it = node.find(pKey);
					if (it == node.end() || !it->is_object())
						continue;
					for (auto& [component, fields] : it->items())
						Fields(fields, ComponentReflection::Find(component), name + ": " + component);
				}
				for (const char* pKey : { "children", "entities" })
				{
					if (const auto it = node.find(pKey); it != node.end() && it->is_structured())
					{
						for (json& child : *it)
							Node(child, name);
					}
				}
			}
		};
	}

	bool AssetReferences::Visit(json& document, AssetKind documentKind, const Visitor& visitor)
	{
		Walk walk{ visitor };
		if (!document.is_object())
			return false;
		if (documentKind == AssetKind::Material)
		{
			if (const auto it = document.find("material"); it != document.end() && it->is_object())
			{
				for (auto& [name, value] : it->items())
				{
					const FieldInfo* pField = Materials::GetInfo().FindField(name);
					if (!pField)
						walk.Unknown(value, name);
					else if (pField->type == FieldType::Asset)
						walk.Name(value, pField->assetKind, name);
				}
			}
		}
		else if (documentKind == AssetKind::Prefab && document.contains("root"))
			walk.Node(document["root"], "");
		else if (const auto layers = document.find("layers"); layers != document.end() && layers->is_array())
		{
			// A prefab that is open has this form as well.
			for (json& layer : *layers)
			{
				if (!layer.is_object() || !layer.contains("entities") || !layer["entities"].is_array())
					continue;
				for (json& entity : layer["entities"])
					walk.Node(entity, "");
			}
		}
		return walk.changed;
	}

	bool AssetReferences::Rename(json& document, const AssetId& documentId, const AssetRenames& renames)
	{
		bool changed = Visit(document, documentId.kind, [&](const AssetId& asset, const std::string&) { return renames.Find(asset.kind, asset.name); });
		const std::optional<std::string> ownName = renames.Find(documentId.kind, documentId.name);
		if (ownName && document.is_object() && document.contains("name") && document["name"] == LevelSerializer::GetLevelNameFromPath(documentId.name))
		{
			const std::string name = LevelSerializer::GetLevelNameFromPath(*ownName);
			changed |= document["name"] != name;
			document["name"] = name;
		}
		return changed;
	}
}
