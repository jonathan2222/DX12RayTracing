#pragma once

/*
	Describes components and their fields at runtime, so generic code can show, edit and convert them without knowing
	their C++ types: the editor's Properties panel, the scene.* remote commands and level files.

	Registering a component (the built-in ones are in ComponentReflection.cpp):

		ComponentReflection::Register<DoorComponent>("Door")
			.Field("Size", &DoorComponent::size).Tooltip("World units.")
			.Field("Color", &DoorComponent::color, FieldHint::Color)
			.Enum("Kind", &DoorComponent::kind, { {"Wood", DoorKind::Wood}, {"Iron", DoorKind::Iron} })
			.Field("Opens With", &DoorComponent::key)			// An EntityRef.
			.Group("Opening")									// For the fields after it.
			.Asset("Sound", &DoorComponent::sound, AssetKind::Sound)
			.Field("Speed", &DoorComponent::speed).Range(0.f, 10.f);

	A field can also be a list: a std::vector of any of these types, except bool.

	The names of fields and enum values are what tools and files use, so renaming one breaks them.

	What is not a component can be described too, with a ComponentInfo and a Builder of its own (Materials::GetInfo).
*/

#include "ECS/Registry.h"
#include "Maths/GLMDefines.h"
#include "Scene/EntityRef.h"

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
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
		Enum,		// Any enum, through FieldInfo::getEnum and setEnum.
		EntityRef,
		Asset,		// A std::string that names a file (FieldInfo::assetKind).
		List,		// A std::vector, through FieldInfo::pList.
	};

	// How a field should be edited. Does not change how it is stored.
	enum class FieldHint : uint8
	{
		None,
		Color,		// Vec3/Vec4: a color picker.
		Angle,		// Float/Vec3: degrees.
		CollisionLayer,	// String: a list of the project's collision layers.
		Multiline,	// String: can have several lines.
		Animation,	// String: a list of the animations that the entity's Animator can play.
		Joint,		// String: a list of the joints of the entity's mesh.
		ParentJoint,	// String: of the mesh of its parent.
	};

	// What an asset field names. Files are in the application's asset folder, else in the engine's.
	enum class AssetKind : uint8
	{
		Texture,	// A file in Textures, or a texture the application made ("@Name").
		Mesh,		// A file in Models, or a built-in mesh ("@Cube", ...).
		Level,		// A file in Levels, as SceneManager::RequestLevel takes it.
		Sound,		// A file in Audio.
		Prefab,		// A file in Prefabs, as LevelCommands::SpawnPrefab takes it.
		Material,	// A file in Materials (Render/Material.h).
		Font,		// A file in Fonts (Render/FontCache.h).
	};

	struct EnumValue
	{
		std::string	name;
		int64		value = 0;
	};

	struct ListInfo;

	struct FieldInfo
	{
		std::string							name;
		FieldType							type = FieldType::Float;
		FieldHint							hint = FieldHint::None;
		float								dragSpeed = 0.1f;
		// What the widgets allow, for numbers and the numbers of vectors. Files and remote commands can go beyond it.
		double								min = -std::numeric_limits<double>::infinity();
		double								max = std::numeric_limits<double>::infinity();
		std::string							tooltip;
		std::string							group;		// Fields with the same one are shown together. Empty: none.
		std::function<void*(void* pComponent)> access;	// Returns the field inside the component.

		std::vector<EnumValue>				enumValues;	// Enum.
		std::function<int64(const void* pField)> getEnum;
		std::function<bool(void* pField, int64 value)> setEnum;	// False if it does not fit the C++ type. Null: only checks.
		AssetKind							assetKind = AssetKind::Texture;	// Asset.
		std::shared_ptr<ListInfo>			pList;		// List.

		void* Get(void* pComponent) const { return access(pComponent); }
		bool HasRange() const { return min != -std::numeric_limits<double>::infinity() || max != std::numeric_limits<double>::infinity(); }
		const EnumValue* FindEnumValue(const std::string& valueName) const;
		const EnumValue* FindEnumValue(int64 value) const;	// Null if the value has no name.
	};

	// The elements of a list. 'pField' is what FieldInfo::Get returns for the list.
	struct ListInfo
	{
		// Describes one element. Use an element's address (At) as its component.
		FieldInfo											element;
		std::function<size_t(const void* pField)>			size;
		std::function<void(void* pField, size_t count)>		resize;
		std::function<void*(void* pField, size_t index)>	at;
		std::function<void(void* pField, size_t a, size_t b)> swap;

		void Remove(void* pField, size_t index) const;
		// Moves an element to 'to', and those in between by one.
		void Move(void* pField, size_t from, size_t to) const;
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
		template<typename M> struct ListTraits { using Element = M; static constexpr bool IsList = false; };
		template<typename E> struct ListTraits<std::vector<E>> { using Element = E; static constexpr bool IsList = true; };

	public:
		template<typename M> using ElementOf = typename ListTraits<M>::Element;	// Of a list; else the type itself.
		template<typename M> static constexpr bool IsList = ListTraits<M>::IsList;

		template<typename T>
		class Builder
		{
		public:
			explicit Builder(ComponentInfo& info) : m_Info(info) {}

			template<typename M>
			Builder& Field(const std::string& name, M T::* member, FieldHint hint = FieldHint::None, float dragSpeed = 0.1f)
			{
				FieldInfo field;
				field.type = DeduceType<ElementOf<M>>();
				field.hint = hint;
				field.dragSpeed = dragSpeed;
				return Add(name, member, std::move(field));
			}

			// An enum, or a list of them. It is saved by name, so its values can be reordered.
			template<typename M>
			Builder& Enum(const std::string& name, M T::* member, const std::vector<std::pair<const char*, ElementOf<M>>>& values)
			{
				using E = ElementOf<M>;
				static_assert(std::is_enum_v<E>, "ComponentReflection: Enum needs an enum.");
				FieldInfo field;
				field.type = FieldType::Enum;
				for (const auto& [valueName, value] : values)
					field.enumValues.push_back({ valueName, (int64)value });
				field.getEnum = [](const void* pField) { return (int64)*static_cast<const E*>(pField); };
				field.setEnum = [](void* pField, int64 value)
					{
						if ((int64)(E)value != value)
							return false;
						if (pField)
							*static_cast<E*>(pField) = (E)value;
						return true;
					};
				return Add(name, member, std::move(field));
			}

			// The name of a file: a std::string, or a list of them.
			template<typename M>
			Builder& Asset(const std::string& name, M T::* member, AssetKind kind)
			{
				static_assert(std::is_same_v<ElementOf<M>, std::string>, "ComponentReflection: Asset needs a std::string.");
				FieldInfo field;
				field.type = FieldType::Asset;
				field.assetKind = kind;
				return Add(name, member, std::move(field));
			}

			// These two describe the field before them.
			Builder& Range(double min, double max = std::numeric_limits<double>::infinity())
			{
				if (FieldInfo* pField = GetLast())
				{
					pField->min = min;
					pField->max = max;
					if (pField->pList)
					{
						pField->pList->element.min = min;
						pField->pList->element.max = max;
					}
				}
				return *this;
			}
			Builder& Tooltip(const std::string& text)
			{
				if (FieldInfo* pField = GetLast())
					pField->tooltip = text;
				return *this;
			}
			// The fields after it are shown under this title, until the next group.
			Builder& Group(const std::string& name) { m_Group = name; return *this; }

			Builder& UserAddable(bool addable) { m_Info.userAddable = addable; return *this; }
			Builder& ShowInProperties(bool show) { m_Info.showInProperties = show; return *this; }

		private:
			FieldInfo* GetLast()
			{
				RS_ASSERT(!m_Info.fields.empty(), "ComponentReflection: describe a field first.");
				return m_Info.fields.empty() ? nullptr : &m_Info.fields.back();
			}

			// 'field' describes the member, or an element of it if it is a list.
			template<typename M>
			Builder& Add(const std::string& name, M T::* member, FieldInfo field)
			{
				if constexpr (IsList<M>)
				{
					static_assert(!std::is_same_v<ElementOf<M>, bool>, "ComponentReflection: a list of bools is not supported.");
					auto pList = std::make_shared<ListInfo>();
					pList->element = std::move(field);
					pList->element.name = name;
					pList->element.access = [](void* pElement) { return pElement; };
					pList->size = [](const void* pField) { return static_cast<const M*>(pField)->size(); };
					pList->resize = [](void* pField, size_t count) { static_cast<M*>(pField)->resize(count); };
					pList->at = [](void* pField, size_t index) -> void* { return &(*static_cast<M*>(pField))[index]; };
					pList->swap = [](void* pField, size_t a, size_t b) { M& list = *static_cast<M*>(pField); std::swap(list[a], list[b]); };
					field = FieldInfo{};
					field.type = FieldType::List;
					field.pList = std::move(pList);
				}
				field.name = name;
				field.group = m_Group;
				field.access = [member](void* pComponent) -> void* { return &(static_cast<T*>(pComponent)->*member); };
				m_Info.fields.push_back(std::move(field));
				return *this;
			}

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
				else if constexpr (std::is_same_v<M, EntityRef>) return FieldType::EntityRef;
				else if constexpr (std::is_enum_v<M>) static_assert(sizeof(M) == 0, "ComponentReflection: use Enum for an enum.");
				else static_assert(sizeof(M) == 0, "ComponentReflection: unsupported field type.");
			}

			ComponentInfo& m_Info;
			std::string m_Group;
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

		// Field values as JSON: bool, number, string, or an array of numbers for vectors. An enum is the name of its value
		// (its number if it has no name), an entity reference the entity's id or null, and a list an array of its elements.
		static nlohmann::json FieldToJson(const FieldInfo& field, void* pComponent);
		// Throws std::runtime_error when the value does not fit the field.
		static void FieldFromJson(const FieldInfo& field, void* pComponent, const nlohmann::json& value);
		static nlohmann::json ComponentToJson(const ComponentInfo& info, void* pComponent);
		// Sets the fields present in 'object'. Throws, changing nothing, if a name is unknown or a value does not fit.
		static void ComponentFromJson(const ComponentInfo& info, void* pComponent, const nlohmann::json& object);
		// Sets the fields that are known and fit. Returns what is wrong with the others.
		static std::vector<std::string> ReadKnownFields(const ComponentInfo& info, void* pComponent, const nlohmann::json& object);
		// The checks of ComponentFromJson without a component to write to.
		static void ValidateComponentJson(const ComponentInfo& info, const nlohmann::json& object);

		// Changes the entity's references to a key of 'ids' to its value.
		static void RemapReferences(ECS::Registry& registry, ECS::Entity entity, const std::unordered_map<EntityId, EntityId>& ids);
		// Calls fn for each of the entity's references, also those in lists.
		static void VisitReferences(ECS::Registry& registry, ECS::Entity entity, const std::function<void(EntityRef&)>& fn);

		// For editing a field of several components at once. A part is one number of a vector; what is no vector has one.
		static int GetPartCount(const FieldInfo& field);
		static bool IsPartEqual(const FieldInfo& field, void* pComponentA, void* pComponentB, int part);
		static bool IsFieldEqual(const FieldInfo& field, void* pComponentA, void* pComponentB);
		static void CopyPart(const FieldInfo& field, void* pFrom, void* pTo, int part);
		static void CopyField(const FieldInfo& field, void* pFrom, void* pTo);

		static const char* GetTypeName(FieldType type);
		static const char* GetAssetKindName(AssetKind kind);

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
