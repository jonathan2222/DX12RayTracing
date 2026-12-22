#include "Catch2/catch_amalgamated.hpp"

#include "RSEngine.h"
#include "Assets/AssetFiles.h"
#include "Assets/AssetLibrary.h"
#include "Assets/AssetReferences.h"
#include "Core/CorePlatform.h"
#include "Core/JobSystem.h"
#include "Render/Material.h"
#include "Render/Renderer.h"
#include "Render/TextureCache.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Prefab.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <process.h>
#include <sstream>

using namespace RS;
using json = nlohmann::json;

namespace
{
	// An empty asset folder, and a level "Main" that is open and has no file.
	struct AssetScope
	{
		SceneManager* pScenes = SceneManager::Get();
		std::filesystem::path folder = std::filesystem::temp_directory_path() / ("RSAssetTest" + std::to_string(_getpid())); // Shards of the tests run at the same time.
		std::string previousData = Engine::GetDataFilePath(false);
		LayerId layer = InvalidLayerId;

		AssetScope()
		{
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder / "Assets");
			Engine::SetDataFilePath((folder / "Assets").generic_string() + "/");
			Materials::Clear();
			Prefabs::ClearCache();
			pScenes->Init();
			layer = pScenes->NewLevel("Main").GetLayers()[0].id;
		}
		~AssetScope()
		{
			pScenes->Release();
			Materials::Clear();
			Prefabs::ClearCache();
			Engine::SetDataFilePath(previousData);
			std::filesystem::remove_all(folder);
		}

		std::string Path(AssetKind kind, const std::string& name) { return Assets::GetFolder(kind) + name; }
		void Write(const std::string& path, const std::string& text)
		{
			std::filesystem::create_directories(std::filesystem::path(path).parent_path());
			std::ofstream(path, std::ios::binary) << text;
		}
		void Write(AssetKind kind, const std::string& name, const std::string& text = "x") { Write(Path(kind, name), text); }
		std::string Read(AssetKind kind, const std::string& name)
		{
			std::ostringstream text;
			text << std::ifstream(Path(kind, name), std::ios::binary).rdbuf();
			return text.str();
		}
		json ReadJson(AssetKind kind, const std::string& name) { return json::parse(Read(kind, name)); }
		bool Exists(AssetKind kind, const std::string& name) { return std::filesystem::exists(Path(kind, name)); }

		Level& GetLevel() { return *pScenes->GetActiveLevel(); }
		ECS::Registry& GetRegistry() { return GetLevel().GetRegistry(); }
		ECS::Entity AddSprite(const std::string& name, const std::string& texture)
		{
			const ECS::Entity entity = GetLevel().CreateEntity(name, GetLevel().GetLayers()[0].id);
			GetRegistry().Add<SpriteComponent>(entity).texture = texture;
			return entity;
		}
		std::string TextureOf(const std::string& entity) { return GetRegistry().Get<SpriteComponent>(GetLevel().FindEntity(entity)).texture; }
		void Move(const AssetId& asset, const std::string& to, AssetRenames* pRenames = nullptr)
		{
			std::string error;
			const bool isMoved = AssetFiles::Move(asset, to, &error, pRenames);
			INFO(error);
			REQUIRE(isMoved);
		}
		std::string MoveError(const AssetId& asset, const std::string& to)
		{
			std::string error;
			CHECK_FALSE(AssetFiles::Move(asset, to, &error));
			CHECK_FALSE(error.empty());
			return error;
		}
	};
}

