#pragma once

#include "ECS/Registry.h"
#include "ECS/System.h"
#include "Scene/Components.h"
#include "Scene/EntityRef.h"
#include "Scene/LevelCommands.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace RS
{
	/*
		A layer groups the root entities of a level. Each layer is the root of one tree of entities; children belong to
		the layer of their root. Layers are drawn in order, so the last layer is on top.
	*/
	struct Layer
	{
		LayerId					id = InvalidLayerId;
		std::string				name;
		bool					visible = true;
		bool					locked = false;	// Locked layers cannot be picked or dragged in the editor's canvas.
		std::vector<ECS::Entity> roots;			// In order; later roots are drawn on top.
	};

	// Whether the game the level belongs to is 2D or 3D. The level itself is always 3D; this tells tools how to show it:
	// the editor opens a 2D level in its orthographic view of the XY plane and a 3D level in its perspective view.
	enum class LevelDimension : uint8
	{
		TwoD,
		ThreeD,
	};

	const char* LevelDimensionToString(LevelDimension dimension);	// "2D" or "3D".
	// "2D" or "3D" (case does not matter). False, changing nothing, for anything else.
	bool LevelDimensionFromString(const std::string& text, LevelDimension& outDimension);

	// The light that is everywhere, and how bright meshes are shown (Scene/Lighting.h). Colors are sRGB.
	struct LightingSettings
	{
		glm::vec3	skyColor = glm::vec3(0.86f, 0.92f, 1.f);
		glm::vec3	groundColor = glm::vec3(0.62f, 0.58f, 0.54f);
		float		ambientIntensity = 0.25f;
		float		exposure = 0.f;		// In stops: 1 more is twice as bright.
	};

	// Settings of a level as a whole, saved with it (Scene/LevelSerializer.h).
	struct LevelSettings
	{
		LevelDimension dimension = LevelDimension::ThreeD;
		glm::vec3 gravity = glm::vec3(0.f, -9.81f, 0.f);	// Units per second squared, for physics.
		LightingSettings lighting;

		bool Is2D() const { return dimension == LevelDimension::TwoD; }
	};

	/*
		A level: the entities (in an ECS registry), the layers that order them, and the systems that update them. Every level
		has the systems in SystemRegistry.

		Create and destroy entities and change the hierarchy through the Level, not the registry directly, so the
		HierarchyComponent and the layers stay in step. Adding and removing other components on the registry is fine.
		Systems make these changes through GetCommands() instead, since they are not allowed while iterating.

			Level level("Main");
			LayerId layer = level.CreateLayer("Background");
			ECS::Entity e = level.CreateEntity("Sky", layer);
			level.GetRegistry().Add<SpriteComponent>(e).size = { 1920.f, 1080.f };
	*/
	class Level
	{
	public:
		explicit Level(const std::string& name);
		Level(const Level&) = delete;
		Level& operator=(const Level&) = delete;

		const std::string& GetName() const { return m_Name; }
		void SetName(const std::string& name) { m_Name = name; }

		LevelSettings& GetSettings() { return m_Settings; }
		const LevelSettings& GetSettings() const { return m_Settings; }

		ECS::Registry& GetRegistry() { return m_Registry; }
		const ECS::Registry& GetRegistry() const { return m_Registry; }
		ECS::SystemScheduler& GetSystems() { return m_Systems; }

		// Changes that are applied after each phase of an update (Scene/LevelCommands.h).
		LevelCommands& GetCommands() { return m_Commands; }

		// ------------------------------------------------- Running -------------------------------------------------
		// Starts and stops the systems. Until started, the level is being edited. Destroying a level does not stop it.
		void Start();
		void Stop();
		bool IsPlaying() const { return m_IsPlaying; }
		// One step of game rules. Does nothing while editing.
		void FixedUpdate(float fixedDeltaTime);
		// Once per frame. While editing only the systems that run while editing are updated. 'fixedFraction': see
		// ECS::SystemContext.
		void Update(float deltaTime, float fixedFraction = 1.f);
		// The same while the game's time is stopped: the systems get a delta time of 0.
		void UpdateStopped(float frameTime, float fixedFraction);
		// Instead of Update while the game is paused: updates the systems that run while editing.
		void UpdatePaused();

		// -------------------------------------------------- Layers --------------------------------------------------
		// 'index' -1 adds the layer last (on top).
		LayerId CreateLayer(const std::string& name, int32 index = -1);
		// Destroys the layer and all of its entities.
		bool DestroyLayer(LayerId layer);
		bool MoveLayer(LayerId layer, int32 newIndex);
		Layer* GetLayer(LayerId layer);
		const Layer* GetLayer(LayerId layer) const;
		int32 GetLayerIndex(LayerId layer) const;	// -1 if there is no such layer.
		const std::vector<Layer>& GetLayers() const { return m_Layers; }
		Layer* FindLayer(const std::string& name);

		// ------------------------------------------------- Entities -------------------------------------------------
		// A null 'parent' makes a root entity of 'layer'. With a parent, the entity goes in the parent's layer and
		// 'layer' is ignored. Returns a null entity if the layer or parent does not exist. 'id' is for loading: the entity
		// gets a new one if it is invalid or taken.
		ECS::Entity CreateEntity(const std::string& name, LayerId layer, ECS::Entity parent = ECS::NullEntity, EntityId id = InvalidEntityId);
		// Destroys the entity and all of its descendants. References to them stay, and resolve to nothing.
		void DestroyEntity(ECS::Entity entity);
		// Copies the entity and its descendants, next to the original. Returns the copy. References between the copied
		// entities refer to the copies; other references stay. The copy of a prefab instance is one too.
		ECS::Entity DuplicateEntity(ECS::Entity entity);
		// The same for several, where references between all of the copied entities refer to the copies. None may be below
		// another. Returns a copy for each.
		std::vector<ECS::Entity> DuplicateEntities(const std::vector<ECS::Entity>& entities);
		bool IsValid(ECS::Entity entity) const;

		// A new id that no entity of the level has.
		EntityId GenerateId() { return MakeId(); }
		// The entity's id (Scene/EntityRef.h). Also of one that LevelCommands::CreateEntity just made.
		EntityId GetId(ECS::Entity entity) const;
		EntityRef GetRef(ECS::Entity entity) const { return EntityRef{ GetId(entity) }; }
		// The entity that is referred to. Null if there is none, or it is not in the level (any more).
		ECS::Entity Resolve(EntityRef ref) const;

		// Makes 'entity' a child of 'parent' at 'index' among its children (-1: last). A null parent makes it a root
		// of its current layer. Fails if it would make a cycle. The local transform is kept.
		bool SetParent(ECS::Entity entity, ECS::Entity parent, int32 index = -1);
		// Makes 'entity' a root of 'layer' at 'index' (-1: last), together with its descendants.
		bool MoveToLayer(ECS::Entity entity, LayerId layer, int32 index = -1);
		// Moves the entity among its siblings (or among the roots of its layer).
		bool SetSiblingIndex(ECS::Entity entity, int32 index);
		int32 GetSiblingIndex(ECS::Entity entity) const;

		ECS::Entity GetParent(ECS::Entity entity) const;
		const std::vector<ECS::Entity>& GetChildren(ECS::Entity entity) const;
		LayerId GetLayerOf(ECS::Entity entity) const;
		// True if 'ancestor' is 'entity' or one of its ancestors.
		bool IsAncestorOf(ECS::Entity ancestor, ECS::Entity entity) const;

		const std::string& GetEntityName(ECS::Entity entity) const;
		void SetEntityName(ECS::Entity entity, const std::string& name);
		// The first entity with the name, depth first in draw order. Null if none.
		ECS::Entity FindEntity(const std::string& name) const;
		size_t GetEntityCount() const { return m_Registry.GetAliveCount(); }

		// Calls fn(entity, layer, depth) for every entity in draw order: layers in order, each tree depth first,
		// parents before their children.
		void ForEachInDrawOrder(const std::function<void(ECS::Entity, const Layer&, uint32 depth)>& fn) const;

	private:
		friend class LevelCommands;

		// Makes an entity of the registry part of the level. False, changing nothing, if the layer or parent does not exist.
		bool InitEntity(ECS::Entity entity, const std::string& name, LayerId layer, ECS::Entity parent);
		// Creates an entity of the registry with an id. It is not in the level until InitEntity.
		ECS::Entity CreateHandle(EntityId id = InvalidEntityId);
		void DestroyHandle(ECS::Entity entity);
		EntityId MakeId();
		void UpdateSystems(float deltaTime, bool isPlaying, float fixedFraction, float frameTime);
		std::vector<ECS::Entity>* GetSiblingList(ECS::Entity entity);
		void Detach(ECS::Entity entity);
		void SetLayerRecursive(ECS::Entity entity, LayerId layer);
		void CollectSubtree(ECS::Entity entity, std::vector<ECS::Entity>& out) const;
		// 'instance' and 'instanceCopy': the prefab instance that is copied and 'source' is in, if any.
		ECS::Entity DuplicateRecursive(ECS::Entity source, ECS::Entity newParent, LayerId layer, std::unordered_map<EntityId, EntityId>& outCopies,
			EntityId instance = InvalidEntityId, EntityId instanceCopy = InvalidEntityId);
		void VisitDrawOrder(ECS::Entity entity, const Layer& layer, uint32 depth, const std::function<void(ECS::Entity, const Layer&, uint32)>& fn) const;

	private:
		std::string				m_Name;
		LevelSettings			m_Settings;
		ECS::Registry			m_Registry;
		ECS::SystemScheduler	m_Systems;
		LevelCommands			m_Commands{ *this };
		bool					m_IsPlaying = false;
		std::vector<Layer>		m_Layers;
		LayerId					m_NextLayerId = 1;
		// Not a component: an entity made while systems iterate over the components needs its id at once.
		std::unordered_map<EntityId, ECS::Entity> m_EntitiesById;
		std::unordered_map<ECS::Entity, EntityId> m_Ids;
		uint64					m_RandomState;
	};
}
