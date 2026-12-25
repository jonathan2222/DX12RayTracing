#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "ECS/Registry.h"
#include "Core/Remote/RemoteControl.h"
#include "Project/GameModule.h"
#include "Project/Project.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>

using namespace RS;

namespace
{
	struct ThrusterComponent { float force = 2.f; };
	struct FakeMeshComponent { int32 value = 0; };

	class TestModule final : public GameModule
	{
	public:
		const char* GetName() const override { return "Test"; }
		void RegisterComponents() override { ComponentReflection::Register<ThrusterComponent>("Test Thruster").Field("Force", &ThrusterComponent::force); }
	};

	// A folder in the temporary folder, removed at the end.
	struct TestFolder
	{
		std::filesystem::path path = std::filesystem::temp_directory_path() / "RSProjectTest";

		TestFolder() { std::filesystem::create_directories(path); }
		~TestFolder()
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
		std::string Write(const std::string& name, const std::string& text) const
		{
			std::ofstream(path / name) << text;
			return (path / name).string();
		}
	};
}

TEST_CASE("Project files", "[Project]")
{
	const TestFolder folder;
	const std::string root = std::filesystem::absolute(folder.path).lexically_normal().generic_string() + "/";
	std::string error;

	const std::string full = folder.Write("Full.rsproject", R"({"format":"RSProject","version":1,"name":"My Game","module":"Mine",)"
		R"("assets":"Data/../Content","startLevel":"Main.level.json","later":{"x":1}})");
	std::optional<Project> project = Project::Load(full, &error);
	REQUIRE(project);
	CHECK(error.empty());
	CHECK(project->name == "My Game");
	CHECK(project->module == "Mine");
	CHECK(project->filePath == root + "Full.rsproject");
	CHECK(project->rootFolder == root);
	CHECK(project->assetFolder == root + "Content/");
	CHECK(project->startLevel == "Main.level.json");

	project = Project::Load(folder.Write("Small.rsproject", R"({"format":"RSProject","version":1})"));
	REQUIRE(project);
	CHECK(project->name == "Small");
	CHECK(project->module.empty());
	CHECK(project->assetFolder == root + "Assets/");
	CHECK(project->startLevel.empty());
	CHECK(project->window.maxRenderHeight == 0);

	project = Project::Load(folder.Write("Height.rsproject", R"({"format":"RSProject","version":1,"window":{"maxRenderHeight":720}})"));
	REQUIRE(project);
	CHECK(project->window.maxRenderHeight == 720);
	project->window.maxRenderHeight = 540;
	REQUIRE(project->Save());
	project = Project::Load(project->filePath);
	REQUIRE(project);
	CHECK(project->window.maxRenderHeight == 540);

	project = Project::Load(folder.Write("Outside.rsproject", R"({"format":"RSProject","version":1,"assets":"../Shared/"})"));
	REQUIRE(project);
	CHECK(project->assetFolder == std::filesystem::path(root + "../Shared/").lexically_normal().generic_string());

	const auto CheckRefused = [](const std::string& path)
	{
		std::string reason;
		CHECK_FALSE(Project::Load(path, &reason));
		CHECK_FALSE(reason.empty());
	};
	CheckRefused((folder.path / "Missing.rsproject").string());
	CheckRefused(folder.path.string());
	CheckRefused(folder.Write("Bad.rsproject", "not json"));
	CheckRefused(folder.Write("Bad.rsproject", "[]"));
	CheckRefused(folder.Write("Bad.rsproject", R"({"format":"RSLevel","version":1})"));
	CheckRefused(folder.Write("Bad.rsproject", R"({"format":1,"version":1})"));
	CheckRefused(folder.Write("Bad.rsproject", R"({"format":"RSProject"})"));
	CheckRefused(folder.Write("Bad.rsproject", R"({"format":"RSProject","version":2})"));
	CheckRefused(folder.Write("Bad.rsproject", R"({"format":"RSProject","version":1,"module":5})"));
}

