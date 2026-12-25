#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Assets/AssetFiles.h"
#include "Core/AppIcon.h"
#include "Core/ImageScaling.h"
#include "Core/CorePlatform.h"
#include "Core/Process.h"
#include "Graphics/RHI/ShaderPack.h"
#include "Project/BuildJob.h"
#include "Project/BuildTools.h"
#include "Project/GameBuilder.h"
#include "Project/GamePackage.h"
#include "Project/GameTemplate.h"
#include "Project/PackagedGame.h"
#include "Project/Project.h"
#include "Render/FontCache.h"
#include "Render/Material.h"
#include "Scene/ComponentReflection.h"
#include "Scene/LevelSerializer.h"
#include "Scene/SceneManager.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <process.h>
#include <shellapi.h>
#include <sstream>

using namespace RS;
using json = nlohmann::json;

namespace
{
	// The folders of a small game, and of an engine. The name has a space and a letter outside of ASCII, as players' have.
	struct BuildScope
	{
		std::filesystem::path folder = std::filesystem::temp_directory_path() / Utils::ToWString("RS Build T\xC3\xA5st \xE6\x97\xA5 " + std::to_string(_getpid()));
		std::string root = folder.generic_string() + "/";
		std::string previousData = Engine::GetDataFilePath(false);
		std::string previousInternal = Engine::GetDataFilePath(true);
		std::string previousTemp = Engine::GetTempFilePath();

		BuildScope()
		{
			CorePlatform::UseUtf8Paths();
			root = Utils::ReplaceAll(Utils::ToString(folder.wstring()), "\\", "/") + "/";
			std::filesystem::remove_all(folder);
			std::filesystem::create_directories(folder / "Engine/Assets");
			ComponentReflection::RegisterBuiltIns();
		}
		~BuildScope()
		{
			Engine::SetDataFilePath(previousData);
			Engine::SetInternalDataFilePath(previousInternal);
			Engine::SetTempFilePath(previousTemp);
			Materials::Clear();
			std::error_code ec;
			std::filesystem::remove_all(folder, ec);
		}

		void Write(const std::string& name, const std::string& text = "x")
		{
			const std::filesystem::path path(root + name);
			std::filesystem::create_directories(path.parent_path());
			std::ofstream(path, std::ios::binary) << text;
		}
		std::string Read(const std::string& name)
		{
			std::ostringstream text;
			text << std::ifstream(std::filesystem::path(root + name), std::ios::binary).rdbuf();
			return text.str();
		}
		bool Exists(const std::string& name) { return std::filesystem::exists(root + name); }

		const Project& OpenProject(const std::string& fields = "")
		{
			Write("Game/My.rsproject", R"({"format":"RSProject","version":1)" + fields + "}");
			std::string error;
			const std::optional<Project> project = Project::Load(root + "Game/My.rsproject", &error);
			INFO(error);
			REQUIRE(project);
			project->Apply();
			Engine::SetInternalDataFilePath(root + "Engine/Assets/");
			return *Project::GetActive();
		}
	};

	RHI::ShaderDesc MakeShaderDesc()
	{
		RHI::ShaderDesc desc;
		desc.path = "Mesh.rshader";
		desc.isInternalPath = true;
		desc.typeFlags = ShaderTypeFlag::Vertex | ShaderTypeFlag::Pixel;
		return desc;
	}

	std::string GetSystemProgram(const char* name)
	{
		wchar_t folder[MAX_PATH] = {};
		GetSystemDirectoryW(folder, MAX_PATH);
		return Utils::ToString(folder) + "\\" + name;
	}
}