TEST_CASE("Assets: kinds, names and folders", "[Assets]")
{
	AssetScope scope;
	CHECK(Assets::GetKinds().size() == 7);
	for (const AssetKindInfo& info : Assets::GetKinds())
	{
		CHECK(Assets::FindKind(info.name) == info.kind);
		for (const std::string& extension : info.extensions)
			CHECK(Assets::GetKindOfFile("Folder/File" + extension) == info.kind);
	}
	CHECK(Assets::GetKindOfFile("Main.LEVEL.json") == AssetKind::Level);
	CHECK_FALSE(Assets::GetKindOfFile("settings.json"));
	CHECK_FALSE(Assets::GetKindOfFile("notes.txt"));
	CHECK(Assets::GetLabel({ AssetKind::Prefab, "Enemies/Tank.prefab.json" }) == "Tank");
	CHECK(Assets::GetExtension(AssetKind::Texture, "A.PNG") == ".PNG");

	CHECK(Assets::NormalizeName(AssetKind::Texture, "Walls\\Brick.PNG") == "walls/brick.png");
	CHECK(Assets::NormalizeName(AssetKind::Mesh, "@Cube") == "@Cube");
	CHECK(Assets::NormalizeName(AssetKind::Level, "Worlds/One") == "worlds/one.level.json");
	CHECK(Assets::NormalizeName(AssetKind::Level, scope.Path(AssetKind::Level, "Worlds/One.level.json")) == "worlds/one.level.json");

	// The application's file comes first.
	scope.Write(AssetKind::Texture, "Mine.png");
	CHECK(Assets::FindFile({ AssetKind::Texture, "Mine.png" }) == scope.Path(AssetKind::Texture, "Mine.png"));
	CHECK(Assets::FindFile({ AssetKind::Texture, "None.png" }).empty());
	CHECK(Assets::HasEngineFolder());
}

TEST_CASE("Assets: a texture is renamed wherever it is used", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "Old.png");
	scope.Write(AssetKind::Texture, "Other.png");

	// A material, a prefab, an instance that overrides, and a component that this build does not know.
	Material material;
	material.baseColorTexture = "Old.png";
	REQUIRE(Materials::Create("Wall", material) == "Wall.material.json");
	scope.AddSprite("Tank", "Old.png");
	std::string error;
	REQUIRE(scope.pScenes->CreatePrefab(scope.GetLevel().FindEntity("Tank"), "Tank", &error));
	const ECS::Entity other = scope.AddSprite("Other", "Other.png");
	REQUIRE(scope.pScenes->CreatePrefab(other, "Other", &error));
	scope.GetRegistry().Get<SpriteComponent>(scope.GetLevel().FindEntity("Other")).texture = "old.PNG"; // An override, written in another way.
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));

	json document = scope.ReadJson(AssetKind::Level, "Main.level.json");
	document["layers"][0]["entities"].push_back({ { "id", 900 }, { "name", "Strange" },
		{ "components", { { "NotKnown", { { "Picture", "Old.png" }, { "Text", "Old" }, { "Deep", { { "List", { "Old.png", "Other.png" } } } } } } } } });
	scope.Write(AssetKind::Level, "Second.level.json", document.dump());

	const std::vector<AssetUse> uses = AssetFiles::FindUses({ AssetKind::Texture, "Old.png" });
	const auto count = [&](const std::string& file) { return std::count_if(uses.begin(), uses.end(), [&](const AssetUse& use) { return use.file == file; }); };
	CHECK(count("Materials/Wall.material.json") == 1);
	CHECK(count("Prefabs/Tank.prefab.json") == 1);
	CHECK(count("Prefabs/Other.prefab.json") == 0);
	CHECK(count("Levels/Main.level.json") == 1);
	CHECK(count("Levels/Second.level.json") == 3);
	CHECK(std::any_of(uses.begin(), uses.end(), [](const AssetUse& use) { return use.where == "Tank: Sprite.Texture"; }));

	AssetRenames renames;
	scope.Move({ AssetKind::Texture, "Old.png" }, "Walls/New", &renames); // It keeps its extension.
	CHECK(renames.Find(AssetKind::Texture, "OLD.png") == "Walls/New.png");
	CHECK_FALSE(scope.Exists(AssetKind::Texture, "Old.png"));
	CHECK(scope.Exists(AssetKind::Texture, "Walls/New.png"));
	CHECK(AssetFiles::FindUses({ AssetKind::Texture, "Old.png" }).empty());
	CHECK(AssetFiles::FindUses({ AssetKind::Texture, "Walls/New.png" }).size() == uses.size());

	CHECK(Materials::Get("Wall.material.json")->baseColorTexture == "Walls/New.png");
	CHECK(scope.TextureOf("Tank") == "Walls/New.png");
	CHECK(scope.TextureOf("Other") == "Walls/New.png");
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
	const json second = scope.ReadJson(AssetKind::Level, "Second.level.json");
	const json& strange = second["layers"][0]["entities"].back()["components"]["NotKnown"];
	CHECK(strange["Picture"] == "Walls/New.png");
	CHECK(strange["Text"] == "Old");
	CHECK(strange["Deep"]["List"] == json{ "Walls/New.png", "Other.png" });

	// The file on the disk is what the open level counts as saved.
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged());
	REQUIRE(scope.pScenes->LoadLevel("Main"));
	CHECK(scope.TextureOf("Tank") == "Walls/New.png");
	CHECK(scope.TextureOf("Other") == "Walls/New.png");
}

