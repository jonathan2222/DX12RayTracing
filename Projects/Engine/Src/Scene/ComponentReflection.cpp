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

	const EnumValue* FieldInfo::FindEnumValue(const std::string& valueName) const
	{
		for (const EnumValue& enumValue : enumValues)
		{
			if (enumValue.name == valueName)
				return &enumValue;
		}
		return nullptr;
	}

	const EnumValue* FieldInfo::FindEnumValue(int64 value) const
	{
		for (const EnumValue& enumValue : enumValues)
		{
			if (enumValue.value == value)
				return &enumValue;
		}
		return nullptr;
	}

	void ListInfo::Remove(void* pField, size_t index) const
	{
		const size_t count = size(pField);
		if (index >= count)
			return;
		Move(pField, index, count - 1);
		resize(pField, count - 1);
	}

	void ListInfo::Move(void* pField, size_t from, size_t to) const
	{
		const size_t count = size(pField);
		if (from >= count || to >= count)
			return;
		for (; from < to; ++from)
			swap(pField, from, from + 1);
		for (; from > to; --from)
			swap(pField, from, from - 1);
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
			.Field("Size", &SpriteComponent::size, FieldHint::None, 1.f).Tooltip("World units.")
			.Field("Color", &SpriteComponent::color, FieldHint::Color).Tooltip("Multiplied with the texture.")
			.Asset("Texture", &SpriteComponent::texture, AssetKind::Texture)
			.Field("Visible", &SpriteComponent::visible);

		Register<MeshComponent>("Mesh")
			.Asset("Mesh", &MeshComponent::mesh, AssetKind::Mesh)
			.Asset("Materials", &MeshComponent::materials, AssetKind::Material)
				.Tooltip("One for each material of the mesh. If the mesh has more, the last one is used for the rest.")
			.Asset("Texture", &MeshComponent::texture, AssetKind::Texture).Tooltip("Of what has no material.")
			.Field("Color", &MeshComponent::color, FieldHint::Color).Tooltip("Multiplied with the material or the texture.")
			.Field("Cast Shadows", &MeshComponent::castShadows)
			.Field("Visible", &MeshComponent::visible);

		Register<AnimatorComponent>("Animator")
			.Field("Animation", &AnimatorComponent::animation, FieldHint::Animation).Tooltip("The name of an animation in the file of the mesh, or in one of the Animation Files.")
			.Asset("Animation Files", &AnimatorComponent::animationFiles, AssetKind::Mesh)
				.Tooltip("More FBX files with animations. Their joints need the same names as those of the mesh.")
			.Field("Speed", &AnimatorComponent::speed, FieldHint::None, 0.01f).Tooltip("2: twice as fast. Below 0: backwards.")
			.Field("Loop", &AnimatorComponent::loop)
			.Field("Play On Start", &AnimatorComponent::playOnStart).Tooltip("Or else it waits in the first pose.")
			.Field("Layers", &AnimatorComponent::layers, FieldHint::Joint)
				.Tooltip("Names of joints, up to 3. Each is a layer in which the game can play an animation for that joint and all below it, such as spine_01 to aim while the legs walk.");

		Register<JointAttachmentComponent>("Joint Attachment")
			.Field("Joint", &JointAttachmentComponent::joint, FieldHint::ParentJoint)
				.Tooltip("The name of a joint of the parent's mesh, such as hand.R. The entity follows it, and its Transform is relative to it.\nThe parent needs an Animator.");

		Register<LightComponent>("Light")
			.Enum("Type", &LightComponent::type, { {"Directional", LightType::Directional}, {"Point", LightType::Point}, {"Spot", LightType::Spot} })
				.Tooltip("Directional: like the sun, the same everywhere.\nPoint: in every direction, like a bulb.\nSpot: a cone.\nIt shines away from the blue arrow, as a camera looks.")
			.Field("Color", &LightComponent::color, FieldHint::Color)
			.Field("Intensity", &LightComponent::intensity, FieldHint::None, 0.05f).Range(0.f).Tooltip("1 lights a white surface fully. For a point or a spot light that is right next to it.")
			.Field("Range", &LightComponent::range, FieldHint::None, 1.f).Range(0.f).Tooltip("How far a point or a spot light reaches, in world units.")
			.Field("Inner Angle", &LightComponent::innerAngle, FieldHint::Angle, 0.25f).Range(0.f, 179.f).Tooltip("Of a spot light: inside this cone it is brightest.")
			.Field("Outer Angle", &LightComponent::outerAngle, FieldHint::Angle, 0.25f).Range(0.1f, 179.f).Tooltip("Of a spot light: outside this cone it is dark.")
			.Field("Cast Shadows", &LightComponent::castShadows).Tooltip("Needs a GPU with ray tracing. Costs more.")
			.Field("Enabled", &LightComponent::enabled);

		Register<SoundComponent>("Sound")
			.Asset("File", &SoundComponent::file, AssetKind::Sound)
			.Field("Volume", &SoundComponent::volume, FieldHint::None, 0.005f).Range(0.f, 100.f).Tooltip("1: as in the file.")
			.Field("Pitch", &SoundComponent::pitch, FieldHint::None, 0.01f).Range(0.01f, 100.f).Tooltip("2: twice as fast, and an octave higher.")
			.Field("Loop", &SoundComponent::loop)
			.Field("Play On Start", &SoundComponent::playOnStart).Tooltip("Or else only when the game asks for it.")
			.Enum("Volume Group", &SoundComponent::group, { {"Effects", SoundGroup::Effects}, {"Music", SoundGroup::Music}, {"Interface", SoundGroup::Interface} })
				.Tooltip("The game can turn each group up or down, for example from its options.")
			.Field("Low Pass", &SoundComponent::lowPass, FieldHint::None, 20.f).Range(0.f, 24000.f)
				.Tooltip("Hz. What is higher is made softer, which sounds muffled. 0: off.")
			.Field("3D", &SoundComponent::is3D).Tooltip("It comes from where the entity is, and fades with the distance.")
			.Field("Min Distance", &SoundComponent::minDistance, FieldHint::None, 0.1f).Range(0.f).Tooltip("Of a 3D sound: full volume up to here.")
			.Field("Max Distance", &SoundComponent::maxDistance, FieldHint::None, 0.5f).Range(0.f).Tooltip("Of a 3D sound: silent from here on.");

		Register<TextComponent>("Text")
			.Field("Text", &TextComponent::text, FieldHint::Multiline)
			.Asset("Font", &TextComponent::font, AssetKind::Font)
			.Field("Size", &TextComponent::size, FieldHint::None, 0.5f).Range(0.f).Tooltip("The height of the font. World units, or pixels in a picture of 1920 x 1080 for UI.")
			.Field("Color", &TextComponent::color, FieldHint::Color)
			.Enum("Align", &TextComponent::align, { {"Left", TextAlign::Left}, {"Center", TextAlign::Center}, {"Right", TextAlign::Right} })
			.Enum("Vertical Align", &TextComponent::verticalAlign, { {"Top", TextVerticalAlign::Top}, {"Middle", TextVerticalAlign::Middle}, {"Bottom", TextVerticalAlign::Bottom} })
			.Field("Wrap", &TextComponent::wrap).Tooltip("Break lines that are too long: for the UI element, or for the Wrap Width in the world.")
			.Field("Wrap Width", &TextComponent::wrapWidth, FieldHint::None, 1.f).Range(0.f).Tooltip("World units. Not used by UI.")
			.Field("Line Spacing", &TextComponent::lineSpacing, FieldHint::None, 0.01f).Range(0.f)
			.Field("Visible", &TextComponent::visible);

		Register<UIElementComponent>("UI Element")
			.Field("Anchor Min", &UIElementComponent::anchorMin, FieldHint::None, 0.005f)
				.Tooltip("Where the element is held in its parent, or in the picture. (0, 0) is the top left corner and (1, 1) the bottom right one.\n"
					"When Anchor Min and Max differ, the element grows and shrinks with that part of the parent.")
			.Field("Anchor Max", &UIElementComponent::anchorMax, FieldHint::None, 0.005f)
			.Field("Pivot", &UIElementComponent::pivot, FieldHint::None, 0.005f).Tooltip("The point of the element that Position places. (0, 0) is its top left corner.")
			.Field("Position", &UIElementComponent::position, FieldHint::None, 1.f).Tooltip("Of the pivot, from the anchors. Pixels in a picture of 1920 x 1080. Down is positive.")
			.Field("Size", &UIElementComponent::size, FieldHint::None, 1.f).Tooltip("When the anchors differ: how much larger than the part between them.")
			.Field("Visible", &UIElementComponent::visible).Tooltip("Off: hides everything below it too.")
			.Field("Blocks Input", &UIElementComponent::blocksInput).Tooltip("What is behind it cannot be clicked or chosen. For the background of a menu.");

		Register<UIImageComponent>("UI Image")
			.Asset("Texture", &UIImageComponent::texture, AssetKind::Texture)
			.Field("Color", &UIImageComponent::color, FieldHint::Color).Tooltip("Multiplied with the texture.");

		Register<UIProgressBarComponent>("UI Progress Bar")
			.Field("Value", &UIProgressBarComponent::value, FieldHint::None, 0.005f).Range(0.f, 1.f)
			.Field("Color", &UIProgressBarComponent::color, FieldHint::Color).Tooltip("Of the filled part. A UI Image is the background.")
			.Asset("Texture", &UIProgressBarComponent::texture, AssetKind::Texture)
			.Enum("Direction", &UIProgressBarComponent::direction, { {"Right", UIFillDirection::Right}, {"Left", UIFillDirection::Left},
				{"Up", UIFillDirection::Up}, {"Down", UIFillDirection::Down} }).Tooltip("Where it goes as it fills.");

		Register<UIButtonComponent>("UI Button")
			.Field("Action", &UIButtonComponent::action).Tooltip("The game asks for this name: UISystem::WasClicked(context, \"Play\").")
			.Field("Enabled", &UIButtonComponent::enabled)
			.Field("Focus Color", &UIButtonComponent::focusColor, FieldHint::Color).Tooltip("Of the UI Image, when the mouse is over it or a key or a gamepad chose it.")
			.Field("Pressed Color", &UIButtonComponent::pressedColor, FieldHint::Color)
			.Field("Disabled Color", &UIButtonComponent::disabledColor, FieldHint::Color);

		Register<ListenerComponent>("Listener")
			.Field("Active", &ListenerComponent::active).Tooltip("3D sounds are heard from here. Without a listener: from the camera.");

		Register<CameraComponent>("Camera")
			.Field("Active", &CameraComponent::active)
			.Field("Priority", &CameraComponent::priority).Tooltip("The active camera with the highest one is used.")
			.Field("Orthographic", &CameraComponent::orthographic)
			.Field("Field Of View", &CameraComponent::fieldOfView, FieldHint::Angle, 0.25f).Range(1.f, 179.f)
				.Tooltip("From bottom to top. Used unless the camera is orthographic.")
			.Field("Orthographic Size", &CameraComponent::orthographicSize, FieldHint::None, 1.f).Range(0.01f)
				.Tooltip("World units from bottom to top. Used if the camera is orthographic.")
			.Field("Near", &CameraComponent::nearPlane, FieldHint::None, 0.1f).Range(0.001f)
				.Tooltip("What is nearer is not drawn. Not used by an orthographic camera in a 2D level.")
			.Field("Far", &CameraComponent::farPlane, FieldHint::None, 10.f).Range(0.001f)
				.Tooltip("What is farther is not drawn. Not used by an orthographic camera in a 2D level.")
			.Field("Clear Color", &CameraComponent::clearColor, FieldHint::Color);

		Register<PostProcessComponent>("Post Process")
			.Field("Effect", &PostProcessComponent::effect).Tooltip("The name of one that the game's code registers. It draws the meshes in the look of the game.")
			.Asset("Texture", &PostProcessComponent::texture, AssetKind::Texture)
			.Field("Parameters A", &PostProcessComponent::parametersA, FieldHint::None, 0.01f).Tooltip("What they mean is up to the effect.")
			.Field("Parameters B", &PostProcessComponent::parametersB, FieldHint::None, 0.01f)
			.Field("Parameters C", &PostProcessComponent::parametersC, FieldHint::None, 0.01f)
			.Field("Parameters D", &PostProcessComponent::parametersD, FieldHint::None, 0.01f)
			.Field("Enabled", &PostProcessComponent::enabled);

		Register<ColliderComponent>("Collider")
			.Enum("Shape", &ColliderComponent::shape, { {"Box", ColliderShape::Box}, {"Sphere", ColliderShape::Sphere},
				{"Capsule", ColliderShape::Capsule}, {"Cylinder", ColliderShape::Cylinder}, {"Convex Hull", ColliderShape::ConvexHull},
				{"Mesh", ColliderShape::Mesh} }).Tooltip("Mesh is for what does not move: a moving body gets the convex hull instead.")
			.Field("Offset", &ColliderComponent::offset, FieldHint::None, 0.01f).Tooltip("Of its center from the entity.")
			.Field("Size", &ColliderComponent::size, FieldHint::None, 0.01f).Range(0.f).Tooltip("Of a box.")
			.Field("Radius", &ColliderComponent::radius, FieldHint::None, 0.01f).Range(0.f).Tooltip("Of a sphere, a capsule or a cylinder.")
			.Field("Height", &ColliderComponent::height, FieldHint::None, 0.01f).Range(0.f).Tooltip("Of a capsule or a cylinder, from end to end.")
			.Asset("Mesh", &ColliderComponent::mesh, AssetKind::Mesh).Tooltip("Of a convex hull or a mesh. Empty: the mesh the entity shows.")
			.Field("Friction", &ColliderComponent::friction, FieldHint::None, 0.01f).Range(0.f)
			.Field("Bounciness", &ColliderComponent::bounciness, FieldHint::None, 0.01f).Range(0.f, 1.f)
				.Tooltip("0: does not bounce. 1: bounces without losing speed.")
			.Field("Trigger", &ColliderComponent::isTrigger).Tooltip("Reports what is inside, and does not stop it.")
			.Field("Layer", &ColliderComponent::layer, FieldHint::CollisionLayer)
				.Tooltip("What it collides with is set in the Physics window. The colliders of one body have one layer: that of the first.");

		Register<RigidBodyComponent>("Rigid Body")
			.Enum("Motion", &RigidBodyComponent::motion, { {"Dynamic", RigidBodyMotion::Dynamic}, {"Kinematic", RigidBodyMotion::Kinematic} })
				.Tooltip("Dynamic: physics moves it.\nKinematic: the game moves it, and it pushes what is in the way.")
			.Field("Mass", &RigidBodyComponent::mass, FieldHint::None, 0.1f).Range(0.001f).Tooltip("Kilograms.")
			.Field("Gravity Scale", &RigidBodyComponent::gravityScale, FieldHint::None, 0.01f)
			.Field("Linear Damping", &RigidBodyComponent::linearDamping, FieldHint::None, 0.01f).Range(0.f).Tooltip("How fast it slows down by itself.")
			.Field("Angular Damping", &RigidBodyComponent::angularDamping, FieldHint::None, 0.01f).Range(0.f).Tooltip("How fast it stops turning by itself.")
			.Field("Continuous", &RigidBodyComponent::continuous).Tooltip("Does not pass through thin things at high speed. Costs more.")
			.Field("Interpolate", &RigidBodyComponent::interpolate)
				.Tooltip("Draws it between two fixed updates, so it moves evenly. Turn it off for a body the game moves in every frame.")
			.Field("Linear Velocity", &RigidBodyComponent::linearVelocity, FieldHint::None, 0.1f).Tooltip("Units per second. What it starts with.")
			.Field("Angular Velocity", &RigidBodyComponent::angularVelocity, FieldHint::None, 0.1f).Tooltip("Radians per second. What it starts with.")
			.Group("Locked Axes")
			.Field("Lock Position X", &RigidBodyComponent::lockPositionX)
			.Field("Lock Position Y", &RigidBodyComponent::lockPositionY)
			.Field("Lock Position Z", &RigidBodyComponent::lockPositionZ)
			.Field("Lock Rotation X", &RigidBodyComponent::lockRotationX)
			.Field("Lock Rotation Y", &RigidBodyComponent::lockRotationY)
			.Field("Lock Rotation Z", &RigidBodyComponent::lockRotationZ);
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
		case FieldType::String:
		case FieldType::Asset:	return *static_cast<std::string*>(pField);
		case FieldType::Enum:
		{
			const int64 value = field.getEnum(pField);
			const EnumValue* pValue = field.FindEnumValue(value);
			return pValue ? nlohmann::json(pValue->name) : nlohmann::json(value);
		}
		case FieldType::EntityRef:
		{
			const EntityRef& ref = *static_cast<EntityRef*>(pField);
			return ref.IsNull() ? nlohmann::json(nullptr) : nlohmann::json(ref.id);
		}
		case FieldType::List:
		{
			nlohmann::json list = nlohmann::json::array();
			const size_t count = field.pList->size(pField);
			for (size_t i = 0; i < count; ++i)
				list.push_back(FieldToJson(field.pList->element, field.pList->at(pField, i)));
			return list;
		}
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
			case FieldType::Asset:
				if (!value.is_string())
					throw std::runtime_error("Field '" + field.name + "' needs a string.");
				if (pField) *static_cast<std::string*>(pField) = value.get<std::string>();
				break;
			case FieldType::Enum:
			{
				if (value.is_number_integer())
				{
					if (!field.setEnum(pField, value.get<int64>()))
						throw std::runtime_error("Field '" + field.name + "' cannot be " + value.dump() + ".");
					break;
				}
				const EnumValue* pValue = value.is_string() ? field.FindEnumValue(value.get<std::string>()) : nullptr;
				if (!pValue)
				{
					std::string names;
					for (const EnumValue& enumValue : field.enumValues)
						names += (names.empty() ? "\"" : ", \"") + enumValue.name + "\"";
					throw std::runtime_error("Field '" + field.name + "' needs one of " + names + ".");
				}
				field.setEnum(pField, pValue->value);
				break;
			}
			case FieldType::EntityRef:
			{
				EntityRef ref;
				if (!value.is_null())
				{
					const bool fits = value.is_number_unsigned() ? value.get<uint64>() <= MaxEntityId : value.is_number_integer() && value.get<int64>() >= 0;
					if (!fits)
						throw std::runtime_error("Field '" + field.name + "' needs the id of an entity, or null.");
					ref.id = value.get<EntityId>();
				}
				if (pField) *static_cast<EntityRef*>(pField) = ref;
				break;
			}
			case FieldType::List:
			{
				if (!value.is_array())
					throw std::runtime_error("Field '" + field.name + "' needs an array.");
				const ListInfo& list = *field.pList;
				for (const nlohmann::json& element : value) // First, so a bad element changes nothing.
					ReadField(list.element, nullptr, element);
				if (pField)
				{
					list.resize(pField, value.size());
					for (size_t i = 0; i < value.size(); ++i)
						ReadField(list.element, list.at(pField, i), value[i]);
				}
				break;
			}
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

	std::vector<std::string> ComponentReflection::ReadKnownFields(const ComponentInfo& info, void* pComponent, const nlohmann::json& object)
	{
		std::vector<std::string> warnings;
		for (auto it = object.begin(); it != object.end(); ++it)
		{
			const FieldInfo* pField = info.FindField(it.key());
			if (!pField)
			{
				warnings.push_back("'" + info.name + "' has no field '" + it.key() + "'.");
				continue;
			}
			try
			{
				FieldFromJson(*pField, pComponent, it.value());
			}
			catch (const std::exception& e)
			{
				warnings.push_back(e.what());
			}
		}
		return warnings;
	}

	void ComponentReflection::RemapReferences(ECS::Registry& registry, ECS::Entity entity, const std::unordered_map<EntityId, EntityId>& ids)
	{
		VisitReferences(registry, entity, [&ids](EntityRef& ref)
			{
				if (const auto it = ids.find(ref.id); it != ids.end())
					ref.id = it->second;
			});
	}

	void ComponentReflection::VisitReferences(ECS::Registry& registry, ECS::Entity entity, const std::function<void(EntityRef&)>& fn)
	{
		for (const ComponentInfo& info : GetInfos())
		{
			void* pComponent = registry.GetRaw(entity, info.typeId);
			if (!pComponent)
				continue;
			for (const FieldInfo& field : info.fields)
			{
				if (field.type == FieldType::EntityRef)
					fn(*static_cast<EntityRef*>(field.Get(pComponent)));
				else if (field.type == FieldType::List && field.pList->element.type == FieldType::EntityRef)
				{
					void* pField = field.Get(pComponent);
					for (size_t i = field.pList->size(pField); i-- > 0;)
						fn(*static_cast<EntityRef*>(field.pList->at(pField, i)));
				}
			}
		}
	}

	int ComponentReflection::GetPartCount(const FieldInfo& field)
	{
		return field.type == FieldType::Vec2 ? 2 : field.type == FieldType::Vec3 ? 3 : field.type == FieldType::Vec4 ? 4 : 1;
	}

	bool ComponentReflection::IsPartEqual(const FieldInfo& field, void* pComponentA, void* pComponentB, int part)
	{
		const void* pA = field.Get(pComponentA);
		const void* pB = field.Get(pComponentB);
		switch (field.type)
		{
		case FieldType::Bool:	return *static_cast<const bool*>(pA) == *static_cast<const bool*>(pB);
		case FieldType::Int:	return *static_cast<const int32*>(pA) == *static_cast<const int32*>(pB);
		case FieldType::Float:
		case FieldType::Vec2:
		case FieldType::Vec3:
		case FieldType::Vec4:	return static_cast<const float*>(pA)[part] == static_cast<const float*>(pB)[part];
		case FieldType::String:
		case FieldType::Asset:	return *static_cast<const std::string*>(pA) == *static_cast<const std::string*>(pB);
		case FieldType::Enum:	return field.getEnum(pA) == field.getEnum(pB);
		case FieldType::EntityRef: return *static_cast<const EntityRef*>(pA) == *static_cast<const EntityRef*>(pB);
		case FieldType::List:	return FieldToJson(field, pComponentA) == FieldToJson(field, pComponentB);
		}
		return false;
	}

	bool ComponentReflection::IsFieldEqual(const FieldInfo& field, void* pComponentA, void* pComponentB)
	{
		for (int part = 0; part < GetPartCount(field); ++part)
		{
			if (!IsPartEqual(field, pComponentA, pComponentB, part))
				return false;
		}
		return true;
	}

	void ComponentReflection::CopyPart(const FieldInfo& field, void* pFrom, void* pTo, int part)
	{
		const void* pSource = field.Get(pFrom);
		void* pTarget = field.Get(pTo);
		switch (field.type)
		{
		case FieldType::Bool:	*static_cast<bool*>(pTarget) = *static_cast<const bool*>(pSource); break;
		case FieldType::Int:	*static_cast<int32*>(pTarget) = *static_cast<const int32*>(pSource); break;
		case FieldType::Float:
		case FieldType::Vec2:
		case FieldType::Vec3:
		case FieldType::Vec4:	static_cast<float*>(pTarget)[part] = static_cast<const float*>(pSource)[part]; break;
		case FieldType::String:
		case FieldType::Asset:	*static_cast<std::string*>(pTarget) = *static_cast<const std::string*>(pSource); break;
		case FieldType::Enum:	field.setEnum(pTarget, field.getEnum(pSource)); break;
		case FieldType::EntityRef: *static_cast<EntityRef*>(pTarget) = *static_cast<const EntityRef*>(pSource); break;
		case FieldType::List:	FieldFromJson(field, pTo, FieldToJson(field, pFrom)); break;
		}
	}

	void ComponentReflection::CopyField(const FieldInfo& field, void* pFrom, void* pTo)
	{
		for (int part = 0; part < GetPartCount(field); ++part)
			CopyPart(field, pFrom, pTo, part);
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
		case FieldType::Enum:	return "enum";
		case FieldType::EntityRef: return "entity";
		case FieldType::Asset:	return "asset";
		case FieldType::List:	return "list";
		}
		return "unknown";
	}

	const char* ComponentReflection::GetAssetKindName(AssetKind kind)
	{
		switch (kind)
		{
		case AssetKind::Texture: return "texture";
		case AssetKind::Mesh:	return "mesh";
		case AssetKind::Level:	return "level";
		case AssetKind::Sound:	return "sound";
		case AssetKind::Prefab:	return "prefab";
		case AssetKind::Material: return "material";
		case AssetKind::Font: return "font";
		}
		return "unknown";
	}
}