TEST_CASE("Project settings are saved", "[Project][Build]")
{
	BuildScope scope;
	Project project = scope.OpenProject(R"(,"name":"Old","later":{"x":1},"assets":"Assets")");
	CHECK(project.window == Project::Window());
	CHECK(project.icon.empty());

	// What was not set is not added.
	REQUIRE(project.Save());
	json document = json::parse(scope.Read("Game/My.rsproject"));
	CHECK_FALSE(document.contains("window"));
	CHECK_FALSE(document.contains("company"));

	project.name = "New \"game\"";
	project.company = "Me & You";
	project.icon = "Icon.png";
	project.startLevel = "Main.level.json";
	project.window = { 1280, 720, true, true, false };
	std::string error;
	REQUIRE(Project::ChangeActive(project, &error));
	CHECK(Project::GetActive()->company == "Me & You");

	const std::optional<Project> loaded = Project::Load(project.filePath, &error);
	REQUIRE(loaded);
	CHECK(loaded->name == project.name);
	CHECK(loaded->company == project.company);
	CHECK(loaded->icon == project.icon);
	CHECK(loaded->startLevel == project.startLevel);
	CHECK(loaded->window == project.window);
	document = json::parse(scope.Read("Game/My.rsproject"));
	CHECK(document["later"]["x"] == 1);
	CHECK(document["format"] == "RSProject");

	// Emptied again.
	project.icon.clear();
	REQUIRE(project.Save());
	CHECK(Project::Load(project.filePath)->icon.empty());

	const auto refuses = [&](const std::string& fields)
		{
			scope.Write("Bad.rsproject", R"({"format":"RSProject","version":1,)" + fields + "}");
			return !Project::Load(scope.root + "Bad.rsproject", &error);
		};
	CHECK(refuses(R"("window":5)"));
	CHECK(refuses(R"("window":{"width":0})"));
	CHECK(refuses(R"("window":{"width":"wide"})"));
	CHECK(refuses(R"("window":{"height":100000})"));
	CHECK(refuses(R"("window":{"fullscreen":1})"));
	CHECK(refuses(R"("icon":false)"));
}

TEST_CASE("The project's icon is renamed", "[Project][Assets]")
{
	BuildScope scope;
	scope.OpenProject(R"(, "icon" : "Icon.png")");
	scope.Write("Game/Assets/Textures/Icon.png");
	SceneManager::Get()->Init();
	SceneManager::Get()->NewLevel("Main");

	const std::vector<AssetUse> uses = AssetFiles::FindUses({ AssetKind::Texture, "Icon.png" });
	REQUIRE(uses.size() == 1);
	CHECK(uses[0].where == "icon");
	std::string error;
	CHECK(AssetFiles::Move({ AssetKind::Texture, "Icon.png" }, "Logos/Mine.png", &error));
	CHECK(error.empty());
	CHECK(Project::GetActive()->icon == "Logos/Mine.png");
	CHECK(Project::Load(Project::GetActive()->filePath)->icon == "Logos/Mine.png");
	SceneManager::Get()->Release();
}

TEST_CASE("Names of files and the player's folder", "[Build]")
{
	CHECK(PackagedGame::MakeFileName("My Game") == "My Game");
	CHECK(PackagedGame::MakeFileName("What? A/B: <1>") == "What AB 1");
	CHECK(PackagedGame::MakeFileName("End. . ") == "End");
	CHECK(PackagedGame::MakeFileName("...") == "Game");
	CHECK(PackagedGame::MakeFileName("") == "Game");
	CHECK(PackagedGame::MakeFileName("Con") == "_Con");
	CHECK(PackagedGame::MakeFileName("nul.txt") == "_nul.txt");
	CHECK(PackagedGame::MakeFileName("Sk\xC3\xB6rd") == "Sk\xC3\xB6rd");

	Project project;
	project.name = "My: Game";
	const std::string folder = PackagedGame::GetUserFolder(project);
	CHECK(folder.ends_with("/My Game/"));
	project.company = "Me";
	CHECK(PackagedGame::GetUserFolder(project) == folder.substr(0, folder.size() - 8) + "Me/My Game/");
}

