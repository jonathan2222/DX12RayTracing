#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Core/Input.h"
#include "Graphics/TextRenderer.h"
#include "Render/Renderer.h"
#include "Scene/Camera.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Level.h"
#include "Scene/SceneRenderer.h"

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

TEST_CASE("Text is drawn on the target that asks for it", "[gpu][Camera][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	CHECK(TextRenderer::Get()->MeasureText("Text", 1.f) == 0.f);
	TextRenderer::Get()->Init();
	CHECK(TextRenderer::Get()->MeasureText("Text", 1.f) > 48.f);
	CHECK(TextRenderer::Get()->MeasureText("Text", 2.f) == 2.f * TextRenderer::Get()->MeasureText("Text", 1.f));

	SceneRenderer sceneRenderer;
	sceneRenderer.Init(Format::RGBA8_UNORM, Format::D32_FLOAT);
	Level level("Text");
	// In the middle, on the right and on the left. 540 is half of the picture's height.
	GameText text;
	text.Draw("I", { .position = { 0.5f, 0.6f }, .size = 540.f, .color = { 0.f, 1.f, 0.f }, .align = GameText::Align::Center });
	text.Draw("I", { .position = { 1.f, 0.6f }, .size = 540.f, .color = { 1.f, 0.f, 0.f }, .align = GameText::Align::Right });
	text.Draw("I", { .position = { 0.f, 0.6f }, .size = 540.f, .color = { 0.f, 0.f, 1.f } });

	constexpr uint32 Size = 64;
	std::vector<SceneTarget> targets(2);
	RHI::Ref<RHI::Buffer> readbacks[2];
	for (size_t i = 0; i < 2; ++i)
	{
		targets[i].name = "Text View " + std::to_string(i);
		targets[i].pColor = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Text Test Target", Size, Size, Format::RGBA8_UNORM));
		readbacks[i] = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Text Test Readback", Size * 256));
		REQUIRE(targets[i].pColor);
		REQUIRE(readbacks[i]);
	}
	targets[0].pText = &text;

	RenderGraph& graph = Renderer::Get()->GetGraph();
	sceneRenderer.Render(graph, &level, targets);
	text.Clear(); // The pass has its own.
	for (size_t i = 0; i < 2; ++i)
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
	Renderer::Get()->SubmitFrame();
	Renderer::Get()->Flush();

	// Pixels of a color (ABGR), and their average column.
	const auto find = [&](size_t view, uint32 color)
		{
			const uint8* pData = (const uint8*)readbacks[view]->Map();
			REQUIRE(pData);
			uint32 count = 0;
			float sum = 0.f;
			for (uint32 y = 0; y < Size; ++y)
				for (uint32 x = 0; x < Size; ++x)
					if (((const uint32*)(pData + y * 256))[x] == color) { ++count; sum += (float)x + 0.5f; }
			readbacks[view]->Unmap();
			return std::pair<uint32, float>(count, count > 0 ? sum / count : -1.f);
		};
	const auto [green, greenX] = find(0, 0xFF00FF00);
	const auto [red, redX] = find(0, 0xFF0000FF);
	const auto [blue, blueX] = find(0, 0xFFFF0000);
	CHECK(green > 20);
	CHECK(std::abs(greenX - Size * 0.5f) < 3.f);
	CHECK(red > 20);
	CHECK(redX > Size * 0.85f);
	CHECK(blue > 20);
	CHECK(blueX < Size * 0.15f);
	CHECK(find(1, 0xFF000000).first == Size * Size);

	sceneRenderer.Release();
	TextRenderer::Get()->Destory();
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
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