TEST_CASE("Assets: renaming keeps the unsaved changes of the open level", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "A.png");
	scope.AddSprite("Saved", "A.png");
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));
	scope.AddSprite("Unsaved", "A.png");
	REQUIRE(scope.pScenes->HasUnsavedChanges());

	scope.Move({ AssetKind::Texture, "A.png" }, "B.png");
	CHECK(scope.pScenes->HasUnsavedChanges());
	CHECK(scope.TextureOf("Saved") == "B.png");
	CHECK(scope.TextureOf("Unsaved") == "B.png");
	CHECK(scope.Read(AssetKind::Level, "Main.level.json").find("Unsaved") == std::string::npos);

	// Without them it is as in the file again.
	scope.GetLevel().DestroyEntity(scope.GetLevel().FindEntity("Unsaved"));
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged());
}

TEST_CASE("Assets: levels and prefabs are renamed", "[Assets]")
{
	AssetScope scope;
	scope.AddSprite("Tank", "");
	std::string error;
	REQUIRE(scope.pScenes->CreatePrefab(scope.GetLevel().FindEntity("Tank"), "Tank", &error));
	scope.GetRegistry().Get<SpriteComponent>(scope.GetLevel().FindEntity("Tank")).size = glm::vec2(7.f);
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));

	// The instance keeps what it overrides.
	scope.Move({ AssetKind::Prefab, "Tank.prefab.json" }, "Units/Panzer");
	const ECS::Entity tank = scope.GetLevel().FindEntity("Tank");
	REQUIRE(tank);
	CHECK(scope.GetRegistry().Get<PrefabInstanceComponent>(tank).prefab == "Units/Panzer.prefab.json");
	CHECK(scope.GetRegistry().Get<SpriteComponent>(tank).size == glm::vec2(7.f));
	CHECK_FALSE(Prefabs::Get("Units/Panzer.prefab.json")->isMissing);
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());

	// The open level goes on in the renamed file, with its name.
	scope.Move({ AssetKind::Level, "Main.level.json" }, "Worlds/First.level.json");
	CHECK(Assets::NormalizeName(AssetKind::Level, scope.pScenes->GetActiveLevelPath()) == "worlds/first.level.json");
	CHECK(scope.GetLevel().GetName() == "First");
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged());
	scope.AddSprite("New", "");
	REQUIRE(scope.pScenes->SaveActiveLevel());
	CHECK_FALSE(scope.Exists(AssetKind::Level, "Main.level.json"));
	CHECK(scope.Read(AssetKind::Level, "Worlds/First.level.json").find("\"New\"") != std::string::npos);
}

TEST_CASE("Assets: a prefab that is open is renamed", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "A.png");
	scope.AddSprite("Tank", "A.png");
	std::string error;
	REQUIRE(scope.pScenes->CreatePrefab(scope.GetLevel().FindEntity("Tank"), "Tank", &error));
	REQUIRE(scope.pScenes->LoadLevel(Prefabs::ResolvePath("Tank")));
	REQUIRE(scope.pScenes->IsEditingPrefab());
	scope.Move({ AssetKind::Prefab, "Tank.prefab.json" }, "Panzer");
	scope.Move({ AssetKind::Texture, "A.png" }, "B");
	CHECK(scope.pScenes->IsEditingPrefab());
	CHECK(scope.TextureOf("Tank") == "B.png");
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged());
	CHECK(scope.Exists(AssetKind::Prefab, "Panzer.prefab.json"));
}