TEST_CASE("Shader packs", "[Build]")
{
	const RHI::ShaderDesc desc = MakeShaderDesc();
	const std::string key = RHI::ShaderPack::MakeKey(desc);
	const auto differs = [&](const auto& change)
		{
			RHI::ShaderDesc other = desc;
			change(other);
			return RHI::ShaderPack::MakeKey(other) != key;
		};
	CHECK(differs([](RHI::ShaderDesc& other) { other.path = "Other.rshader"; }));
	CHECK(differs([](RHI::ShaderDesc& other) { other.isInternalPath = false; }));
	CHECK(differs([](RHI::ShaderDesc& other) { other.typeFlags = ShaderTypeFlag::Vertex; }));
	CHECK(differs([](RHI::ShaderDesc& other) { other.defines = { "A" }; }));
	CHECK(differs([](RHI::ShaderDesc& other) { other.customEntryPoints = { { ShaderTypeFlag::Vertex, "Main" } }; }));
	const RHI::ShaderBindingLayout layoutA("Bindings", 16, {});
	CHECK(differs([&](RHI::ShaderDesc& other) { other.bindings = &layoutA; }));
	RHI::ShaderDesc first = desc, second = desc;
	first.defines = { "A", "B 2" };
	second.defines = { "B 2", "A" };
	CHECK(RHI::ShaderPack::MakeKey(first) == RHI::ShaderPack::MakeKey(second));

	BuildScope scope;
	const std::string path = scope.root + "New/Shaders.bin";
	const std::vector<RHI::ShaderPack::Stage> stages = { { ShaderTypeFlag::Vertex, { 1, 2, 0, 3 } }, { ShaderTypeFlag::Pixel, {} } };
	RHI::ShaderPack pack;
	pack.Add(desc, stages);
	pack.Add(first, { { ShaderTypeFlag::Vertex, std::vector<uint8>(5000, 7) } });
	std::string error;
	REQUIRE(pack.Save(path, &error));
	const std::optional<RHI::ShaderPack> loaded = RHI::ShaderPack::Load(path, &error);
	REQUIRE(loaded);
	CHECK(loaded->GetCount() == 2);
	REQUIRE(loaded->Find(desc));
	CHECK(*loaded->Find(desc) == stages);
	REQUIRE(loaded->Find(second));
	CHECK(loaded->Find(second)->front().code.size() == 5000);
	first.defines.push_back("C");
	CHECK_FALSE(loaded->Find(first));

	// Every shorter file is refused.
	const std::string bytes = scope.Read("New/Shaders.bin");
	for (const size_t size : { size_t(0), size_t(3), size_t(8), size_t(12), size_t(40), bytes.size() - 1 })
	{
		scope.Write("New/Cut.bin", bytes.substr(0, size));
		CHECK_FALSE(RHI::ShaderPack::Load(scope.root + "New/Cut.bin", &error));
		CHECK_FALSE(error.empty());
	}
	CHECK_FALSE(RHI::ShaderPack::Load(scope.root + "None.bin", &error));
	std::string newer = bytes;
	newer[4] = 99;
	scope.Write("New/Newer.bin", newer);
	CHECK_FALSE(RHI::ShaderPack::Load(scope.root + "New/Newer.bin", &error));
}

TEST_CASE("Shaders from a pack make the same pipelines", "[gpu][Build]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	BuildScope scope;
	RHI::ShaderDesc desc;
	desc.path = "Core/GenerateMipsCS.hlsl";
	desc.isInternalPath = true;
	desc.typeFlags = ShaderTypeFlag::Compute;
	desc.defines = { "CONVERT_TO_SRGB" };

	RHI::ShaderPack::StartRecording();
	REQUIRE(pDevice->CreateShader(desc));
	std::string error;
	REQUIRE(RHI::ShaderPack::SaveRecorded(scope.root + "Shaders.bin", &error));
	CHECK_FALSE(RHI::ShaderPack::IsRecording());
	std::optional<RHI::ShaderPack> pack = RHI::ShaderPack::Load(scope.root + "Shaders.bin", &error);
	REQUIRE(pack);
	CHECK(pack->GetCount() == 1);

	// There are no source files here.
	Engine::SetInternalDataFilePath(scope.root + "Engine/Assets/");
	RHI::ShaderPack::SetActive(std::move(pack));
	const RHI::Ref<RHI::Shader> pShader = pDevice->CreateShader(desc);
	CHECK(pShader);
	CHECK((pShader && pShader->HasStage(ShaderTypeFlag::Compute)));
	desc.defines.clear();
	{
		const Test::ErrorLogCounter errors;
		CHECK_FALSE(pDevice->CreateShader(desc));
		CHECK(errors.GetCount() > 0);
	}
	RHI::ShaderPack::SetActive(std::nullopt);
}

