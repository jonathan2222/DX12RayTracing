#pragma once

/*
	Describes components and their fields at runtime, so generic code can show, edit and convert them without knowing
	their C++ types: the editor's Properties panel, the scene.* remote commands and, later, level files.

	Registering a component (the built-in ones are in ComponentReflection.cpp):

		ComponentReflection::Register<SpriteComponent>("Sprite")
			.Field("Size", &SpriteComponent::size)
			.Field("Color", &SpriteComponent::color, FieldHint::Color)
			.Field("Texture", &SpriteComponent::texture, FieldHint::AssetPath);

	Field names are what tools and files use, so renaming one breaks them.
*/

#include "ECS/Registry.h"
#include "Maths/GLMDefines.h"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <string>
#include <type_traits>
#include <vector>

namespace RS
{
	enum class FieldType : uint8
	{
		Bool,
		Int,
		Float,
		Vec2,
		Vec3,
		Vec4,
		String,
	};

	// How a field should be edited. Does not change how it is stored.
	enum class FieldHint : uint8
	{
		None,
		Color,		// Vec3/Vec4: a color picker.
		Angle,		// Float/Vec3: degrees.
		AssetPath,	// String: a file name in the Textures folder (or an application texture, "@Name").
		MeshPath,	// String: a built-in mesh ("@Cube", ...) or a file in the Models folder.
	};

	struct FieldInfo
	{
		std::string							name;
		FieldType							type = FieldType::Float;
		FieldHint							hint = FieldHint::None;
		float								dragSpeed = 0.1f;
		std::function<void*(void* pComponent)> access;	// Returns the field inside the component.

		void* Get(void* pComponent) const { return access(pComponent); }
	};

	struct ComponentInfo
	{
		std::string			name;
		ECS::ComponentTypeId typeId = 0;
		std::vector<FieldInfo> fields;
		bool				userAddable = true;		// Offered in "Add Component" and may be removed.
		bool				showInProperties = true;

		std::function<void*(ECS::Registry&, ECS::Entity)> add;	// Adds a default component (or keeps the existing one).

		const FieldInfo* FindField(const std::string& fieldName) const;
	};

	class ComponentReflection
	{
	public:
		template<typename T>
		class Builder
		{
		public:
			explicit Builder(ComponentInfo& info) : m_Info(info) {}

			template<typename M>
			Builder& Field(const std::string& name, M T::* member, FieldHint hint = FieldHint::None, float dragSpeed = 0.1f)
			{
				FieldInfo field;
				field.name = name;
				field.type = DeduceType<M>();
				field.hint = hint;
				field.dragSpeed = dragSpeed;
				field.access = [member](void* pComponent) -> void* { return &(static_cast<T*>(pComponent)->*member); };
				m_Info.fields.push_back(std::move(field));
				return *this;
			}

			Builder& UserAddable(bool addable) { m_Info.userAddable = addable; return *this; }
			Builder& ShowInProperties(bool show) { m_Info.showInProperties = show; return *this; }

		private:
			template<typename M>
			static constexpr FieldType DeduceType()
			{
				if constexpr (std::is_same_v<M, bool>) return FieldType::Bool;
				else if constexpr (std::is_same_v<M, int32>) return FieldType::Int;
				else if constexpr (std::is_same_v<M, float>) return FieldType::Float;
				else if constexpr (std::is_same_v<M, glm::vec2>) return FieldType::Vec2;
				else if constexpr (std::is_same_v<M, glm::vec3>) return FieldType::Vec3;
				else if constexpr (std::is_same_v<M, glm::vec4>) return FieldType::Vec4;
				else if constexpr (std::is_same_v<M, std::string>) return FieldType::String;
				else static_assert(sizeof(M) == 0, "ComponentReflection: unsupported field type.");
			}

			ComponentInfo& m_Info;
		};

		// Registers a component type under 'name'. Again with the same type and name describes it anew. If the name or the
		// type is already taken by another registration, that one stays: an error is logged and what the builder
		// describes is discarded.
		template<typename T>
		static Builder<T> Register(const std::string& name);

		// Registers the built-in components. Safe to call more than once.
		static void RegisterBuiltIns();

		static const std::vector<ComponentInfo>& GetAll();
		static const ComponentInfo* Find(const std::string& name);
		static const ComponentInfo* Find(ECS::ComponentTypeId typeId);

		// Field values as JSON: bool, number, string, or an array of numbers for vectors.
		static nlohmann::json FieldToJson(const FieldInfo& field, void* pComponent);
		// Throws std::runtime_error when the value does not fit the field.
		static void FieldFromJson(const FieldInfo& field, void* pComponent, const nlohmann::json& value);
		static nlohmann::json ComponentToJson(const ComponentInfo& info, void* pComponent);
		// Sets the fields present in 'object'. Throws, changing nothing, if a name is unknown or a value does not fit.
		static void ComponentFromJson(const ComponentInfo& info, void* pComponent, const nlohmann::json& object);
		// The checks of ComponentFromJson without a component to write to.
		static void ValidateComponentJson(const ComponentInfo& info, const nlohmann::json& object);

		static const char* GetTypeName(FieldType type);

	private:
		static ComponentInfo& AddOrReset(const std::string& name, ECS::ComponentTypeId typeId);
	};

	template<typename T>
	inline ComponentReflection::Builder<T> ComponentReflection::Register(const std::string& name)
	{
		ComponentInfo& info = AddOrReset(name, ECS::GetComponentTypeId<T>());
		info.add = [](ECS::Registry& registry, ECS::Entity entity) -> void* { return &registry.GetOrAdd<T>(entity); };
		return Builder<T>(info);
	}
}
