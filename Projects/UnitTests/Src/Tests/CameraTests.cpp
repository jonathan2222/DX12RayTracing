#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Input.h"
#include "Render/Renderer.h"
#include "Scene/Camera.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	ECS::Entity AddCamera(Level& level, LayerId layer, const glm::vec3& position, ECS::Entity parent = ECS::NullEntity)
	{
		const ECS::Entity entity = level.CreateEntity("Camera", layer, parent);
		level.GetRegistry().Get<TransformComponent>(entity).position = position;
		level.GetRegistry().Add<CameraComponent>(entity) = MakeDefaultCamera(level.GetSettings().dimension);
		return entity;
	}

	CameraComponent& GetCamera(Level& level, ECS::Entity entity) { return level.GetRegistry().Get<CameraComponent>(entity); }

	// Where a view shows a point: x and y from -1 to 1 in the picture, z from 0 (far) to 1 (near).
	glm::vec3 Project(const SceneView& view, const glm::vec3& point)
	{
		const glm::vec4 clip = view.GetViewProjection() * glm::vec4(point, 1.f);
		return glm::vec3(clip) / clip.w;
	}

	void CheckNear(const glm::vec3& value, const glm::vec3& expected, float tolerance = 1e-3f)
	{
		INFO("(" << value.x << ", " << value.y << ", " << value.z << ") should be (" << expected.x << ", " << expected.y << ", " << expected.z << ")");
		CHECK(glm::length(value - expected) < tolerance);
	}
}

TEST_CASE("The active camera", "[Scene][Camera]")
{
	Level level("Cameras");
	const LayerId back = level.CreateLayer("Back");
	const LayerId front = level.CreateLayer("Front");
	CHECK(FindActiveCamera(level).IsNull());
	CHECK_FALSE(MakeCameraView(level, FindActiveCamera(level), 1.f).has_value());

	const ECS::Entity inFront = AddCamera(level, front, glm::vec3(0.f));
	CHECK(FindActiveCamera(level) == inFront);
	// The same priority: the first in draw order, whichever was added first.
	const ECS::Entity inBack = AddCamera(level, back, glm::vec3(0.f));
	CHECK(FindActiveCamera(level) == inBack);

	GetCamera(level, inFront).priority = 1;
	CHECK(FindActiveCamera(level) == inFront);
	GetCamera(level, inFront).active = false;
	CHECK(FindActiveCamera(level) == inBack);
	GetCamera(level, inBack).priority = -5; // Any priority will do for the only one.
	CHECK(FindActiveCamera(level) == inBack);
	level.GetLayer(back)->visible = false;
	CHECK(FindActiveCamera(level) == inBack);
	GetCamera(level, inBack).active = false;
	CHECK(FindActiveCamera(level).IsNull());
}