TEST_CASE("What is packaged", "[Build]")
{
	BuildScope scope;
	const Project& project = scope.OpenProject(R"(,"startLevel":"Main.level.json","icon":"Icon.png")");
	for (const char* pFile : { "Fonts/arial.ttf", "Fonts/fa-solid-900.ttf", "Fonts/Other.ttf", "Textures/Used.png", "Textures/Unused.png", "Textures/InMaterial.png",
		"Textures/InCode.png", "Textures/Mine.png", "Models/Big.fbx", "Shaders/Mesh.rshader" })
		scope.Write(std::string("Engine/Assets/") + pFile);
	scope.Write("Engine/Assets/Materials/Wall.material.json", R"({"format":"RSMaterial","version":1,"material":{"Base Color Texture":"InMaterial.png"}})");
	for (const char* pFile : { "Input.json", "Data/Words.txt", "Textures/Mine.png", "Textures/Icon.png", "Textures/Icon.psd", "Models/Tree.blend", "Shaders/Old.hlsl",
		"Fonts/fa-solid-900.ttf", ".hidden" })
		scope.Write(std::string("Game/Assets/") + pFile);
	scope.Write("Game/Assets/Levels/Main.level.json", R"({"format":"RSLevel","version":3,"name":"Main","layers":[{"name":"A","entities":[
		{"name":"One","id":1,"components":{"Sprite":{"Texture":"Used.png"}}},
		{"name":"Two","id":2,"components":{"Sprite":{"Texture":"mine.png"}}},
		{"name":"Three","id":3,"components":{"Sprite":{"Texture":"Gone.png"}}},
		{"name":"Four","id":4,"components":{"Sprite":{"Texture":"Gone.png"}}},
		{"name":"Five","id":5,"components":{"Sprite":{"Texture":"@Made"}}},
		{"name":"Six","id":6,"components":{"Mesh":{"Mesh":"@Cube","Materials":["Wall.material.json"]}}}]}]})");
	scope.Write("Game/Module/Game.cpp", "Load(\"incode.png\");");
	scope.Write("Game/Module/Notes.txt", "Unused.png");

	const GamePackage package = GamePackage::Make(project, project.rootFolder + "Module");
	std::vector<std::string> names;
	for (const GamePackage::File& file : package.files)
		names.push_back(file.destination);
	std::sort(names.begin(), names.end());
	CHECK(names == std::vector<std::string>{
		"Data/Assets/Data/Words.txt", "Data/Assets/Fonts/fa-solid-900.ttf", "Data/Assets/Input.json", "Data/Assets/Levels/Main.level.json",
		"Data/Assets/Textures/Icon.png", "Data/Assets/Textures/Mine.png",
		"Data/Engine/Assets/Fonts/arial.ttf", "Data/Engine/Assets/Fonts/fa-solid-900.ttf", "Data/Engine/Assets/Materials/Wall.material.json",
		"Data/Engine/Assets/Textures/InCode.png", "Data/Engine/Assets/Textures/InMaterial.png", "Data/Engine/Assets/Textures/Used.png" });
	REQUIRE(package.warnings.size() == 1);
	CHECK(package.warnings[0].find("Gone.png") != std::string::npos);
	CHECK(package.GetSize() > 0);

	std::string error;
	REQUIRE(package.Copy(scope.root + "Out", nullptr, &error));
	CHECK(scope.Exists("Out/Data/Engine/Assets/Textures/InMaterial.png"));
	CHECK(scope.Exists("Out/Data/Assets/Data/Words.txt"));
	CHECK_FALSE(package.Copy(scope.root + "Out2", []() { return true; }, &error));
}