TEST_CASE("Project paths", "[Project]")
{
	const std::string previousData = Engine::GetDataFilePath(false);
	const std::string previousInternal = Engine::GetDataFilePath(true);
	const std::string previousTemp = Engine::GetTempFilePath();

	const TestFolder folder;
	const std::optional<Project> project = Project::Load(folder.Write("Paths.rsproject", R"({"format":"RSProject","version":1})"));
	REQUIRE(project);
	project->Apply();
	CHECK(LevelSerializer::GetLevelsFolder() == project->rootFolder + "Assets/Levels/");
	CHECK(LevelSerializer::ResolvePath("Main") == project->rootFolder + "Assets/Levels/Main.level.json");
	CHECK(LevelSerializer::ResolvePath("Sub\\Main.level.json") == project->rootFolder + "Assets/Levels/Sub/Main.level.json");
	CHECK(LevelSerializer::ResolvePath(project->assetFolder + "Levels/Main.level.json") == project->rootFolder + "Assets/Levels/Main.level.json");
	CHECK(Engine::GetTempFilePath() == project->rootFolder + "Debug/Tmp/");
	CHECK(Engine::GetDataFilePath(true) == previousInternal);
	REQUIRE(Project::GetActive());
	CHECK(Project::GetActive()->name == "Paths");

	Engine::SetDataFilePath(previousData);
	Engine::SetTempFilePath(previousTemp);
}

TEST_CASE("Game module components", "[Project][Scene]")
{
	TestModule module;
	SceneManager* pScenes = SceneManager::Get();
	pScenes->Init(&module);

	Level& level = pScenes->NewLevel("Module");
	const ECS::Entity entity = level.CreateEntity("Ship", level.GetLayers().front().id);
	level.GetRegistry().Add<ThrusterComponent>(entity).force = 5.f;

	const nlohmann::json document = LevelSerializer::ToJson(level);
	CHECK(document["layers"][0]["entities"][0]["components"]["Test Thruster"]["Force"] == 5.f);
	LevelLoadResult loaded = LevelSerializer::FromJson(document);
	REQUIRE(loaded);
	CHECK(loaded.warnings.empty());
	const ThrusterComponent* pThruster = loaded.pLevel->GetRegistry().TryGet<ThrusterComponent>(loaded.pLevel->FindEntity("Ship"));
	REQUIRE(pThruster);
	CHECK(pThruster->force == 5.f);

#if RS_REMOTE_CONTROL_ENABLED
	const nlohmann::json response = RemoteControl::ExecuteForTest("scene.component_types");
	bool listed = false;
	for (const nlohmann::json& type : response["result"]["components"])
		listed |= type["name"] == "Test Thruster" && type["addable"] == true;
	CHECK(listed);
#endif
	pScenes->Release();
}

TEST_CASE("Component name clashes", "[Project][Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	const size_t count = ComponentReflection::GetAll().size();
	const Test::ErrorLogCounter errors;

	// Another type with a taken name.
	ComponentReflection::Register<FakeMeshComponent>("Mesh").Field("Value", &FakeMeshComponent::value).UserAddable(false);
	const ComponentInfo* pMesh = ComponentReflection::Find("Mesh");
	REQUIRE(pMesh);
	CHECK(pMesh->typeId == ECS::GetComponentTypeId<MeshComponent>());
	CHECK(pMesh->userAddable);
	CHECK(pMesh->FindField("Cast Shadows"));
	CHECK_FALSE(pMesh->FindField("Value"));
	ECS::Registry registry;
	const ECS::Entity entity = registry.Create();
	pMesh->add(registry, entity);
	CHECK(registry.Has<MeshComponent>(entity));
	CHECK_FALSE(registry.Has<FakeMeshComponent>(entity));

	// A type that already has another name.
	ComponentReflection::Register<MeshComponent>("Other Mesh");
	CHECK_FALSE(ComponentReflection::Find("Other Mesh"));
	CHECK(ComponentReflection::Find(ECS::GetComponentTypeId<MeshComponent>())->name == "Mesh");
#ifndef RS_CONFIG_PRODUCTION
	CHECK(errors.GetCount() == 2);
#endif

	// The same again is fine.
	ComponentReflection::RegisterBuiltIns();
	CHECK(ComponentReflection::GetAll().size() == count);
}
