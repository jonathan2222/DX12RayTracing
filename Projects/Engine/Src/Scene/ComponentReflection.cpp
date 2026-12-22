#include "PreCompiled.h"
#include "Scene/ComponentReflection.h"

#include "Scene/Components.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS
{
	namespace
	{
		std::vector<ComponentInfo>& GetInfos()
		{
			static std::vector<ComponentInfo> s_Infos;
			return s_Infos;
		}

		template<int N>
		void ReadFloats(const nlohmann::json& value, float* pOut, const std::string& fieldName)
		{
			if (!value.is_array() || value.size() != N)
				throw std::runtime_error("Field '" + fieldName + "' needs an array of " + std::to_string(N) + " numbers.");
			for (int i = 0; i < N; ++i)
			{
				if (!value[i].is_number())
					throw std::runtime_error("Field '" + fieldName + "' needs an array of " + std::to_string(N) + " numbers.");
				pOut[i] = value[i].get<float>();
			}
		}
	}

	const FieldInfo* ComponentInfo::FindField(const std::string& fieldName) const
	{
		for (const FieldInfo& field : fields)
		{
			if (field.name == fieldName)
				return &field;
		}
		return nullptr;
	}

	void ComponentReflection::RegisterBuiltIns()
	{
		Register<NameComponent>("Name")
			.Field("Name", &NameComponent::name)
			.UserAddable(false)
			.ShowInProperties(false); // The Properties panel shows the name above the components.

		Register<TransformComponent>("Transform")
			.Field("Position", &TransformComponent::position, FieldHint::None, 1.f)
			.Field("Rotation", &TransformComponent::rotation, FieldHint::Angle, 0.5f)
			.Field("Scale", &TransformComponent::scale, FieldHint::None, 0.01f)
			.UserAddable(false);

		Register<SpriteComponent>("Sprite")
			.Field("Size", &SpriteComponent::size, FieldHint::None, 1.f)
			.Field("Color", &SpriteComponent::color, FieldHint::Color)
			.Field("Texture", &SpriteComponent::texture, FieldHint::AssetPath)
			.Field("Visible", &SpriteComponent::visible);

		Register<MeshComponent>("Mesh")
			.Field("Mesh", &MeshComponent::mesh, FieldHint::MeshPath)
			.Field("Texture", &MeshComponent::texture, FieldHint::AssetPath)
			.Field("Color", &MeshComponent::color, FieldHint::Color)
			.Field("Cast Shadows", &MeshComponent::castShadows)
			.Field("Visible", &MeshComponent::visible);

		Register<CameraComponent>("Camera")
			.Field("Active", &CameraComponent::active)
			.Field("Priority", &CameraComponent::priority)
			.Field("Orthographic", &CameraComponent::orthographic)
			.Field("Field Of View", &CameraComponent::fieldOfView, FieldHint::Angle, 0.25f)
			.Field("Orthographic Size", &CameraComponent::orthographicSize, FieldHint::None, 1.f)
			.Field("Near", &CameraComponent::nearPlane, FieldHint::None, 0.1f)
			.Field("Far", &CameraComponent::farPlane, FieldHint::None, 10.f)
			.Field("Clear Color", &CameraComponent::clearColor, FieldHint::Color);
	}

	const std::vector<ComponentInfo>& ComponentReflection::GetAll()
	{
		return GetInfos();
	}

	const ComponentInfo* ComponentReflection::Find(const std::string& name)
	{
		for (const ComponentInfo& info : GetInfos())
		{
			if (info.name == name)
				return &info;
		}
		return nullptr;
	}

	const ComponentInfo* ComponentReflection::Find(ECS::ComponentTypeId typeId)
	{
		for (const ComponentInfo& info : GetInfos())
		{
			if (info.typeId == typeId)
				return &info;
		}
		return nullptr;
	}

	ComponentInfo& ComponentReflection::AddOrReset(const std::string& name, ECS::ComponentTypeId typeId)
	{
		std::vector<ComponentInfo>& infos = GetInfos();
		for (ComponentInfo& info : infos)
		{
			if (info.name == name || info.typeId == typeId)
			{
				if (info.name != name || info.typeId != typeId)
				{
					if (info.name == name)
						RS_LOG_ERROR("The component name '{}' is already used by another type. The new one is not registered.", name);
					else
						RS_LOG_ERROR("The component type of '{}' is already registered as '{}'. The new name is not used.", name, info.name);
					static ComponentInfo s_Discarded;
					s_Discarded = ComponentInfo{};
					return s_Discarded;
				}
				info = ComponentInfo{};
				info.name = name;
				info.typeId = typeId;
				return info;
			}
		}
		ComponentInfo& info = infos.emplace_back();
		info.name = name;
		info.typeId = typeId;
		return info;
	}

	nlohmann::json ComponentReflection::FieldToJson(const FieldInfo& field, void* pComponent)
	{
		void* pField = field.Get(pComponent);
		switch (field.type)
		{
		case FieldType::Bool:	return *static_cast<bool*>(pField);
		case FieldType::Int:	return *static_cast<int32*>(pField);
		case FieldType::Float:	return *static_cast<float*>(pField);
		case FieldType::Vec2:	{ const glm::vec2& v = *static_cast<glm::vec2*>(pField); return nlohmann::json::array({ v.x, v.y }); }
		case FieldType::Vec3:	{ const glm::vec3& v = *static_cast<glm::vec3*>(pField); return nlohmann::json::array({ v.x, v.y, v.z }); }
		case FieldType::Vec4:	{ const glm::vec4& v = *static_cast<glm::vec4*>(pField); return nlohmann::json::array({ v.x, v.y, v.z, v.w }); }
		case FieldType::String:	return *static_cast<std::string*>(pField);
		}
		return nullptr;
	}

	namespace
	{
		// Throws if 'value' does not fit the field. Writes it to 'pField' when pField is not null.
		void ReadField(const FieldInfo& field, void* pField, const nlohmann::json& value)
		{
			switch (field.type)
			{
			case FieldType::Bool:
				if (!value.is_boolean())
					throw std::runtime_error("Field '" + field.name + "' needs a boolean.");
				if (pField) *static_cast<bool*>(pField) = value.get<bool>();
				break;
			case FieldType::Int:
				if (!value.is_number())
					throw std::runtime_error("Field '" + field.name + "' needs a number.");
				if (pField) *static_cast<int32*>(pField) = value.get<int32>();
				break;
			case FieldType::Float:
				if (!value.is_number())
					throw std::runtime_error("Field '" + field.name + "' needs a number.");
				if (pField) *static_cast<float*>(pField) = value.get<float>();
				break;
			case FieldType::Vec2: { glm::vec2 v; ReadFloats<2>(value, &v.x, field.name); if (pField) *static_cast<glm::vec2*>(pField) = v; break; }
			case FieldType::Vec3: { glm::vec3 v; ReadFloats<3>(value, &v.x, field.name); if (pField) *static_cast<glm::vec3*>(pField) = v; break; }
			case FieldType::Vec4: { glm::vec4 v; ReadFloats<4>(value, &v.x, field.name); if (pField) *static_cast<glm::vec4*>(pField) = v; break; }
			case FieldType::String:
				if (!value.is_string())
					throw std::runtime_error("Field '" + field.name + "' needs a string.");
				if (pField) *static_cast<std::string*>(pField) = value.get<std::string>();
				break;
			}
		}
	}

	void ComponentReflection::FieldFromJson(const FieldInfo& field, void* pComponent, const nlohmann::json& value)
	{
		ReadField(field, field.Get(pComponent), value);
	}

	nlohmann::json ComponentReflection::ComponentToJson(const ComponentInfo& info, void* pComponent)
	{
		nlohmann::json object = nlohmann::json::object();
		for (const FieldInfo& field : info.fields)
			object[field.name] = FieldToJson(field, pComponent);
		return object;
	}

	void ComponentReflection::ValidateComponentJson(const ComponentInfo& info, const nlohmann::json& object)
	{
		if (!object.is_object())
			throw std::runtime_error("Component '" + info.name + "' needs an object of fields.");
		for (auto it = object.begin(); it != object.end(); ++it)
		{
			const FieldInfo* pField = info.FindField(it.key());
			if (!pField)
				throw std::runtime_error("Component '" + info.name + "' has no field '" + it.key() + "'.");
			ReadField(*pField, nullptr, it.value());
		}
	}

	void ComponentReflection::ComponentFromJson(const ComponentInfo& info, void* pComponent, const nlohmann::json& object)
	{
		ValidateComponentJson(info, object); // Check everything first, so a bad request changes nothing.
		for (auto it = object.begin(); it != object.end(); ++it)
			FieldFromJson(*info.FindField(it.key()), pComponent, it.value());
	}

	const char* ComponentReflection::GetTypeName(FieldType type)
	{
		switch (type)
		{
		case FieldType::Bool:	return "bool";
		case FieldType::Int:	return "int";
		case FieldType::Float:	return "float";
		case FieldType::Vec2:	return "vec2";
		case FieldType::Vec3:	return "vec3";
		case FieldType::Vec4:	return "vec4";
		case FieldType::String:	return "string";
		}
		return "unknown";
	}
}