TEST_CASE("Icons", "[Build]")
{
	// Red on the left, transparent green on the right, twice as wide as high.
	std::vector<uint8> pixels;
	for (int y = 0; y < 100; ++y)
	{
		for (int x = 0; x < 200; ++x)
			pixels.insert(pixels.end(), { uint8(x < 100 ? 255 : 0), uint8(x < 100 ? 0 : 255), 0, uint8(x < 100 ? 255 : 0) });
	}
	const std::vector<AppIcon::Image> images = AppIcon::MakeImages(pixels.data(), 200, 100);
	REQUIRE(images.size() >= 4);
	CHECK(images.front().size == 16);
	CHECK(images.back().size == 256);
	for (const AppIcon::Image& image : images)
	{
		REQUIRE(image.pixels.size() == size_t(image.size) * image.size * 4);
		const auto pixel = [&](float x, float y) { return &image.pixels[(size_t(y * (float)image.size) * image.size + size_t(x * (float)image.size)) * 4]; };
		CHECK(pixel(0.2f, 0.5f)[0] == 255);
		CHECK(pixel(0.2f, 0.5f)[1] == 0); // The invisible green does not bleed into it.
		CHECK(pixel(0.2f, 0.5f)[3] == 255);
		CHECK(pixel(0.8f, 0.5f)[3] == 0);
		CHECK(pixel(0.2f, 0.05f)[3] == 0); // The border.
	}
	CHECK(AppIcon::MakeImages(nullptr, 0, 0).empty());

	// One that keeps its proportions fills the new size.
	const std::vector<uint8> small = ScaleImage(pixels.data(), 200, 100, 20, 10);
	REQUIRE(small.size() == 20 * 10 * 4);
	CHECK(small[0] == 255);
	CHECK(small[3] == 255);
	CHECK(small[19 * 4 + 3] == 0);
	CHECK(ScaleImage(nullptr, 0, 0, 2, 2) == std::vector<uint8>(16, 0));

	// This test's own executable, as a file that is one.
	BuildScope scope;
	const std::string executable = scope.root + "Game.exe";
	std::filesystem::copy_file(CorePlatform::GetExecutablePath(), executable);
	std::string error;
	REQUIRE(AppIcon::SetOfExecutable(executable, images, &error));
	const HMODULE file = LoadLibraryExW(Utils::ToWString(executable).c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
	REQUIRE(file);
	for (const int size : { 16, 32, 256 })
	{
		const HICON icon = static_cast<HICON>(LoadImageW(file, L"GLFW_ICON", IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
		CHECK(icon);
		ICONINFO info = {};
		BITMAP bitmap = {};
		CHECK(GetIconInfo(icon, &info));
		GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap);
		CHECK(bitmap.bmWidth == size);
		CHECK(bitmap.bmBitsPixel == 32);
		DeleteObject(info.hbmColor);
		DeleteObject(info.hbmMask);
		DestroyIcon(icon);
	}
	FreeLibrary(file);
	CHECK_FALSE(AppIcon::SetOfExecutable(scope.root + "None.exe", images, &error));
}

TEST_CASE("Running programs", "[Build]")
{
	const std::string cmd = GetSystemProgram("cmd.exe");
	std::vector<std::string> lines;
	const auto addLine = [&](const std::string& line) { lines.push_back(line); };
	std::string error;
	CHECK(Process::Run({ cmd, { "/c", "echo", "one&&echo", "two&&exit", "3" } }, addLine, nullptr, &error) == 3);
	CHECK(lines == std::vector<std::string>{ "one", "two" });
	CHECK_FALSE(Process::Run({ "C:/None/None.exe" }, nullptr, nullptr, &error));
	CHECK(error.find("does not exist") != std::string::npos);

	// What waits is stopped, with what it started.
	const auto start = std::chrono::steady_clock::now();
	CHECK_FALSE(Process::Run({ cmd, { "/c", "ping", "-n", "30", "127.0.0.1" }, "", 0.3f }, nullptr, nullptr, &error));
	CHECK_FALSE(Process::Run({ cmd, { "/c", "ping", "-n", "30", "127.0.0.1" } }, nullptr, []() { return true; }, &error));
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));

	// The other side reads the same arguments.
	const Process::Desc desc{ "C:/A b/c.exe", { "plain", "two words", "", "quote\"inside", "C:\\path\\", "C:\\my path\\", "a\\\\\"b", "\xC3\xA5" } };
	int count = 0;
	LPWSTR* pArguments = CommandLineToArgvW(Utils::ToWString(Process::MakeCommandLine(desc)).c_str(), &count);
	REQUIRE(count == (int)desc.arguments.size() + 1);
	CHECK(Utils::ToString(pArguments[0]) == desc.program);
	for (int i = 1; i < count; ++i)
		CHECK(Utils::ToString(pArguments[i]) == desc.arguments[(size_t)i - 1]);
	LocalFree(pArguments);
}

