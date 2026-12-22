#pragma once

#include <nlohmann/json_fwd.hpp>

#include <initializer_list>
#include <string>
#include <vector>

/*
	What collides with what, by name. A collider is in one layer (ColliderComponent::layer).

	The layers of a game are in "Physics.json" in its asset folder, which the editor's "Physics" window edits:

		{
			"format": "RSPhysics",
			"version": 1,
			"layers": [
				{ "name": "Default" },
				{ "name": "Player", "ignores": [ "Debris" ] },	// Each pair once, on either of the two.
				{ "name": "Debris", "ignores": [ "Debris" ] }
			]
		}

	The first layer is always "Default". A collider with a layer that does not exist is in it.
*/
namespace RS
{
	struct CollisionLayer
	{
		std::string name;
		uint32 mask = ~0u;	// A bit for each layer it collides with.

		bool operator==(const CollisionLayer&) const = default;
	};

	namespace CollisionLayers
	{
		inline constexpr const char* FormatName = "RSPhysics";
		inline constexpr int FormatVersion = 1;
		inline constexpr const char* DefaultName = "Default";
		inline constexpr uint32 MaxCount = 32;
		inline constexpr uint32 AllMask = ~0u;

		// ------------------------------------------------- For games -------------------------------------------------
		// For the queries of a PhysicsWorld: a bit for each of the layers. An unknown one is logged once and left out.
		uint32 GetMask(std::initializer_list<const char*> names);
		uint32 GetMask(const std::string& name);

		// ------------------------------------------------- The layers -------------------------------------------------
		// Never empty.
		const std::vector<CollisionLayer>& GetLayers();
		// Adds "Default" if it is missing. A pair that one of the two ignores is ignored by both.
		void SetLayers(std::vector<CollisionLayer> layers);
		int32 FindIndex(const std::string& name);	// -1 if there is none.
		// Changes 'layers', not the project's.
		void SetCollides(std::vector<CollisionLayer>& layers, size_t a, size_t b, bool collides);
		// Without the layer. The bits of the ones after it move down.
		void RemoveLayer(std::vector<CollisionLayer>& layers, size_t index);
		// Another number each time the layers change.
		uint32 GetVersion();

		nlohmann::json ToJson();
		// Replaces the layers. On failure nothing changes, and 'pError' says why.
		bool FromJson(const nlohmann::json& document, std::string* pError = nullptr, std::vector<std::string>* pWarnings = nullptr);

		// "Physics.json" in the application's asset folder.
		std::string GetFilePath();
		// Without a file there is only "Default". SceneManager::Init calls it.
		bool Load();
		bool Save(std::string* pError = nullptr);
		void Clear();
		// What was wrong with the file in Load. Saving loses what the warnings are about.
		const std::string& GetLoadError();
		const std::vector<std::string>& GetLoadWarnings();
	}
}
