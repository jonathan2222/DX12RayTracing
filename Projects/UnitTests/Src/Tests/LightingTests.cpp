#include "Catch2/catch_amalgamated.hpp"

#include "TestEnvironment.h"
#include "Core/Console.h"
#include "Core/Engine.h"
#include "Core/Remote/RemoteControl.h"
#include "Render/AnimationClip.h"
#include "Render/Material.h"
#include "Render/MeshAsset.h"
#include "Render/Renderer.h"
#include "Scene/AnimationSystem.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/LevelSerializer.h"
#include "Scene/Lighting.h"
#include "Scene/SceneManager.h"
#include "Scene/PostProcess.h"
#include "Scene/SceneRenderer.h"
#include "Scene/Systems.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <process.h>

#include <bit>
#include <filesystem>
#include <fstream>

/*
	Tests for lights (Scene/Lighting.h) and materials (Render/Material.h): files, which lights a view gets, and the pixels
	that Mesh.rshader and Tonemap.rshader make of them.
*/

using namespace RS;
using Catch::Approx;
using nlohmann::json;

namespace
{
	// An asset folder of the test's own.
	class TempAssets
	{
	public:
		TempAssets()
			: m_Previous(Engine::GetDataFilePath(false))
			, m_Path(std::filesystem::temp_directory_path() / ("RSLightingTests_" + std::to_string(_getpid())))
		{
			std::filesystem::remove_all(m_Path);
			std::filesystem::create_directories(m_Path / "Materials");
			Engine::SetDataFilePath(m_Path.generic_string() + "/");
			Materials::Clear();
		}
		~TempAssets()
		{
			Materials::Clear();
			Engine::SetDataFilePath(m_Previous);
			std::error_code error;
			std::filesystem::remove_all(m_Path, error);
		}
		void Write(const std::string& name, const std::string& text) const { std::ofstream(m_Path / name) << text; }
		std::filesystem::path GetPath(const std::string& name) const { return m_Path / name; }

	private:
		std::string m_Previous;
		std::filesystem::path m_Path;
	};

	glm::vec3 GetTangent(const MeshAsset& mesh, uint32 vertex) { return glm::vec3(mesh.attributes[vertex].tangent); }

	ECS::Entity AddLight(Level& level, LightType type, const glm::vec3& position, const glm::vec3& rotation = glm::vec3(0.f))
	{
		const ECS::Entity entity = level.CreateEntity("Light", level.GetLayers().front().id);
		level.GetRegistry().Get<TransformComponent>(entity).position = position;
		level.GetRegistry().Get<TransformComponent>(entity).rotation = rotation;
		level.GetRegistry().Add<LightComponent>(entity).type = type;
		return entity;
	}
}

TEST_CASE("Mesh tangents", "[mesh][Lighting]")
{
	for (const std::string& name : MeshAsset::GetBuiltInNames())
	{
		CAPTURE(name);
		const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(name);
		REQUIRE(pMesh);
		for (const MeshAttribute& attribute : pMesh->attributes)
		{
			const glm::vec3 tangent(attribute.tangent);
			REQUIRE(glm::length(tangent) == Approx(1.f).margin(1e-4));
			REQUIRE(std::abs(glm::dot(tangent, attribute.normal)) < 1e-4f);
			REQUIRE(std::abs(attribute.tangent.w) == 1.f);
		}
	}

	// U grows along +X and V along +Y, then U along -X: the bitangent stays +Y.
	for (float direction : { 1.f, -1.f })
	{
		MeshAsset mesh;
		mesh.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
		mesh.attributes = { { { 0, 0, 1 }, { 0, 0 } }, { { 0, 0, 1 }, { direction, 0 } }, { { 0, 0, 1 }, { 0, 1 } } };
		mesh.indices = { 0, 1, 2 };
		REQUIRE(mesh.Finalize());
		CHECK(glm::distance(GetTangent(mesh, 0), glm::vec3(direction, 0, 0)) < 1e-5f);
		const glm::vec3 bitangent = glm::cross(mesh.attributes[0].normal, GetTangent(mesh, 0)) * mesh.attributes[0].tangent.w;
		CHECK(glm::distance(bitangent, glm::vec3(0, 1, 0)) < 1e-5f);
	}

	// Without texture coordinates there still is a usable one.
	MeshAsset plain;
	plain.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
	plain.attributes.resize(3, { { 1, 0, 0 }, { 0, 0 } });
	plain.indices = { 0, 1, 2 };
	REQUIRE(plain.Finalize());
	CHECK(glm::length(GetTangent(plain, 0)) == Approx(1.f));
	CHECK(glm::dot(GetTangent(plain, 0), glm::vec3(1, 0, 0)) == Approx(0.f).margin(1e-5));
}