TEST_CASE("Build jobs", "[Build]")
{
	using LineType = BuildJob::LineType;
	CHECK(BuildJob::GetTypeOfOutput("C:\\A.cpp(12,3): error C2065: 'x': undeclared identifier [C:\\A.vcxproj]") == LineType::Error);
	CHECK(BuildJob::GetTypeOfOutput("LINK : fatal error LNK1104: cannot open file 'a.exe'") == LineType::Error);
	CHECK(BuildJob::GetTypeOfOutput("C:\\A.vcxproj : error MSB8020: The build tools cannot be found.") == LineType::Error);
	CHECK(BuildJob::GetTypeOfOutput("[12:00:00.000] [A.cpp:1] [error] Not found") == LineType::Error);
	CHECK(BuildJob::GetTypeOfOutput("A.cpp(1): warning C4100: unused") == LineType::Warning);
	CHECK(BuildJob::GetTypeOfOutput("ErrorScreen.cpp") == LineType::Info);

	BuildJob job;
	CHECK(job.GetStatus().state == BuildJob::State::None);
	REQUIRE(job.Start("Good", [](BuildJob& self)
		{
			self.Step("First");
			self.Run({ GetSystemProgram("cmd.exe"), { "/c", "echo", "A.cpp(1):", "warning", "C4100:", "unused" } });
			self.SetResult("Game.exe");
		}));
	job.Wait();
	BuildJob::Status status = job.GetStatus();
	CHECK(status.state == BuildJob::State::Succeeded);
	CHECK(status.step == "First");
	CHECK(status.result == "Game.exe");
	CHECK(status.warningCount == 1);
	CHECK(job.GetLines().size() == 2);
	CHECK(job.GetLines(1).size() == 1);
	CHECK(job.GetLines(5).empty());

	REQUIRE(job.Start("Bad", [](BuildJob&) { throw std::runtime_error("No."); }));
	job.Wait();
	status = job.GetStatus();
	CHECK(status.state == BuildJob::State::Failed);
	CHECK(status.error == "No.");
	CHECK(status.result.empty());
	CHECK(job.GetLines().size() == 1);

	REQUIRE(job.Start("Long", [](BuildJob& self) { self.Run({ GetSystemProgram("ping.exe"), { "-n", "30", "127.0.0.1" } }); }));
	CHECK_FALSE(job.Start("Another", [](BuildJob&) {}));
	job.Cancel();
	job.Wait();
	CHECK(job.GetStatus().state == BuildJob::State::Cancelled);
}

TEST_CASE("Finding Visual Studio", "[Build]")
{
	const std::optional<BuildTools::VisualStudio> found = BuildTools::ParseVisualStudio(
		R"([{"installationPath":"C:\\Program Files\\VS\\18\\Community","installationVersion":"18.7.11925.98","displayName":"Visual Studio Community 2026"}])");
	REQUIRE(found);
	CHECK(found->version == 18);
	CHECK(found->msBuild == "C:/Program Files/VS/18/Community/MSBuild/Current/Bin/MSBuild.exe");
	CHECK(BuildTools::GetPremakeAction(*found) == "vs2026");
	CHECK(BuildTools::GetPremakeAction({ "", "", 17 }) == "vs2022");
	CHECK(BuildTools::GetPremakeAction({ "", "", 14 }).empty());
	CHECK_FALSE(BuildTools::ParseVisualStudio("[]"));
	CHECK_FALSE(BuildTools::ParseVisualStudio(""));
	CHECK_FALSE(BuildTools::ParseVisualStudio("[{}]"));
}