TEST_CASE("Camera views", "[Scene][Camera]")
{
	Level level("Views");
	const LayerId layer = level.CreateLayer("Layer");

	SECTION("Perspective")
	{
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(10.f, 20.f, 100.f));
		GetCamera(level, camera).fieldOfView = 90.f;
		GetCamera(level, camera).nearPlane = 1.f;
		GetCamera(level, camera).farPlane = 101.f;
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 2.f);
		REQUIRE(view);
		CHECK(view->depthSorted);
		CheckNear(view->position, glm::vec3(10.f, 20.f, 100.f));
		CheckNear(view->forward, glm::vec3(0.f, 0.f, -1.f));
		CheckNear(Project(*view, glm::vec3(10.f, 20.f, 99.f)), glm::vec3(0.f, 0.f, 1.f));	// Near
		CheckNear(Project(*view, glm::vec3(10.f, 20.f, -1.f)), glm::vec3(0.f, 0.f, 0.f));	// Far
		// 90 degrees at 100 units: 100 up, and twice that to the side.
		const glm::vec3 corner = Project(*view, glm::vec3(210.f, 120.f, 0.f));
		CheckNear(glm::vec3(corner.x, corner.y, 0.f), glm::vec3(1.f, 1.f, 0.f));
	}

	SECTION("Turned by its parent, and scale does not matter")
	{
		const ECS::Entity parent = level.CreateEntity("Parent", layer);
		level.GetRegistry().Get<TransformComponent>(parent).rotation.y = 90.f;
		level.GetRegistry().Get<TransformComponent>(parent).scale = glm::vec3(5.f);
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(0.f, 0.f, 10.f), parent);
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 1.f);
		REQUIRE(view);
		CheckNear(view->position, glm::vec3(50.f, 0.f, 0.f));
		CheckNear(view->forward, glm::vec3(-1.f, 0.f, 0.f));
		const glm::vec3 eye = glm::vec3(view->view * glm::vec4(40.f, 1.f, 0.f, 1.f));
		CheckNear(eye, glm::vec3(0.f, 1.f, -10.f)); // World units, not five times larger.
	}

	SECTION("Orthographic in a 3D level has a near and far plane")
	{
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(0.f));
		GetCamera(level, camera).orthographic = true;
		GetCamera(level, camera).orthographicSize = 200.f;
		GetCamera(level, camera).nearPlane = 1.f;
		GetCamera(level, camera).farPlane = 11.f;
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 1.5f);
		REQUIRE(view);
		CHECK(view->depthSorted);
		CheckNear(Project(*view, glm::vec3(150.f, -100.f, -1.f)), glm::vec3(1.f, -1.f, 1.f));
		CheckNear(Project(*view, glm::vec3(0.f, 0.f, -11.f)), glm::vec3(0.f, 0.f, 0.f));
	}

	SECTION("Orthographic in a 2D level sees every depth")
	{
		level.GetSettings().dimension = LevelDimension::TwoD;
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(0.f));
		CHECK(GetCamera(level, camera).orthographic);
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 1.f);
		REQUIRE(view);
		CHECK_FALSE(view->depthSorted);
		for (float z : { -1000.f, 0.f, 1000.f })
		{
			const float depth = Project(*view, glm::vec3(0.f, 0.f, z)).z;
			CHECK(depth > 0.f);
			CHECK(depth < 1.f);
		}
	}

	SECTION("Senseless values still give a valid view")
	{
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(0.f));
		level.GetRegistry().Get<TransformComponent>(camera).scale = glm::vec3(0.f);
		level.Update(0.f);
		for (bool orthographic : { false, true })
		{
			CameraComponent& component = GetCamera(level, camera);
			component.orthographic = orthographic;
			component.fieldOfView = 0.f;
			component.orthographicSize = 0.f;
			component.nearPlane = component.farPlane = 0.f;
			const std::optional<SceneView> view = MakeCameraView(level, camera, 0.f);
			REQUIRE(view);
			const glm::mat4 matrix = view->GetViewProjection();
			for (int i = 0; i < 16; ++i)
				CHECK(std::isfinite((&matrix[0][0])[i]));
		}
	}
}