TEST_CASE("Assets: folders move with everything in them", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "Walls/Brick.png");
	scope.Write(AssetKind::Texture, "Walls/Old/Stone.png");
	scope.Write(AssetKind::Texture, "Wallpaper.png");
	scope.AddSprite("Brick", "Walls/Brick.png");
	scope.AddSprite("Stone", "Walls/Old/Stone.png");
	scope.AddSprite("Paper", "Wallpaper.png");
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));
	CHECK(AssetFiles::FindUses({ AssetKind::Texture, "Walls" }).size() == 2);

	scope.MoveError({ AssetKind::Texture, "Walls" }, "Walls/In/Itself");
	scope.Move({ AssetKind::Texture, "Walls" }, "Surfaces/Hard");
	CHECK(scope.TextureOf("Brick") == "Surfaces/Hard/Brick.png");
	CHECK(scope.TextureOf("Stone") == "Surfaces/Hard/Old/Stone.png");
	CHECK(scope.TextureOf("Paper") == "Wallpaper.png");
	CHECK_FALSE(scope.Exists(AssetKind::Texture, "Walls"));

	std::string error;
	CHECK(AssetFiles::CreateFolder(AssetKind::Texture, "New/Empty", &error));
	CHECK_FALSE(AssetFiles::CreateFolder(AssetKind::Texture, "New/Empty", &error));
	scope.Move({ AssetKind::Texture, "New/Empty" }, "Filled");
	CHECK(scope.Exists(AssetKind::Texture, "Filled"));
}

TEST_CASE("Assets: what cannot be renamed stays as it is", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "A.png", "a");
	scope.Write(AssetKind::Texture, "B.png", "b");
	const AssetId a{ AssetKind::Texture, "A.png" };
	scope.MoveError(a, "B.png");
	scope.MoveError(a, "A.jpg");
	scope.MoveError(a, "../A.png");
	scope.MoveError(a, "C:/A.png");
	scope.MoveError(a, "What?.png");
	scope.MoveError(a, "");
	scope.MoveError({ AssetKind::Texture, "None.png" }, "C.png");
	CHECK(scope.Read(AssetKind::Texture, "A.png") == "a");
	CHECK(scope.Read(AssetKind::Texture, "B.png") == "b");

	// Only upper and lower case.
	scope.AddSprite("Sprite", "A.png");
	scope.Move(a, "a.png");
	CHECK(scope.TextureOf("Sprite") == "a.png");

	// The engine's files stay, and their names cannot be taken.
	AssetList list = AssetList::Scan();
	const auto engineFile = std::find_if(list.files.begin(), list.files.end(), [](const AssetFile& file) { return file.isEngine && file.id.kind == AssetKind::Texture; });
	REQUIRE(engineFile != list.files.end());
	scope.MoveError(engineFile->id, "Mine.png");
	if (engineFile->id.name.ends_with(".png"))
		scope.MoveError({ AssetKind::Texture, "a.png" }, engineFile->id.name);

	// While the level plays, nothing.
	scope.pScenes->StartPlaying();
	scope.MoveError({ AssetKind::Texture, "a.png" }, "C.png");
	scope.pScenes->StopPlaying();
}