TEST_CASE("What can be built", "[Build]")
{
	BuildScope scope;
	std::string error;
	BuildJob job;
	const Project tool = scope.OpenProject();
	CHECK_FALSE(GameBuilder::CanBuild(tool, &error));
	CHECK(error.find("module") != std::string::npos);
	const Project project = scope.OpenProject(R"(,"name":"My: Game","module":"Mine","startLevel":"Main.level.json")");
	CHECK(GameBuilder::GetDefaultOutputFolder(project) == project.rootFolder + "Build/My Game");
	CHECK_FALSE(GameBuilder::CanBuild(project, &error));
	CHECK(error.find("Mine.vcxproj") != std::string::npos);
	scope.Write("Game/Mine.vcxproj");
	CHECK_FALSE(GameBuilder::CanBuild(project, &error));
	CHECK(error.find("Main.level.json") != std::string::npos);
	scope.Write("Game/Assets/Levels/Main.level.json", "{}");
	CHECK(GameBuilder::CanBuild(project, &error));

	// Never over something else.
	scope.Write("Photos/Me.png");
	CHECK_FALSE(GameBuilder::StartBuild(job, project, scope.root, scope.root + "Photos", &error));
	CHECK(error.find("Photos") != std::string::npos);
	CHECK(scope.Exists("Photos/Me.png"));
	CHECK(job.GetStatus().state == BuildJob::State::None);
}

TEST_CASE("New games", "[Build]")
{
	BuildScope scope;
	const std::string repository = Utils::ReplaceAll(std::filesystem::path(RS_TEST_ENGINE_ASSETS_PATH "../").lexically_normal().string(), "\\", "/");
	std::string error;
	for (const char* pName : { "", "1st", "My Game", "A-B", "Sk\xC3\xB6rd", "RS", "engine", "class", "Con" })
	{
		INFO(pName);
		CHECK_FALSE(GameTemplate::CheckName(repository, pName, &error));
	}
	CHECK_FALSE(GameTemplate::CheckName(repository, "Game1", &error));
	CHECK(GameTemplate::CheckName(repository, "Rockets2", &error));

	// The template of the repository, as a game in another folder.
	std::filesystem::create_directories(scope.root + "Tools");
	std::filesystem::copy(repository + GameTemplate::Folder, scope.root + GameTemplate::Folder, std::filesystem::copy_options::recursive);
	scope.Write(std::string(GameTemplate::Folder) + "Assets/Textures/Raw.png", std::string("\0GAME_NAME", 10));
	REQUIRE(GameTemplate::Create(scope.root, "Rockets2", &error));
	CHECK_FALSE(GameTemplate::Create(scope.root, "Rockets2", &error));
	const std::string folder = "Projects/Games/Rockets2/";
	for (const auto& entry : std::filesystem::recursive_directory_iterator(scope.root + folder))
	{
		INFO(entry.path().string());
		CHECK(entry.path().filename().string().find("GAME_NAME") == std::string::npos);
	}
	CHECK(scope.Read(folder + "premake5.lua").find("GameExecutable(\"Rockets2\"") != std::string::npos);
	CHECK(scope.Read(folder + "Module/Rockets2Module.cpp").find("GAME_NAME") == std::string::npos);
	CHECK(scope.Read(folder + "Assets/Textures/Raw.png").size() == 10);

	const std::optional<Project> project = Project::Load(scope.root + folder + "Rockets2.rsproject", &error);
	REQUIRE(project);
	CHECK(project->module == "Rockets2");
	project->Apply();
	const LevelLoadResult level = LevelSerializer::LoadFromFile(LevelSerializer::ResolvePath(project->startLevel));
	REQUIRE(level);
	CHECK(level.pLevel->IsValid(level.pLevel->FindEntity("Player")));
}

TEST_CASE("Files are read from any folder", "[Build]")
{
	// A player's folder can have letters that the code page of the PC does not.
	BuildScope scope;
	scope.OpenProject();
	const std::string engineAssets = RS_TEST_ENGINE_ASSETS_PATH;
	for (const char* pFile : { "Fonts/arial.ttf", "Textures/NullTexture.png" })
	{
		std::filesystem::create_directories((scope.folder / "Game/Assets" / pFile).parent_path());
		std::filesystem::copy_file(engineAssets + pFile, scope.folder / "Game/Assets" / pFile);
	}
	FontCache fonts;
	CHECK(fonts.Layout("Hello", {}).glyphs.size() == 5);
	CHECK(CorePlatform::LoadImageData("NullTexture.png", Format::RGBA8_UNORM));
}