TEST_CASE("From the picture to a point in the level", "[Scene][Camera]")
{
	Level level("Points");
	const LayerId layer = level.CreateLayer("Layer");
	const auto checkPoint = [](const std::optional<glm::vec3>& point, const glm::vec3& expected)
		{
			REQUIRE(point);
			CheckNear(*point, expected, 0.05f);
		};

	SECTION("2D, and the mouse")
	{
		level.GetSettings().dimension = LevelDimension::TwoD;
		CHECK_FALSE(GetMousePosInLevel(level).has_value()); // No camera.
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(100.f, 50.f, 1000.f));
		GetCamera(level, camera).orthographicSize = 1000.f;
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 2.f);
		REQUIRE(view);
		checkPoint(ViewPointToPlane(*view, glm::vec2(0.5f)), glm::vec3(100.f, 50.f, 0.f));
		checkPoint(ViewPointToPlane(*view, glm::vec2(0.f)), glm::vec3(-900.f, 550.f, 0.f));
		checkPoint(ViewPointToPlane(*view, glm::vec2(1.f), 30.f), glm::vec3(1100.f, -450.f, 30.f));

		// A picture inside of the window.
		Input::ResetState();
		Input::Get()->SetView(glm::vec2(200.f, 100.f), glm::vec2(400.f, 200.f));
		CHECK(Input::Get()->GetViewSize() == glm::vec2(400.f, 200.f));
		Input::SimulateCursorPos(500.f, 100.f);
		checkPoint(GetMousePosInLevel(level), glm::vec3(600.f, 550.f, 0.f));
		Input::ResetState();
	}

	SECTION("3D")
	{
		const ECS::Entity camera = AddCamera(level, layer, glm::vec3(0.f, 0.f, 100.f));
		GetCamera(level, camera).fieldOfView = 90.f;
		level.Update(0.f);
		const std::optional<SceneView> view = MakeCameraView(level, camera, 1.f);
		REQUIRE(view);
		checkPoint(ViewPointToPlane(*view, glm::vec2(1.f, 0.f)), glm::vec3(100.f, 100.f, 0.f));
		checkPoint(ViewPointToPlane(*view, glm::vec2(1.f, 0.f), 50.f), glm::vec3(50.f, 50.f, 50.f));
		CHECK_FALSE(ViewPointToPlane(*view, glm::vec2(0.5f), 200.f).has_value()); // Behind the camera.

		level.GetRegistry().Get<TransformComponent>(camera).rotation.x = 90.f; // Up, along the plane.
		level.Update(0.f);
		CHECK_FALSE(ViewPointToPlane(*MakeCameraView(level, camera, 1.f), glm::vec2(0.5f)).has_value());
	}
}

TEST_CASE("Camera component reflection", "[Scene][Camera]")
{
	ComponentReflection::RegisterBuiltIns();
	const ComponentInfo* pInfo = ComponentReflection::Find("Camera");
	REQUIRE(pInfo);
	CameraComponent camera;
	ComponentReflection::ComponentFromJson(*pInfo, &camera, nlohmann::json{ {"Orthographic", true}, {"Priority", 3}, {"Clear Color", {1, 0, 0}} });
	CHECK(camera.orthographic);
	CHECK(camera.priority == 3);
	CHECK(camera.clearColor == glm::vec3(1.f, 0.f, 0.f));
	CHECK(ComponentReflection::ComponentToJson(*pInfo, &camera)["Active"] == true);
}