TEST_CASE("Assets: a rename that fails changes nothing", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "A.png");
	Material material;
	material.baseColorTexture = "A.png";
	Materials::Create("First", material);
	Materials::Create("Second", material);
	const std::string before = scope.Read(AssetKind::Material, "First.material.json");

	// One of the files that use it cannot be written.
	const std::string locked = scope.Path(AssetKind::Material, "Second.material.json");
	std::filesystem::permissions(locked, std::filesystem::perms::owner_write | std::filesystem::perms::group_write | std::filesystem::perms::others_write, std::filesystem::perm_options::remove);
	scope.MoveError({ AssetKind::Texture, "A.png" }, "B.png");
	std::filesystem::permissions(locked, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
	CHECK(scope.Exists(AssetKind::Texture, "A.png"));
	CHECK_FALSE(scope.Exists(AssetKind::Texture, "B.png"));
	CHECK(scope.Read(AssetKind::Material, "First.material.json") == before);
	CHECK(Materials::Get("First.material.json")->baseColorTexture == "A.png");

	// Nor can one that is broken, if it names it.
	scope.Write(AssetKind::Level, "Broken.level.json", "{ \"Texture\": \"A.png\", ");
	scope.MoveError({ AssetKind::Texture, "A.png" }, "B.png");
	scope.Write(AssetKind::Level, "Broken.level.json", "{ \"Texture\": ");
	scope.Move({ AssetKind::Texture, "A.png" }, "B.png");
	CHECK(Materials::Get("First.material.json")->baseColorTexture == "B.png");
}

TEST_CASE("Assets: importing", "[Assets]")
{
	AssetScope scope;
	const std::string source = (scope.folder / "Source").generic_string();
	scope.Write(source + "/Brick.png", "new");
	scope.Write(source + "/Pack/Tree.fbx", "tree");
	scope.Write(source + "/Pack/Leaves/Leaf.PNG", "leaf");
	scope.Write(source + "/Pack/readme.txt", "text");
	scope.Write(AssetKind::Texture, "Walls/Brick.png", "old");

	const auto find = [](const AssetFiles::ImportPlan& plan, const AssetId& asset)
		{
			const auto it = std::find_if(plan.items.begin(), plan.items.end(), [&](const AssetFiles::ImportItem& item) { return item.asset == asset; });
			return it != plan.items.end() ? &*it : nullptr;
		};
	const AssetFiles::ImportPlan plan = AssetFiles::PlanImport({ source + "/Brick.png", source + "/Pack" }, { AssetKind::Texture, "Walls" });
	REQUIRE(plan.items.size() == 3);
	CHECK(plan.unsupported == std::vector<std::string>{ source + "/Pack/readme.txt" });
	REQUIRE(find(plan, { AssetKind::Texture, "Walls/Brick.png" }));
	CHECK(find(plan, { AssetKind::Texture, "Walls/Brick.png" })->exists);
	CHECK(find(plan, { AssetKind::Texture, "Walls/Pack/Leaves/Leaf.PNG" }));
	CHECK(find(plan, { AssetKind::Mesh, "Pack/Tree.fbx" }));

	CHECK(AssetFiles::Import(plan, AssetFiles::ExistingFiles::Skip).size() == 2);
	CHECK(scope.Read(AssetKind::Texture, "Walls/Brick.png") == "old");
	CHECK(scope.Read(AssetKind::Mesh, "Pack/Tree.fbx") == "tree");

	const AssetFiles::ImportPlan again = AssetFiles::PlanImport({ source + "/Brick.png" }, { AssetKind::Texture, "Walls" });
	CHECK(AssetFiles::Import(again, AssetFiles::ExistingFiles::KeepBoth) == std::vector<AssetId>{ { AssetKind::Texture, "Walls/Brick 2.png" } });
	CHECK(scope.Read(AssetKind::Texture, "Walls/Brick 2.png") == "new");
	CHECK(AssetFiles::Import(again, AssetFiles::ExistingFiles::Replace).size() == 1);
	CHECK(scope.Read(AssetKind::Texture, "Walls/Brick.png") == "new");

	// A file of the project itself is not harmed.
	const AssetFiles::ImportPlan own = AssetFiles::PlanImport({ scope.Path(AssetKind::Texture, "Walls/Brick.png") }, { AssetKind::Texture, "Walls" });
	AssetFiles::Import(own, AssetFiles::ExistingFiles::Replace);
	CHECK(scope.Read(AssetKind::Texture, "Walls/Brick.png") == "new");

	std::vector<std::string> errors;
	AssetFiles::ImportPlan missing;
	missing.items.push_back({ source + "/None.png", { AssetKind::Texture, "None.png" } });
	CHECK(AssetFiles::Import(missing, AssetFiles::ExistingFiles::Replace, &errors).empty());
	CHECK(errors.size() == 1);
}