TEST_CASE("FBX files give a submesh per material", "[mesh][Lighting]")
{
	Test::ErrorLogCounter errors;
	size_t mostSlots = 0;
	for (const char* pName : { "3DAxis.fbx", "Barrel.fbx", "Boxhouse.fbx", "Suzanne.fbx", "Sword.fbx", "Sword2.fbx", "Terrain.fbx" })
	{
		CAPTURE(pName);
		const std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(pName);
		REQUIRE(pMesh);
		REQUIRE_FALSE(pMesh->submeshes.empty());
		CHECK(pMesh->materialSlots.size() == pMesh->submeshes.size());
		uint32 next = 0;
		for (size_t i = 0; i < pMesh->submeshes.size(); ++i) // One after the other, and all of it.
		{
			CHECK(pMesh->submeshes[i].indexOffset == next);
			CHECK(pMesh->submeshes[i].indexCount % 3 == 0);
			CHECK(pMesh->submeshes[i].materialSlot == i);
			next += pMesh->submeshes[i].indexCount;
		}
		CHECK(next == pMesh->GetIndexCount());
		mostSlots = std::max(mostSlots, pMesh->materialSlots.size());
	}
	CHECK(mostSlots > 1);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Material files", "[Material]")
{
	TempAssets assets;

	SECTION("Create, change, save and load again")
	{
		Material material;
		material.baseColor = glm::vec3(0.5f, 0.25f, 1.f);
		material.metallic = 1.f;
		material.normalTexture = "Bumps.png";
		material.tiling = glm::vec2(2.f, 4.f);
		std::string error;
		CHECK(Materials::Create("Walls/Gold", material, &error) == "Walls/Gold.material.json");
		CHECK(error.empty());
		CHECK(std::filesystem::exists(assets.GetPath("Materials/Walls/Gold.material.json")));
		CHECK(Materials::Create("Walls/Gold.material.json", {}, &error).empty()); // It exists.
		CHECK_FALSE(error.empty());
		for (const char* pBad : { "", "../Outside", "C:/Gold", "a:b", "a?" })
			CHECK(Materials::Create(pBad).empty());

		const std::string name = "Walls/Gold.material.json";
		CHECK(*Materials::Get(name) == material);
		material.roughness = 0.125f;
		Materials::Set(name, material);
		CHECK(*Materials::Get(name) == material); // At once.
		Materials::Clear();
		CHECK(Materials::Get(name)->roughness == 0.5f); // It was not saved.
		Materials::Set(name, material);
		CHECK(Materials::Save(name));
		Materials::Clear();
		CHECK(*Materials::Get(name) == material);
		CHECK(Materials::GetLoadError(name).empty());
		const std::vector<std::string> names = Materials::ListFiles();
		CHECK(std::find(names.begin(), names.end(), name) != names.end());
	}

	SECTION("Files with something wrong")
	{
		assets.Write("Materials/Broken.material.json", "{ \"format\": ");
		assets.Write("Materials/Other.material.json", R"({"format":"RSLevel","version":1,"material":{}})");
		assets.Write("Materials/Newer.material.json", R"({"format":"RSMaterial","version":99,"material":{}})");
		for (const char* pName : { "Broken.material.json", "Other.material.json", "Newer.material.json", "Missing.material.json" })
		{
			CAPTURE(pName);
			CHECK_FALSE(Materials::GetLoadError(pName).empty());
			CHECK(Materials::Get(pName)->baseColor == glm::vec3(1.f, 0.f, 1.f));
		}
		// A file that could not be read is not written over.
		Materials::Set("Broken.material.json", Material{});
		CHECK_FALSE(Materials::Save("Broken.material.json"));
		CHECK(std::filesystem::file_size(assets.GetPath("Materials/Broken.material.json")) < 20);

		// What does not fit is left out, and the rest is used.
		Material material;
		std::vector<std::string> warnings;
		CHECK(Materials::FromJson(json::parse(R"({"format":"RSMaterial","version":1,"material":{"Roughness":"high","Metallic":1,"Smell":2}})"), material, nullptr, &warnings));
		CHECK(warnings.size() == 2);
		CHECK(material.metallic == 1.f);
		CHECK(material.roughness == 0.5f);
	}
}

TEST_CASE("Lights and lighting in level files", "[Lighting][Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	Level level("Lights");
	level.CreateLayer("Layer");
	const ECS::Entity spot = AddLight(level, LightType::Spot, glm::vec3(1.f, 2.f, 3.f));
	level.GetRegistry().Get<LightComponent>(spot).outerAngle = 60.f;
	MeshComponent& mesh = level.GetRegistry().Add<MeshComponent>(spot);
	mesh.materials = { "A.material.json", "", "B.material.json" };
	level.GetSettings().lighting.exposure = 1.5f;
	level.GetSettings().lighting.skyColor = glm::vec3(0.f, 0.5f, 1.f);

	json document = LevelSerializer::ToJson(level);
	LevelLoadResult result = LevelSerializer::FromJson(document);
	REQUIRE(result.pLevel);
	CHECK(result.warnings.empty());
	CHECK(LevelSerializer::ToJson(*result.pLevel) == document);
	CHECK(result.pLevel->GetSettings().lighting.exposure == 1.5f);

	// Levels from before have neither.
	document["settings"].erase("lighting");
	result = LevelSerializer::FromJson(document);
	REQUIRE(result.pLevel);
	CHECK(result.warnings.empty());
	CHECK(result.pLevel->GetSettings().lighting.exposure == 0.f);
	document["settings"]["lighting"] = json{ {"Exposure", "bright"}, {"Ambient Intensity", 2.f} };
	result = LevelSerializer::FromJson(document);
	REQUIRE(result.pLevel);
	CHECK(result.warnings.size() == 1);
	CHECK(result.pLevel->GetSettings().lighting.ambientIntensity == 2.f);
}

TEST_CASE("The lights of a level and of a view", "[Lighting][Scene]")
{
	Level level("Lights");
	const LayerId layer = level.CreateLayer("Layer");
	const auto collect = [&]() { level.Update(0.f); return CollectLighting(level).lights; };

	// Without lights there is a sun, and with one that is off it is dark.
	REQUIRE(collect().size() == 1);
	CHECK(collect()[0].type == LightType::Directional);
	const ECS::Entity first = AddLight(level, LightType::Spot, glm::vec3(5.f, 0.f, 0.f), glm::vec3(-90.f, 0.f, 0.f));
	LightComponent& light = level.GetRegistry().Get<LightComponent>(first);
	light.enabled = false;
	CHECK(collect().empty());
	light.enabled = true;
	light.color = glm::vec3(1.f, 0.f, 0.f);
	light.intensity = 3.f;
	light.outerAngle = 120.f;
	light.innerAngle = 170.f; // Not larger than the outer one.
	REQUIRE(collect().size() == 1);
	const SceneLight spot = collect()[0];
	CHECK(glm::distance(spot.position, glm::vec3(5.f, 0.f, 0.f)) < 1e-5f);
	CHECK(glm::distance(spot.direction, glm::vec3(0.f, -1.f, 0.f)) < 1e-5f);
	CHECK(glm::distance(spot.color, glm::vec3(3.f, 0.f, 0.f)) < 1e-5f);
	CHECK(spot.cosOuter == Approx(0.5f));
	CHECK(spot.cosInner == Approx(spot.cosOuter));
	level.GetLayer(layer)->visible = false;
	CHECK(collect().empty());
	level.GetLayer(layer)->visible = true;

	// A view from the origin along -Z.
	const glm::mat4 perspective = glm::perspectiveRH_ZO(glm::radians(90.f), 1.f, 100.f, 0.1f);
	const auto make = [](LightType type, const glm::vec3& position, float range)
		{
			SceneLight result;
			result.type = type;
			result.position = position;
			result.range = range;
			return result;
		};
	const std::vector<SceneLight> lights = {
		make(LightType::Point, { 0, 0, -50 }, 5.f), make(LightType::Point, { 0, 0, 10 }, 5.f), make(LightType::Point, { 0, 0, 3 }, 5.f),
		make(LightType::Point, { 0, 0, -20 }, 5.f), make(LightType::Directional, { 0, 0, 90 }, 0.f), make(LightType::Point, { 100, 0, -10 }, 5.f) };
	const std::vector<SceneLight> selected = SelectLights(lights, perspective, 8);
	REQUIRE(selected.size() == 4);
	CHECK(selected[0].type == LightType::Directional);
	CHECK(selected[1].position.z == 3.f);	// Behind the view, but it reaches into it.
	CHECK(selected[2].position.z == -20.f);
	CHECK(selected[3].position.z == -50.f);
	CHECK(SelectLights(lights, perspective, 2).size() == 2);

	// Where views are seen from.
	const glm::mat4 view = glm::lookAtRH(glm::vec3(3.f, 4.f, 5.f), glm::vec3(0.f), glm::vec3(0.f, 1.f, 0.f));
	CHECK(glm::distance(GetEye(perspective * view), glm::vec4(3.f, 4.f, 5.f, 1.f)) < 1e-3f);
	CHECK(glm::distance(GetEye(glm::orthoRH_ZO(-1.f, 1.f, -1.f, 1.f, 100.f, 0.1f) * view), glm::vec4(glm::normalize(glm::vec3(3.f, 4.f, 5.f)), 0.f)) < 1e-3f);
}

#if RS_REMOTE_CONTROL_ENABLED
TEST_CASE("Remote commands for materials and lighting", "[Material][Lighting]")
{
	TempAssets assets;
	SceneManager::Get()->Init();
	SceneManager::Get()->NewLevel("Remote");
	const auto run = [](const char* pCommand, const json& params) { return RemoteControl::ExecuteForTest(pCommand, params, 100, []() {}); };

	CHECK(run("material.set", { {"name", "TestGold"}, {"fields", { {"Metallic", 1.f}, {"Base Color", { 1.f, 0.8f, 0.2f }} }} })["result"]["created"] == true);
	CHECK(Materials::Get("TestGold.material.json")->metallic == 1.f);
	CHECK(run("material.set", { {"name", "TestGold.material.json"}, {"fields", { {"Roughness", 0.25f} }} })["result"]["created"] == false);
	Materials::Clear();
	CHECK(Materials::Get("TestGold.material.json")->roughness == 0.25f); // Saved, with what it had.
	CHECK(Materials::Get("TestGold.material.json")->metallic == 1.f);
	CHECK(run("material.get", { {"name", "TestGold"} })["result"]["fields"]["Roughness"] == 0.25f);
	const json names = run("material.list", json::object())["result"]["materials"];
	CHECK(std::find(names.begin(), names.end(), "TestGold.material.json") != names.end());
	// A wrong field changes nothing, and makes no file.
	CHECK_FALSE(run("material.set", { {"name", "TestGold"}, {"fields", { {"Metallic", 0.f}, {"Smell", 1} }} }).contains("result"));
	CHECK(Materials::Get("TestGold.material.json")->metallic == 1.f);
	CHECK_FALSE(run("material.set", { {"name", "New"}, {"fields", { {"Smell", 1} }} }).contains("result"));
	CHECK(Materials::FindFile("New.material.json").empty());
	CHECK_FALSE(run("material.get", { {"name", "New"} }).contains("result"));

	CHECK(run("scene.update_level", { {"lighting", { {"Exposure", 2.f} }} })["result"]["settings"]["lighting"]["Exposure"] == 2.f);
	CHECK(SceneManager::Get()->GetActiveLevel()->GetSettings().lighting.exposure == 2.f);
	CHECK_FALSE(run("scene.update_level", { {"lighting", { {"Brightness", 2.f} }} }).contains("result"));
	SceneManager::Get()->Release();
}
#endif

namespace
{
	// Draws a level from straight above: the pixel in the middle of a small picture shows the point below the camera.
	class LitScene
	{
	public:
		static constexpr uint32 Size = 64;	// A row of the readback has 256 bytes.

		explicit LitScene(RHI::Device* pDevice)
			: m_Level("Lit")
		{
			ComponentReflection::RegisterBuiltIns();
			m_Renderer.Init(Format::RGBA8_UNORM, Format::D32_FLOAT);
			m_Layer = m_Level.CreateLayer("Layer");
			m_Level.GetSettings().lighting.ambientIntensity = 0.f;
			m_pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Lit Color", Size, Size, Format::RGBA8_UNORM));
			m_pDepth = pDevice->CreateTexture(RHI::TextureDesc::ReadableDepthStencil("Lit Depth", Size, Size, Format::D32_FLOAT));
			m_pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Lit Readback", 256 * Size));
		}
		~LitScene() { m_Renderer.Release(); }

		Level& GetLevel() { return m_Level; }
		LightingSettings& GetLighting() { return m_Level.GetSettings().lighting; }
		const MeshRenderer& GetMeshes() const { return m_Renderer.GetMeshRenderer(); }

		ECS::Entity AddMesh(const char* pMesh, const glm::vec3& position, const glm::vec3& scale)
		{
			const ECS::Entity entity = m_Level.CreateEntity("Mesh", m_Layer);
			TransformComponent& transform = m_Level.GetRegistry().Get<TransformComponent>(entity);
			transform.position = position;
			transform.scale = scale;
			m_Level.GetRegistry().Add<MeshComponent>(entity).mesh = pMesh;
			return entity;
		}
		LightComponent& Light(ECS::Entity entity) { return m_Level.GetRegistry().Get<LightComponent>(entity); }

		// 10 units wide, seen from 'x' and 0.
		void Draw(float x = 0.f, int frames = 1)
		{
			m_Level.Update(0.f);
			SceneTarget target;
			target.name = "Lit";
			SceneView view;
			view.view = glm::lookAtRH(glm::vec3(x, 50.f, 0.f), glm::vec3(x, 0.f, 0.f), glm::vec3(0.f, 0.f, -1.f));
			view.projection = glm::orthoRH_ZO(-5.f, 5.f, -5.f, 5.f, 100.f, 0.1f);
			view.position = glm::vec3(x, 50.f, 0.f);
			view.forward = glm::vec3(0.f, -1.f, 0.f);
			view.clearColor = glm::vec3(0.f, 1.f, 1.f);
			target.view = view;
			target.pColor = m_pColor;
			target.pDepth = m_pDepth;
			for (int i = 0; i < frames; ++i)
			{
				RenderGraph& graph = Renderer::Get()->GetGraph();
				if (m_pSmallColor)
				{
					SceneTarget small = target;
					small.name = "Small";
					small.pColor = m_pSmallColor;
					small.pDepth = m_pSmallDepth;
					SceneTarget full = target;
					full.drawLevel = false;
					full.pDepth = nullptr;
					full.pPicture = m_pSmallColor;
					m_Renderer.Render(graph, &m_Level, { small, full });
				}
				else
					m_Renderer.Render(graph, &m_Level, { target });
				const RGTexture color = graph.Import(m_pColor);
				graph.AddPass("Readback", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(color, RHI::ResourceState::CopySource);
						builder.Write(m_pReadback, RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[color, pBuffer = m_pReadback](RGContext& ctx) { ctx->ReadbackTexture(*pBuffer, ctx.Get(color)); });
				Renderer::Get()->SubmitFrame();
				Renderer::Get()->Flush();
			}
		}
		// The level is drawn into a texture with half as many rows, and that fills the target.
		void DrawSmall()
		{
			m_pSmallColor = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Small Color", Size / 2, Size / 2, Format::RGBA8_UNORM));
			m_pSmallDepth = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::ReadableDepthStencil("Small Depth", Size / 2, Size / 2, Format::D32_FLOAT));
		}
		// The uploads and the ray tracing structures are ready after some frames.
		void Prepare() { Draw(0.f, 4); }

		// The color at a point of the picture, in units from its middle.
		glm::ivec3 At(float x = 0.f, float z = 0.f)
		{
			const uint8* pData = (const uint8*)m_pReadback->Map();
			REQUIRE(pData);
			const uint32 column = (uint32)((x / 10.f + 0.5f) * Size);
			const uint32 row = (uint32)((z / 10.f + 0.5f) * Size);
			const uint8* pPixel = pData + row * 256 + column * 4;
			const glm::ivec3 color(pPixel[0], pPixel[1], pPixel[2]);
			m_pReadback->Unmap();
			return color;
		}

	private:
		Level m_Level;
		LayerId m_Layer = InvalidLayerId;
		SceneRenderer m_Renderer;
		RHI::Ref<RHI::Texture> m_pColor, m_pDepth, m_pSmallColor, m_pSmallDepth;
		RHI::Ref<RHI::Buffer> m_pReadback;
	};
}

TEST_CASE("Lights light meshes", "[gpu][Lighting][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	{
		LitScene scene(pDevice);
		scene.AddMesh("@Plane", glm::vec3(0.f), glm::vec3(8.f, 1.f, 8.f));
		const glm::vec3 down(-90.f, 0.f, 0.f);

		// A white plane, lit from straight above by 1: white, about (highlights are compressed). The clear color is untouched.
		const ECS::Entity sun = AddLight(scene.GetLevel(), LightType::Directional, glm::vec3(0.f, 10.f, 0.f), down);
		scene.Prepare();
		CHECK(scene.At().r > 235);
		CHECK(scene.At().r == scene.At().b);
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(0, 255, 255));
		CHECK(scene.GetMeshes().GetLastLightCount() == 1);

		// Colors stay as they were picked. Exposure makes them darker.
		scene.Light(sun).color = glm::vec3(0.5f, 0.f, 0.f);
		scene.Draw();
		CHECK(std::abs(scene.At().r - 128) < 12);
		CHECK(scene.At().g == 0);
		scene.GetLighting().exposure = -2.f;
		scene.Draw();
		CHECK(scene.At().r < 80);
		CHECK(scene.At().r > 50);
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(0, 255, 255));
		scene.GetLighting().exposure = 0.f;

		// From the side and from below it is dark. Ambient light comes from the sky then.
		scene.Light(sun).color = glm::vec3(1.f);
		const auto turnSun = [&](const glm::vec3& rotation) { scene.GetLevel().GetRegistry().Get<TransformComponent>(sun).rotation = rotation; };
		for (float angle : { 0.f, 90.f })
		{
			turnSun(glm::vec3(angle, 0.f, 0.f));
			scene.Draw();
			CHECK(scene.At() == glm::ivec3(0));
		}
		scene.GetLighting().ambientIntensity = 0.5f;
		scene.GetLighting().skyColor = glm::vec3(0.f, 1.f, 0.f);
		scene.GetLighting().groundColor = glm::vec3(1.f, 0.f, 0.f);
		scene.Draw();
		CHECK(scene.At().g > 150);
		CHECK(scene.At().r == 0);
		scene.GetLighting().ambientIntensity = 0.f;

		// A point light fades with the distance, and ends at its range.
		scene.Light(sun).enabled = false;
		const ECS::Entity bulb = AddLight(scene.GetLevel(), LightType::Point, glm::vec3(0.f, 1.f, 0.f));
		scene.Light(bulb).range = 3.f;
		scene.Light(bulb).color = glm::vec3(0.f, 0.f, 1.f);
		scene.Draw();
		CHECK(scene.At().b > 80);
		CHECK(scene.At().r < 20);
		CHECK(scene.At(1.5f).b < scene.At().b - 30);
		CHECK(scene.At(1.5f).b > 0);
		CHECK(scene.At(3.2f) == glm::ivec3(0));

		// The same scene ten times as large would look the same: half the range is half the range.
		const int before = scene.At().b;
		scene.GetLevel().GetRegistry().Get<TransformComponent>(bulb).position.y = 10.f;
		scene.Light(bulb).range = 30.f;
		scene.Draw();
		CHECK(std::abs(scene.At().b - before) <= 4);

		// A spot light, 4 units up: at 45 degrees from side to side it reaches 1.65 units from the middle.
		scene.Light(bulb).type = LightType::Spot;
		scene.Light(bulb).intensity = 4.f;
		scene.GetLevel().GetRegistry().Get<TransformComponent>(bulb).position.y = 4.f;
		scene.GetLevel().GetRegistry().Get<TransformComponent>(bulb).rotation = down;
		scene.Draw();
		CHECK(scene.At().b > 150);
		CHECK(scene.At(1.f).b > 100);
		CHECK(scene.At(2.f) == glm::ivec3(0));
		scene.GetLevel().GetRegistry().Get<TransformComponent>(bulb).rotation = -down; // Up.
		scene.Draw();
		CHECK(scene.At() == glm::ivec3(0));

		// Two lights add up.
		scene.Light(bulb).type = LightType::Point;
		turnSun(down);
		scene.Light(sun).enabled = true;
		scene.Light(sun).color = glm::vec3(0.6f, 0.f, 0.f);
		scene.Draw();
		CHECK(scene.At().r > 100);
		CHECK(scene.At().b > 100);
		CHECK(scene.GetMeshes().GetLastLightCount() == 2);
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("A game draws the meshes with its own post process", "[gpu][PostProcess][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	{
		LitScene scene(pDevice);
		ECS::Registry& registry = scene.GetLevel().GetRegistry();
		const ECS::Entity plane = scene.AddMesh("@Plane", glm::vec3(0.f), glm::vec3(8.f, 1.f, 8.f));
		registry.Get<MeshComponent>(plane).color = glm::vec4(1.f, 1.f, 1.f, 0.5f);
		PostProcessComponent& component = registry.Add<PostProcessComponent>(plane);
		component.effect = "Test";
		component.parametersA = glm::vec4(1.f, 0.f, 1.f, 1.f);

		// There is no such effect yet: the picture is as without it.
		scene.Prepare();
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(0, 255, 255));

		// The renderer sees one that is registered later.
		PostProcesses::Register("Test", "Tests/PostProcess.rshader", true);
		scene.Draw();
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(255, 0, 255));
		CHECK(scene.At().r == 255);						// The normal is up.
		CHECK(scene.At().g == 255);						// Depth is that of the plane.
		CHECK(std::abs(scene.At().b - 128) <= 1);		// The alpha of its color.

		component.enabled = false;
		scene.Draw();
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(0, 255, 255));

		component.enabled = true;
		PostProcesses::Reset();
		scene.Draw();
		CHECK(scene.At(4.6f, 0.f) == glm::ivec3(0, 255, 255));
	}
	PostProcesses::Reset();
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("A level can have fewer pixels than its target", "[gpu][Lighting][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	{
		// A white plane in the upper left, on the clear color.
		LitScene scene(pDevice);
		scene.GetLighting().ambientIntensity = 1.f;
		scene.AddMesh("@Plane", glm::vec3(-2.5f, 0.f, -2.5f), glm::vec3(5.f, 1.f, 5.f));
		scene.Prepare();
		const glm::ivec3 plane = scene.At(-2.5f, -2.5f);
		CHECK(plane != glm::ivec3(0, 255, 255));

		scene.DrawSmall();
		scene.Prepare();
		CHECK(scene.At(-2.5f, -2.5f) == plane);
		CHECK(scene.At(-4.8f, -4.8f) == plane);
		CHECK(scene.At(2.5f, -2.5f) == glm::ivec3(0, 255, 255));
		CHECK(scene.At(-2.5f, 2.5f) == glm::ivec3(0, 255, 255));
		CHECK(scene.At(4.8f, 4.8f) == glm::ivec3(0, 255, 255));
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Every light casts shadows", "[gpu][Lighting][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsInlineRaytracing)
		SKIP("The GPU has no inline ray tracing.");
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	{
		// A cube over the plane, a red light on its left and a blue one on its right: each side lacks the other's color.
		LitScene scene(pDevice);
		scene.AddMesh("@Plane", glm::vec3(0.f), glm::vec3(8.f, 1.f, 8.f));
		const ECS::Entity cube = scene.AddMesh("@Cube", glm::vec3(0.f, 1.f, 0.f), glm::vec3(1.f, 2.f, 1.f));
		const ECS::Entity red = AddLight(scene.GetLevel(), LightType::Point, glm::vec3(-3.f, 1.f, 0.f));
		const ECS::Entity blue = AddLight(scene.GetLevel(), LightType::Directional, glm::vec3(0.f), glm::vec3(0.f, 90.f, 0.f));
		scene.GetLevel().GetRegistry().Get<TransformComponent>(blue).rotation = glm::vec3(-45.f, 90.f, 0.f); // Towards -X and down.
		scene.Light(red).color = glm::vec3(1.f, 0.f, 0.f);
		scene.Light(red).range = 20.f;
		scene.Light(red).intensity = 1.f; // Brighter would turn it white.
		scene.Light(blue).color = glm::vec3(0.f, 0.f, 1.f);
		scene.Prepare();
		CHECK(scene.At(-1.5f).r > 60);
		CHECK(scene.At(-1.5f).b == 0);
		CHECK(scene.At(1.5f).r == 0);
		CHECK(scene.At(1.5f).b > 60);
		CHECK(scene.At(-1.5f, 3.f).b > 60); // Next to the shadow.

		// Lights and meshes that cast none.
		scene.Light(red).castShadows = false;
		scene.Draw();
		CHECK(scene.At(1.5f).r > 20);
		CHECK(scene.At(-1.5f).b == 0);
		scene.GetLevel().GetRegistry().Get<MeshComponent>(cube).castShadows = false;
		scene.Draw();
		CHECK(scene.At(-1.5f).b > 60);
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

namespace
{
	// The bind pose, with the left arm turned so that the hand is in 'direction' from the shoulder.
	AnimationClip MakeArmClip(const Skeleton& skeleton, const std::string& name, const glm::vec3& direction)
	{
		AnimationClip clip;
		clip.name = name;
		clip.length = 1.f;
		clip.poseCount = 1;
		clip.joints = { "upper_arm.L" };
		const uint32 arm = skeleton.Find("upper_arm.L"), hand = skeleton.Find("hand.L");
		REQUIRE(arm != Skeleton::NoJoint);
		REQUIRE(hand != Skeleton::NoJoint);
		std::vector<JointPose> pose = skeleton.GetBindPose();
		const std::vector<glm::mat4> matrices = skeleton.GetModelMatrices(pose);
		const auto getRotation = [&](uint32 joint) { return DecomposeTransform(matrices[joint]).pose.rotation; };
		const glm::vec3 now = glm::normalize(glm::vec3(matrices[hand][3] - matrices[arm][3]));
		pose[arm].pose.rotation = glm::inverse(getRotation(skeleton.joints[arm].parent)) * glm::rotation(now, glm::normalize(direction)) * getRotation(arm);
		clip.poses = { pose[arm] };
		return clip;
	}
}

TEST_CASE("The shadow of an animated mesh moves with it", "[gpu][animation][Lighting][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsInlineRaytracing)
		SKIP("The GPU has no inline ray tracing.");
	const char* const file = "WW1Soldier_LowPoly.fbx";
	const std::shared_ptr<const AnimationSet> pSoldier = Animations::Get(file);
	REQUIRE(pSoldier);
	REQUIRE(pSoldier->pSkeleton);
	Test::ErrorLogCounter errors;
	auto pArms = std::make_shared<AnimationSet>();
	pArms->clips = { MakeArmClip(*pSoldier->pSkeleton, "Up", { 1.f, 1.f, 0.f }), MakeArmClip(*pSoldier->pSkeleton, "Down", { 0.3f, -1.f, 0.f }) };
	Animations::Set("@TestArms", pArms);
	Renderer::Get()->Init(RendererDesc{});
	{
		LitScene scene(pDevice);
		Level& level = scene.GetLevel();
		scene.AddMesh("@Plane", glm::vec3(0.f), glm::vec3(9.9f, 1.f, 9.9f));
		const ECS::Entity soldier = scene.AddMesh(file, glm::vec3(0.f, 0.f, -3.f), glm::vec3(2.f));
		const auto addAnimator = [&](ECS::Entity entity)
			{
				AnimatorComponent& animator = level.GetRegistry().Add<AnimatorComponent>(entity);
				animator.animation = "Up";
				animator.animationFiles = { "@TestArms" };
			};
		addAnimator(soldier);
		// It shines down and towards +Z: a shadow is as far from what casts it as that is high.
		AddLight(level, LightType::Directional, glm::vec3(0.f), glm::vec3(-45.f, 180.f, 0.f));
		scene.Prepare();
		CHECK(scene.GetMeshes().GetSkinnedStructureCount() == 1);
		CHECK(scene.GetMeshes().GetLastRaytracingInstanceCount() == 2);	// One for the soldier's four submeshes.

		const auto getShadow = [&]()
			{
				const ECS::SystemContext context{ level.GetRegistry(), 0.f, false, &level };
				const glm::vec3 hand(AnimationSystem::GetJointMatrix(context, soldier, "hand.L")[3]);
				return glm::vec2(hand.x, hand.z + hand.y);
			};
		// The darkest pixel around a point: a hand is smaller than a pixel.
		const auto getDarkest = [&](const glm::vec2& point)
			{
				int darkest = 255;
				for (int x = -1; x <= 1; ++x)
				{
					for (int z = -1; z <= 1; ++z)
						darkest = std::min(darkest, scene.At(point.x + (float)x * 0.15f, point.y + (float)z * 0.15f).r);
				}
				return darkest;
			};
		const glm::vec2 raised = getShadow();
		CAPTURE(raised.x, raised.y);
		CHECK(getDarkest(raised) < 20);

		level.GetRegistry().Get<AnimatorComponent>(soldier).animation = "Down";
		scene.Draw();
		const glm::vec2 lowered = getShadow();
		CAPTURE(lowered.x, lowered.y);
		CHECK(glm::distance(raised, lowered) > 1.f);
		CHECK(scene.GetMeshes().GetLastStructureUpdateCount() == 1);
		CHECK(getDarkest(raised) > 100);
		CHECK(getDarkest(lowered) < 20);
		level.GetRegistry().Get<AnimatorComponent>(soldier).animation = "Up";
		scene.Draw();
		CHECK(getDarkest(raised) < 20);
		scene.Draw(); // The same pose: the structure is kept.
		CHECK(scene.GetMeshes().GetLastStructureUpdateCount() == 0);
		CHECK(getDarkest(raised) < 20);

		// Without ray tracing it is drawn, without a shadow.
		Console::Get()->ExecuteCommand("r.raytracedShadows 0");
		scene.Draw();
		CHECK(getDarkest(raised) > 100);
		CHECK(scene.GetMeshes().GetLastSkinnedMeshCount() == 1);
		Console::Get()->ExecuteCommand("r.raytracedShadows 1");

		// One that casts no shadow needs no structure.
		MeshComponent& mesh = level.GetRegistry().Get<MeshComponent>(soldier);
		mesh.castShadows = false;
		scene.Draw();
		CHECK(getDarkest(raised) > 100);
		CHECK(scene.GetMeshes().GetLastRaytracingInstanceCount() == 1);
		mesh.castShadows = true;

		// Without its Animator it is an ordinary mesh again, in the bind pose.
		level.GetRegistry().Remove<AnimatorComponent>(soldier);
		scene.Draw(0.f, 3);
		CHECK(getDarkest(raised) > 100);
		CHECK(scene.GetMeshes().GetLastRaytracingInstanceCount() == 5);
		addAnimator(soldier);
		scene.Draw();
		CHECK(getDarkest(raised) < 20);

		// Gone while the GPU may still draw it: its shadow goes too, and later its structure.
		MeshRenderer& meshes = const_cast<MeshRenderer&>(scene.GetMeshes());
		for (int i = 0; i < 3; ++i)
		{
			meshes.Extract(Renderer::Get()->GetGraph(), level, glm::mat4(1.f)); // Each frame has its own graph.
			Renderer::Get()->SubmitFrame();
		}
		level.DestroyEntity(soldier);
		scene.Draw();
		CHECK(getDarkest(raised) > 100);
		scene.Draw(0.f, 70);
		CHECK(scene.GetMeshes().GetSkinnedStructureCount() == 0);
	}
	Renderer::Get()->Release();
	Animations::Set("@TestArms", nullptr);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Materials change what meshes look like", "[gpu][Material][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	TempAssets assets;
	Renderer::Get()->Init(RendererDesc{});
	{
		LitScene scene(pDevice);
		const ECS::Entity plane = scene.AddMesh("@Plane", glm::vec3(0.f), glm::vec3(8.f, 1.f, 8.f));
		const auto mesh = [&]() -> MeshComponent& { return scene.GetLevel().GetRegistry().Get<MeshComponent>(plane); };
		const ECS::Entity sun = AddLight(scene.GetLevel(), LightType::Directional, glm::vec3(0.f), glm::vec3(-90.f, 0.f, 0.f));
		const std::string name = Materials::Create("Test");
		Material material;
		material.roughness = 1.f;
		material.baseColor = glm::vec3(0.f, 0.6f, 0.f);
		Materials::Set(name, material);
		mesh().materials = { name };
		scene.Prepare();
		CHECK(std::abs(scene.At().g - 153) < 15);
		CHECK(scene.At().r < 60);

		// Changed: seen in the next frame. The color of the component tints it.
		material.baseColor = glm::vec3(0.6f, 0.6f, 0.6f);
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().r > 130);
		mesh().color = glm::vec4(1.f, 0.f, 0.f, 1.f);
		scene.Draw();
		CHECK(scene.At().r > 130);
		CHECK(scene.At().g < 60);
		mesh().color = glm::vec4(1.f);

		// Metal has no color of its own under light from the side of the eye, only a highlight.
		material.roughness = 0.3f;
		scene.GetLevel().GetRegistry().Get<TransformComponent>(sun).rotation = glm::vec3(-30.f, 0.f, 0.f);
		Materials::Set(name, material);
		scene.Draw();
		const int plastic = scene.At().r;
		material.metallic = 1.f;
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().r < plastic / 2);

		// Its own light needs no other, and can be brighter than white.
		scene.Light(sun).enabled = false;
		material.emissiveColor = glm::vec3(0.f, 0.f, 1.f);
		material.emissiveIntensity = 0.5f;
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().b > 150);
		CHECK(scene.At().r == 0);
		material.emissiveIntensity = 50.f;
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().r > 150); // Almost white.
		material.emissiveIntensity = 0.f;

		// Textures. A normal map that leans to +X catches light from there and not from the other side.
		const uint32 lean = 0xFF000000 | 128u << 16 | 128u << 8 | 230u;
		TextureCache& textures = Renderer::Get()->GetTextures();
		textures.SetNamed("@Lean", pDevice->CreateTexture2D("Lean", 1, 1, Format::RGBA8_UNORM, &lean));
		material.metallic = 0.f;
		material.roughness = 1.f;
		material.normalTexture = "@Lean";
		Materials::Set(name, material);
		scene.Light(sun).enabled = true;
		int brightness[2];
		for (int side = 0; side < 2; ++side)
		{
			scene.GetLevel().GetRegistry().Get<TransformComponent>(sun).rotation = glm::vec3(-45.f, side == 0 ? 90.f : -90.f, 0.f);
			scene.Draw();
			brightness[side] = scene.At().r;
		}
		CHECK(brightness[0] > brightness[1] + 60); // The first shines towards -X.
		material.normalStrength = -1.f;
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().r > brightness[1] + 60);

		const uint32 roughMetal = 0xFFFFFF00; // Blue and green: metal and rough.
		textures.SetNamed("@RoughMetal", pDevice->CreateTexture2D("RoughMetal", 1, 1, Format::RGBA8_UNORM, &roughMetal));
		material = Material{};
		material.metallic = 1.f;
		material.roughness = 0.3f;
		Materials::Set(name, material);
		scene.Draw();
		const int metal = scene.At().r;
		const uint32 notMetal = 0xFF00FF00;
		textures.SetNamed("@NotMetal", pDevice->CreateTexture2D("NotMetal", 1, 1, Format::RGBA8_UNORM, &notMetal));
		material.metallicRoughnessTexture = "@NotMetal";
		Materials::Set(name, material);
		scene.Draw();
		CHECK(scene.At().r > metal * 2);
		material.metallicRoughnessTexture = "@RoughMetal";
		Materials::Set(name, material);
		scene.Draw();
		CHECK(std::abs(scene.At().r - metal) <= 1);

		// Files get mip levels for meshes, and sprites use them without.
		const RHI::Ref<RHI::Texture> pFile = textures.Get("flyToYourDream.jpg");
		const RHI::Ref<RHI::Texture> pMips = textures.GetWithMips("flyToYourDream.jpg");
		CHECK(pFile->GetMipLevels() == 1);
		CHECK(pMips->GetMipLevels() == (uint32)std::bit_width(std::max(pFile->GetWidth(), pFile->GetHeight())));
		CHECK(textures.GetWithMips("flyToYourDream.jpg") == pMips);
		material = Material{};
		material.baseColorTexture = "flyToYourDream.jpg";
		Materials::Set(name, material);
		scene.Draw();

		// One that is missing is magenta. An empty name is the plain one.
		mesh().materials = { "Missing.material.json" };
		scene.GetLevel().GetRegistry().Get<TransformComponent>(sun).rotation = glm::vec3(-90.f, 0.f, 0.f);
		scene.Draw();
		CHECK(scene.At().r > 200);
		CHECK(scene.At().g < 100);
		mesh().materials = { "" };
		scene.Draw();
		CHECK(scene.At().r > 200);
		CHECK(scene.At().g > 200);
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("A material for each submesh", "[gpu][Material][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	TempAssets assets;
	Renderer::Get()->Init(RendererDesc{});
	{
		Level level("Submeshes");
		const LayerId layer = level.CreateLayer("Layer");
		const std::shared_ptr<MeshAsset> pAsset = MeshAsset::Load("Barrel.fbx");
		REQUIRE(pAsset);
		const size_t slots = pAsset->submeshes.size();
		REQUIRE(slots > 1);
		const ECS::Entity entity = level.CreateEntity("Mesh", layer);
		MeshComponent& mesh = level.GetRegistry().Add<MeshComponent>(entity);
		mesh.mesh = "Barrel.fbx";
		level.Update(0.f);
		const std::string first = Materials::Create("First");
		const std::string second = Materials::Create("Second");

		RenderGraph& graph = Renderer::Get()->GetGraph();
		MeshRenderer meshes;
		REQUIRE(meshes.Init(Format::RGBA16_FLOAT));
		mesh.materials = { first, second };
		const auto pList = meshes.Extract(graph, level, glm::mat4(1.f));
		REQUIRE(pList->batches.size() == slots);
		for (size_t i = 0; i < slots; ++i) // The last one is used for the rest.
			CHECK((pList->batches[i].pMaterial == pList->batches[0].pMaterial) == (i == 0));
		mesh.materials = { first };
		const auto pSame = meshes.Extract(graph, level, glm::mat4(1.f));
		for (const MeshDrawList::Batch& batch : pSame->batches)
			CHECK(batch.pMaterial == pSame->batches[0].pMaterial);
		Renderer::Get()->SubmitFrame();
		Renderer::Get()->Flush();
		meshes.Release();
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