TEST_CASE("Scene renderer draws several views of a level at once", "[gpu][Camera][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	Renderer* pRenderer = Renderer::Get();
	for (LevelDimension dimension : { LevelDimension::TwoD, LevelDimension::ThreeD })
	{
		CAPTURE(LevelDimensionToString(dimension));
		SceneRenderer sceneRenderer;
		sceneRenderer.Init(Format::RGBA8_UNORM, Format::D32_FLOAT);

		// A green sprite in front of the first camera, with a red one behind it that is drawn later, and a cube (mostly blue,
		// as it is lit) in front of the second.
		Level level("Views");
		level.GetSettings().dimension = dimension;
		const LayerId layer = level.CreateLayer("Layer");
		const auto addSprite = [&](float z, const glm::vec4& color)
			{
				const ECS::Entity sprite = level.CreateEntity("Sprite", layer);
				level.GetRegistry().Get<TransformComponent>(sprite).position.z = z;
				level.GetRegistry().Add<SpriteComponent>(sprite).color = color;
			};
		addSprite(0.f, glm::vec4(0.f, 1.f, 0.f, 1.f));
		addSprite(-10.f, glm::vec4(1.f, 0.f, 0.f, 1.f));
		const ECS::Entity cube = level.CreateEntity("Cube", layer);
		level.GetRegistry().Get<TransformComponent>(cube).position.x = 1000.f;
		level.GetRegistry().Get<TransformComponent>(cube).scale = glm::vec3(100.f);
		level.GetRegistry().Add<MeshComponent>(cube).color = glm::vec4(0.f, 0.f, 1.f, 1.f);
		const ECS::Entity first = AddCamera(level, layer, glm::vec3(0.f, 0.f, 100.f));
		const ECS::Entity second = AddCamera(level, layer, glm::vec3(1000.f, 0.f, 100.f));
		const ECS::Entity nothing = AddCamera(level, layer, glm::vec3(-1000.f, 0.f, 100.f));
		for (ECS::Entity camera : { first, second, nothing })
		{
			GetCamera(level, camera).orthographic = true;
			GetCamera(level, camera).orthographicSize = 50.f;
		}
		GetCamera(level, nothing).clearColor = glm::vec3(1.f, 1.f, 0.f);
		level.Update(0.f);

		constexpr size_t Count = 4;
		std::vector<SceneTarget> targets(Count);
		RHI::Ref<RHI::Buffer> readbacks[Count];
		for (size_t i = 0; i < Count; ++i)
		{
			targets[i].name = "View " + std::to_string(i);
			targets[i].pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Scene Test Target", 4, 4, Format::RGBA8_UNORM));
			targets[i].pDepth = pDevice->CreateTexture(RHI::TextureDesc::DepthStencil("Scene Test Depth", 4, 4, Format::D32_FLOAT, 0.f));
			readbacks[i] = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Scene Test Readback", 4096));
			REQUIRE(targets[i].pColor);
			REQUIRE(targets[i].pDepth);
			REQUIRE(readbacks[i]);
		}
		targets[0].view = MakeCameraView(level, first, 1.f);
		targets[1].view = MakeCameraView(level, second, 1.f);
		targets[2].view = MakeCameraView(level, nothing, 1.f);
		// The last target has no view: black.

		uint32 pixels[Count] = {};
		for (int frame = 0; frame < 4; ++frame) // The cube is uploaded and gets its ray tracing structure in the first ones.
		{
			RenderGraph& graph = pRenderer->GetGraph();
			sceneRenderer.Render(graph, &level, targets);
			for (size_t i = 0; i < Count; ++i)
			{
				const RGTexture target = graph.Import(targets[i].pColor);
				graph.AddPass("Readback", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(target, RHI::ResourceState::CopySource);
						builder.Write(readbacks[i], RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[target, pBuffer = readbacks[i]](RGContext& ctx) { ctx->ReadbackTexture(*pBuffer, ctx.Get(target)); });
			}
			pRenderer->SubmitFrame();
			pRenderer->Flush();
		}
		for (size_t i = 0; i < Count; ++i)
		{
			const uint32* pData = (const uint32*)readbacks[i]->Map();
			REQUIRE(pData);
			pixels[i] = pData[0];
			readbacks[i]->Unmap();
		}

		// ABGR. A 2D level draws the red sprite last, a 3D level the green one, which is nearer.
		CHECK(pixels[0] == (dimension == LevelDimension::TwoD ? 0xFF0000FF : 0xFF00FF00));
		CHECK((pixels[1] >> 16 & 0xFF) > 60);
		CHECK((pixels[1] >> 16 & 0xFF) > 2 * (pixels[1] & 0xFF));
		CHECK(pixels[2] == 0xFF00FFFF);
		CHECK(pixels[3] == 0xFF000000);

		// One structure for the cube, not one per view.
		const MeshRenderer& meshes = sceneRenderer.GetMeshRenderer();
		CHECK(meshes.GetLastMeshCount() == 1);
		if (meshes.SupportsRaytracedShadows())
		{
			CHECK(meshes.GetBottomLevelStructureCount() == 1);
			CHECK(meshes.GetLastRaytracingInstanceCount() == 1);
		}
		sceneRenderer.Release();
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Scene renderer draws a grid in the world", "[gpu][Camera][renderer][Grid]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	Renderer* pRenderer = Renderer::Get();
	constexpr uint32 Size = 256;
	const glm::vec3 clearColor(0.2f);
	const uint32 clearPixel = 0xFF333333;
	{
		SceneRenderer sceneRenderer;
		sceneRenderer.Init(Format::RGBA8_UNORM, Format::D32_FLOAT);
		SceneTarget target;
		target.name = "Grid";
		target.pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Grid Test Target", Size, Size, Format::RGBA8_UNORM));
		target.pDepth = pDevice->CreateTexture(RHI::TextureDesc::DepthStencil("Grid Test Depth", Size, Size, Format::D32_FLOAT, 0.f));
		const RHI::Ref<RHI::Buffer> pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Grid Test Readback", Size * Size * 4));
		REQUIRE(target.pColor);
		REQUIRE(target.pDepth);
		REQUIRE(pReadback);

		std::vector<uint32> pixels(Size * Size);
		const auto draw = [&](const Level& level)
			{
				RenderGraph& graph = pRenderer->GetGraph();
				sceneRenderer.Render(graph, &level, { target });
				const RGTexture color = graph.Import(target.pColor);
				graph.AddPass("Readback", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(color, RHI::ResourceState::CopySource);
						builder.Write(pReadback, RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[color, pReadback](RGContext& ctx) { ctx->ReadbackTexture(*pReadback, ctx.Get(color)); });
				pRenderer->SubmitFrame();
				pRenderer->Flush();
				const void* pData = pReadback->Map();
				REQUIRE(pData);
				memcpy(pixels.data(), pData, pixels.size() * 4);
				pReadback->Unmap();
			};
		const auto pixelAt = [&](const glm::vec3& point)
			{
				const glm::vec3 p = Project(*target.view, point);
				const int32 x = (int32)((p.x * 0.5f + 0.5f) * Size), y = (int32)((0.5f - p.y * 0.5f) * Size);
				REQUIRE((x >= 0 && y >= 0 && x < (int32)Size && y < (int32)Size));
				return pixels[y * Size + x];
			};
		// The brightest of a pixel and its neighbors: a line may be between two of them.
		const auto lineAt = [&](const glm::vec3& point, const glm::vec3& across)
			{
				return std::max({ pixelAt(point) & 0xFF, pixelAt(point + across) & 0xFF, pixelAt(point - across) & 0xFF });
			};

		SECTION("Cells follow the zoom")
		{
			Level level("Grid");
			SceneView view;
			view.depthSorted = false;
			view.clearColor = clearColor;
			view.view = glm::lookAt(glm::vec3(95.f, 95.f, 100.f), glm::vec3(95.f, 95.f, 0.f), glm::vec3(0.f, 1.f, 0.f));
			target.grid = SceneGrid{ glm::vec3(1.f, 0.f, 0.f), glm::vec3(0.f, 1.f, 0.f), false };
			const auto zoom = [&](float unitsPerPixel)
				{
					const float half = unitsPerPixel * Size * 0.5f;
					view.projection = glm::orthoRH_ZO(-half, half, -half, half, 1000.f, 0.f);
					target.view = view;
					draw(level);
				};
			zoom(0.21f); // Cells of 10, and main lines at every 100.
			const uint32 main = lineAt({ 100.f, 95.5f, 0.f }, { 0.21f, 0.f, 0.f });
			const uint32 sub = lineAt({ 90.f, 95.5f, 0.f }, { 0.21f, 0.f, 0.f });
			CHECK(main > sub + 40);
			CHECK(sub > 0x33 + 10);
			CHECK(pixelAt({ 95.f, 95.5f, 0.f }) == clearPixel);

			view.view = glm::lookAt(glm::vec3(90.5f, 90.5f, 100.f), glm::vec3(90.5f, 90.5f, 0.f), glm::vec3(0.f, 1.f, 0.f));
			zoom(0.021f); // Ten times nearer: cells of 1, and what was the sub grid has the main lines.
			CHECK(std::abs((int32)lineAt({ 90.f, 90.55f, 0.f }, { 0.021f, 0.f, 0.f }) - (int32)main) < 25);
			CHECK(std::abs((int32)lineAt({ 91.f, 90.55f, 0.f }, { 0.021f, 0.f, 0.f }) - (int32)sub) < 25);
			CHECK(pixelAt({ 90.5f, 90.55f, 0.f }) == clearPixel);

			target.grid.reset();
			zoom(0.13f);
			CHECK(std::all_of(pixels.begin(), pixels.end(), [&](uint32 pixel) { return pixel == clearPixel; }));
		}

		SECTION("The level covers it")
		{
			// Looks down at the ground from (0, 100, 0), at sprites that lie above, on and below it, and cubes above and below.
			Level level("Grid");
			const LayerId layer = level.CreateLayer("Layer");
			const auto place = [&](const glm::vec3& position, bool isMesh)
				{
					const ECS::Entity entity = level.CreateEntity("Thing", layer);
					TransformComponent& transform = level.GetRegistry().Get<TransformComponent>(entity);
					transform.position = position;
					if (isMesh)
					{
						transform.scale = glm::vec3(10.f);
						level.GetRegistry().Add<MeshComponent>(entity).color = glm::vec4(0.f, 0.f, 1.f, 1.f);
						return;
					}
					transform.rotation.x = -90.f;
					SpriteComponent& sprite = level.GetRegistry().Add<SpriteComponent>(entity);
					sprite.color = glm::vec4(0.f, 1.f, 0.f, 1.f);
					sprite.size = glm::vec2(12.f);
				};
			place({ -30.f, 5.f, 30.f }, false);
			place({ 0.f, 0.f, 30.f }, false);
			place({ 30.f, -5.f, 30.f }, false);
			place({ -30.f, 10.f, -30.f }, true);
			place({ 30.f, -10.f, -30.f }, true);
			level.Update(0.f);

			SceneView view;
			view.clearColor = clearColor;
			view.position = glm::vec3(0.f, 100.f, 0.f);
			view.forward = glm::vec3(0.f, -1.f, 0.f);
			view.view = glm::lookAt(view.position, glm::vec3(0.f), glm::vec3(0.f, 0.f, -1.f));
			view.projection = glm::mat4(0.f); // Reversed depth without a far plane.
			view.projection[0][0] = view.projection[1][1] = 2.f;
			view.projection[2][3] = -1.f;
			view.projection[3][2] = 0.1f;
			target.view = view;
			target.grid = SceneGrid{};
			for (int frame = 0; frame < 4; ++frame) // The cubes are uploaded in the first ones.
				draw(level);

			const uint32 green = 0xFF00FF00;
			const auto countGrid = [&](const glm::vec3& middle, auto&& isGrid) // In a row over the thing.
				{
					int count = 0;
					for (float x = -4.f; x <= 4.f; x += 0.25f)
						count += isGrid(pixelAt(middle + glm::vec3(x, 0.f, 1.5f)));
					return count;
				};
			const auto notGreen = [&](uint32 pixel) { return pixel != green; };
			CHECK(countGrid({ -30.f, 5.f, 30.f }, notGreen) == 0);
			CHECK(countGrid({ 0.f, 0.f, 30.f }, notGreen) == 0);
			CHECK(countGrid({ 30.f, -5.f, 30.f }, notGreen) > 0);
			const auto getContrast = [&](const glm::vec3& middle) // The cubes are blue, and evenly lit.
				{
					uint32 darkest = 255, brightest = 0;
					countGrid(middle, [&](uint32 pixel)
						{
							darkest = std::min(darkest, pixel & 0xFF);
							brightest = std::max(brightest, pixel & 0xFF);
							return false;
						});
					return brightest - darkest;
				};
			CHECK(getContrast({ -30.f, 14.9f, -30.f }) <= 3);
			CHECK(getContrast({ 30.f, -5.1f, -30.f }) > 8);
			CHECK(countGrid({ -10.f, 0.f, 0.f }, [&](uint32 pixel) { return pixel != clearPixel; }) > 0); // Nothing is there.
		}
		sceneRenderer.Release();
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