TEST_CASE("Assets: new levels", "[Assets]")
{
	AssetScope scope;
	std::string error;
	CHECK(AssetFiles::CreateLevel("Worlds/Desert", LevelDimension::ThreeD, &error) == "Worlds/Desert.level.json");
	CHECK(AssetFiles::CreateLevel("Worlds/Desert", LevelDimension::TwoD, &error).empty());
	CHECK_FALSE(error.empty());
	CHECK(AssetFiles::CreateLevel("../Outside", LevelDimension::TwoD, &error).empty());
	REQUIRE(scope.pScenes->LoadLevel("Worlds/Desert"));
	CHECK(scope.GetLevel().GetName() == "Desert");
	CHECK_FALSE(scope.GetLevel().GetSettings().Is2D());
	CHECK(scope.GetLevel().GetLayers().size() == 1);
	// It is open, so it cannot be deleted, nor can its folder.
	CHECK_FALSE(AssetFiles::Delete({ AssetKind::Level, "Worlds/Desert.level.json" }, &error));
	CHECK_FALSE(AssetFiles::Delete({ AssetKind::Level, "Worlds" }, &error));
	CHECK(scope.Exists(AssetKind::Level, "Worlds/Desert.level.json"));
}

TEST_CASE("Assets: the library finds what changed", "[Assets]")
{
	using Change = AssetLibrary::Change;
	const AssetId a{ AssetKind::Texture, "A.png" }, b{ AssetKind::Texture, "B.png" };
	const auto makeList = [](std::vector<AssetFile> files) { return AssetList{ std::move(files), {} }; };
	AssetLibrary library;
	library.Apply(makeList({ { a, false, 10, 1 } }));
	CHECK(library.TakeChanges().empty()); // The first scan.
	const uint64 version = library.GetVersion();

	// B grows while it is written: reported when it is done.
	library.Apply(makeList({ { a, false, 10, 1 }, { b, false, 5, 2 } }));
	CHECK(library.GetVersion() != version);
	CHECK(library.TakeChanges().empty());
	library.Apply(makeList({ { a, false, 10, 1 }, { b, false, 50, 3 } }));
	CHECK(library.TakeChanges().empty());
	library.Apply(makeList({ { a, false, 10, 1 }, { b, false, 50, 3 } }));
	CHECK(library.TakeChanges() == std::vector<Change>{ { b, Change::Type::Added } });
	library.Apply(makeList({ { a, false, 10, 1 }, { b, false, 50, 3 } }));
	CHECK(library.TakeChanges().empty());

	library.Apply(makeList({ { a, false, 10, 7 } }));
	library.Apply(makeList({ { a, false, 10, 7 } }));
	const std::vector<Change> changes = library.TakeChanges();
	CHECK(changes == std::vector<Change>{ { a, Change::Type::Changed }, { b, Change::Type::Removed } });

	// Something that was gone for one scan only did not change.
	library.Apply(makeList({}));
	library.Apply(makeList({ { a, false, 10, 7 } }));
	library.Apply(makeList({ { a, false, 10, 7 } }));
	CHECK(library.TakeChanges().empty());
}

TEST_CASE("Assets: a scan lists files and folders", "[Assets]")
{
	AssetScope scope;
	scope.Write(AssetKind::Texture, "Walls/Brick.png");
	scope.Write(AssetKind::Texture, "notes.txt");
	scope.Write(AssetKind::Level, "Main.level.json", "{}");
	const AssetList list = AssetList::Scan();
	const auto hasFile = [&](const AssetId& id) { return std::any_of(list.files.begin(), list.files.end(), [&](const AssetFile& file) { return file.id == id && !file.isEngine; }); };
	CHECK(hasFile({ AssetKind::Texture, "Walls/Brick.png" }));
	CHECK(hasFile({ AssetKind::Level, "Main.level.json" }));
	CHECK_FALSE(hasFile({ AssetKind::Texture, "notes.txt" }));
	CHECK(std::find(list.folders.begin(), list.folders.end(), AssetFolder{ { AssetKind::Texture, "Walls" }, false }) != list.folders.end());
	CHECK(std::any_of(list.files.begin(), list.files.end(), [](const AssetFile& file) { return file.isEngine; }));

	// On its own.
	AssetLibrary library;
	const auto wait = [&]() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); library.Update(); };
	for (int i = 0; i < 100 && library.GetList().files.empty(); ++i)
		wait();
	CHECK(library.GetList() == list);
	scope.Write(AssetKind::Texture, "New.png");
	std::vector<AssetLibrary::Change> changes;
	for (int i = 0; i < 200 && changes.empty(); ++i)
	{
		wait();
		changes = library.TakeChanges();
	}
	CHECK(changes == std::vector<AssetLibrary::Change>{ { { AssetKind::Texture, "New.png" }, AssetLibrary::Change::Type::Added } });
}

TEST_CASE("Assets: files that changed are read again", "[Assets]")
{
	AssetScope scope;
	// A material that was changed outside, but not one that only has unsaved changes here.
	Materials::Create("Wall", Material{});
	const std::string name = "Wall.material.json";
	Material edited = *Materials::Get(name);
	edited.roughness = 0.25f;
	Materials::Set(name, edited);
	Assets::Reload({ AssetKind::Material, name });
	CHECK(Materials::Get(name)->roughness == 0.25f);
	Material outside;
	outside.roughness = 0.75f;
	scope.Write(AssetKind::Material, name, Materials::ToJson(outside).dump());
	Assets::Reload({ AssetKind::Material, name });
	CHECK(Materials::Get(name)->roughness == 0.75f);

	// A prefab.
	scope.AddSprite("Tank", "A.png");
	std::string error;
	REQUIRE(scope.pScenes->CreatePrefab(scope.GetLevel().FindEntity("Tank"), "Tank", &error));
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));
	Prefabs::Get("Tank");
	CHECK_FALSE(Prefabs::IsOutdated("Tank"));
	std::string text = scope.Read(AssetKind::Prefab, "Tank.prefab.json");
	text.replace(text.find("A.png"), 5, "B.png");
	scope.Write(AssetKind::Prefab, "Tank.prefab.json", text);
	CHECK(Prefabs::IsOutdated("Tank"));
	scope.pScenes->ReloadPrefabs();
	CHECK_FALSE(Prefabs::IsOutdated("Tank"));
	CHECK(scope.TextureOf("Tank") == "B.png");
	CHECK_FALSE(scope.pScenes->HasUnsavedChanges());

	// The open level.
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged());
	text = scope.Read(AssetKind::Level, "Main.level.json");
	scope.Write(AssetKind::Level, "Main.level.json", text + "\n");
	CHECK_FALSE(scope.pScenes->IsActiveFileChanged()); // It says the same.
	text.replace(text.find("\"Main\""), 6, "\"Else\"");
	scope.Write(AssetKind::Level, "Main.level.json", text);
	CHECK(scope.pScenes->IsActiveFileChanged());
}

TEST_CASE("Assets: names with letters outside of ASCII", "[Assets]")
{
	AssetScope scope;
	const std::string name = "Bl\xC3\xA5tt \xE6\x9C\xA8.png"; // UTF-8.
	scope.Write(AssetKind::Texture, "A.png");
	scope.AddSprite("Sprite", "A.png");
	REQUIRE(scope.pScenes->SaveActiveLevel("Main"));
	scope.Move({ AssetKind::Texture, "A.png" }, name);
	CHECK(scope.TextureOf("Sprite") == name);
	CHECK(std::filesystem::exists(std::filesystem::path(Assets::GetFolder(AssetKind::Texture)) / L"Bl\u00E5tt \u6728.png"));
	const AssetList list = AssetList::Scan();
	CHECK(std::any_of(list.files.begin(), list.files.end(), [&](const AssetFile& file) { return file.id.name == name; }));
	REQUIRE(scope.pScenes->LoadLevel("Main"));
	CHECK(scope.TextureOf("Sprite") == name);
	CHECK(AssetFiles::FindUses({ AssetKind::Texture, name }).size() == 1);
}
