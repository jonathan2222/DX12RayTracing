#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Render/MeshAsset.h"
#include "Render/MeshRegistry.h"
#include "Render/RangeAllocator.h"
#include "Render/Renderer.h"
#include "Scene/ComponentReflection.h"
#include "Scene/Components.h"
#include "Scene/Level.h"
#include "Scene/MeshRenderer.h"
#include "Core/Console.h"
#include "Core/JobSystem.h"

/*
	Tests for meshes: the range allocator of the geometry buffers, mesh assets (built-ins, FBX files, vertex merging),
	the MeshRegistry (cache, handles, uploads on the copy queue, frees once the GPU is done) and the MeshRenderer
	drawing a MeshComponent through the Renderer's frames.
	Run them with: UnitTests.exe [mesh]
*/
using namespace RS;

TEST_CASE("Range allocator", "[mesh]")
{
	RangeAllocator allocator(100);
	const uint64 a = allocator.Allocate(10);
	const uint64 b = allocator.Allocate(20);
	const uint64 c = allocator.Allocate(30);
	CHECK(a == 0);
	CHECK(b == 10);
	CHECK(c == 30);
	CHECK(allocator.GetUsed() == 60);
	CHECK(allocator.Allocate(41) == RangeAllocator::Invalid);
	CHECK(allocator.Allocate(0) == RangeAllocator::Invalid);

	// A freed range is reused (first fit), and neighbours merge back into one range.
	allocator.Free(b, 20);
	CHECK(allocator.GetFreeRangeCount() == 2);
	CHECK(allocator.Allocate(5) == 10);
	allocator.Free(10, 5);
	allocator.Free(a, 10);
	CHECK(allocator.GetFreeRangeCount() == 2);
	CHECK(allocator.GetLargestFreeRange() == 40);
	allocator.Free(c, 30);
	CHECK(allocator.GetFreeRangeCount() == 1);
	CHECK(allocator.GetLargestFreeRange() == 100);
	CHECK(allocator.GetUsed() == 0);
}

TEST_CASE("Mesh assets", "[mesh]")
{
	SECTION("Built-in meshes")
	{
		for (const std::string& name : MeshAsset::GetBuiltInNames())
		{
			std::shared_ptr<MeshAsset> pMesh = MeshAsset::Load(name);
			REQUIRE(pMesh);
			CHECK(pMesh->GetVertexCount() > 0);
			CHECK(pMesh->GetIndexCount() % 3 == 0);
			CHECK(pMesh->attributes.size() == pMesh->positions.size());
			CHECK(pMesh->submeshes.size() == 1);
			for (uint32 index : pMesh->indices)
				CHECK(index < pMesh->GetVertexCount());
		}
		std::shared_ptr<MeshAsset> pCube = MeshAsset::Load("@Cube");
		CHECK(pCube->GetVertexCount() == 24);	// 4 per face: faces do not share normals.
		CHECK(pCube->GetIndexCount() == 36);
		CHECK(pCube->boundsMin == glm::vec3(-0.5f));
		CHECK(pCube->boundsMax == glm::vec3(0.5f));
	}

	SECTION("Triangles are merged into shared vertices")
	{
		// Two triangles of a quad: the two vertices on the diagonal are the same.
		const std::vector<glm::vec3> positions = { {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 0, 0}, {1, 1, 0}, {0, 1, 0} };
		std::vector<MeshAttribute> attributes(positions.size(), MeshAttribute{ glm::vec3(0, 0, 1), glm::vec2(0.f) });
		MeshAsset quad = MeshAsset::FromTriangles("Quad", positions, attributes);
		CHECK(quad.GetVertexCount() == 4);
		CHECK(quad.GetIndexCount() == 6);
		REQUIRE(quad.Finalize()); // Adds the submesh and the bounds.
		CHECK(quad.submeshes.size() == 1);
		CHECK(quad.boundsMax == glm::vec3(1, 1, 0));

		// The same position with another normal is another vertex.
		attributes[3].normal = glm::vec3(0, 0, -1);
		CHECK(MeshAsset::FromTriangles("Quad", positions, attributes).GetVertexCount() == 5);
	}

	SECTION("FBX files and bad meshes")
	{
		Test::ErrorLogCounter errors;
		std::shared_ptr<MeshAsset> pSuzanne = MeshAsset::Load("Suzanne.fbx"); // From the engine's Models folder.
		REQUIRE(pSuzanne);
		CHECK(pSuzanne->GetIndexCount() == 968 * 3);
		CHECK(errors.GetCount() == 0);

		CHECK(MeshAsset::Load("NoSuchModel.fbx") == nullptr);
		CHECK(MeshAsset::Load("@NoSuchMesh") == nullptr);
		MeshAsset broken;
		broken.name = "Broken";
		broken.positions = { glm::vec3(0.f) };
		broken.indices = { 0, 0, 0 };
		CHECK_FALSE(broken.Finalize()); // No attributes.
		broken.attributes.resize(1);
		broken.indices = { 0, 0, 1 };
		CHECK_FALSE(broken.Finalize()); // Index out of range.
		CHECK(errors.GetCount() == 4);
	}
}

TEST_CASE("Mesh registry", "[gpu][mesh]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	MeshRegistry registry;
	registry.Init(MeshRegistryDesc{ .vertexCapacity = 1024, .indexCapacity = 4096 });

	const MeshHandle cube = registry.Load("@Cube");
	REQUIRE(cube.IsValid());
	CHECK(registry.Load("@Cube") == cube); // Cached by path.
	CHECK(registry.GetState(cube) == MeshRegistry::State::Queued);
	CHECK(registry.GetUsedVertices() == 24);
	std::shared_ptr<const MeshGpuInfo> pInfo = registry.GetInfo(cube);
	REQUIRE(pInfo);
	CHECK(pInfo->indexCount == 36);
	CHECK_FALSE(pInfo->uploaded);

	// A path that cannot be loaded gives an invalid handle and logs once.
	CHECK_FALSE(registry.Load("NoSuchModel.fbx").IsValid());
	CHECK_FALSE(registry.Load("NoSuchModel.fbx").IsValid());
	CHECK(errors.GetCount() == 1);

	// The upload pass writes the queued meshes on the copy queue.
	{
		RenderGraph graph;
		registry.AddUploadPass(graph, 1, 0);
		CHECK(registry.GetQueuedUploadCount() == 0);
		RGResourcePool pool;
		std::unique_ptr<RHI::CommandContext> pContext = graph.Execute(pool, "Mesh Test");
		REQUIRE(pContext);
		pContext->Finish(true);
		pool.ReleaseAll();
		const nlohmann::json json = graph.ToJson();
		REQUIRE(json["passes"].size() == 1);
		CHECK(json["passes"][0]["name"] == "Mesh Uploads");
		CHECK(json["passes"][0]["queue"] == "Copy");
	}
	CHECK(pInfo->uploaded);
	CHECK(registry.GetState(cube) == MeshRegistry::State::Uploaded);

	// A destroyed mesh's handle is invalid at once; its ranges are freed once the frames that could draw it are done.
	const MeshHandle sphere = registry.Load("@Sphere");
	const uint64 usedWithSphere = registry.GetUsedVertices();
	registry.Destroy(cube);
	CHECK_FALSE(registry.IsValid(cube));
	CHECK(registry.GetInfo(cube) == nullptr);
	CHECK(pInfo->vertexCount == 24); // A draw list holding the info can still read it.
	{
		RenderGraph graph;
		registry.AddUploadPass(graph, 2, 0);	// Frame 1 (when the cube was destroyed) is not done yet.
		CHECK(registry.GetUsedVertices() == usedWithSphere);
	}
	{
		RenderGraph graph;
		registry.AddUploadPass(graph, 3, 1);
		CHECK(registry.GetUsedVertices() == usedWithSphere - 24);
	}
	// The slot is reused with a new generation: the old handle stays invalid.
	const MeshHandle cubeAgain = registry.Load("@Cube");
	CHECK(cubeAgain.IsValid());
	CHECK_FALSE(cubeAgain == cube);
	CHECK_FALSE(registry.IsValid(cube));
	CHECK(registry.IsValid(sphere));

	registry.Release();
	CHECK(errors.GetCount() == 1);
}

TEST_CASE("Mesh component reflection", "[mesh][Scene]")
{
	ComponentReflection::RegisterBuiltIns();
	const ComponentInfo* pInfo = ComponentReflection::Find("Mesh");
	REQUIRE(pInfo);
	CHECK(pInfo->typeId == ECS::GetComponentTypeId<MeshComponent>());
	MeshComponent mesh;
	ComponentReflection::ComponentFromJson(*pInfo, &mesh, nlohmann::json{ {"Mesh", "Suzanne.fbx"}, {"Color", {1, 0, 0, 1}} });
	CHECK(mesh.mesh == "Suzanne.fbx");
	CHECK(mesh.color == glm::vec4(1, 0, 0, 1));
	CHECK(ComponentReflection::ComponentToJson(*pInfo, &mesh)["Texture"] == "");
}

TEST_CASE("Mesh renderer draws a MeshComponent once its mesh is uploaded", "[gpu][mesh][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	Renderer* pRenderer = Renderer::Get();
	{
		MeshRenderer meshRenderer;
		REQUIRE(meshRenderer.Init(Format::RGBA8_UNORM));

		// A green cube that fills the 4x4 target.
		Level level("Mesh Test");
		const LayerId layer = level.CreateLayer("Layer");
		const ECS::Entity entity = level.CreateEntity("Cube", layer);
		level.GetRegistry().Get<TransformComponent>(entity).scale = glm::vec3(4.f, 4.f, 1.f);
		level.GetRegistry().Add<MeshComponent>(entity).color = glm::vec4(0.f, 1.f, 0.f, 1.f);
		level.Update(0.f);

		RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Mesh Test Target", 4, 4,
			Format::RGBA8_UNORM, RHI::ClearValue::Color(1.f, 0.f, 0.f, 1.f)));
		RHI::Ref<RHI::Buffer> pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Mesh Test Readback", 4096));
		REQUIRE(pTarget);
		REQUIRE(pReadback);

		// Depth 0.25 to 0.75 (D3D clips z outside 0..1). Only ambient light, all of it: the pixels are the color and a
		// little white that is reflected.
		const glm::mat4 viewProjection = glm::scale(glm::vec3(1.f, 1.f, 0.5f)) * glm::translate(glm::vec3(0.f, 0.f, 1.f));
		const MeshRenderOptions options;
		LightingSettings& lighting = level.GetSettings().lighting;
		lighting.skyColor = lighting.groundColor = glm::vec3(1.f);
		lighting.ambientIntensity = 1.f;
		level.GetRegistry().Add<LightComponent>(entity).enabled = false; // Instead of the default sun.

		auto renderFrame = [&]()
			{
				RenderGraph& graph = pRenderer->GetGraph();
				std::shared_ptr<const MeshDrawList> pList = meshRenderer.Extract(graph, level, viewProjection, options);
				const RGTexture target = graph.Import(pTarget);
				graph.AddPass("Meshes", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.WriteRenderTarget(target);
						MeshRenderer::DeclareReads(builder, *pList);
					},
					[target, pList](RGContext& ctx)
					{
						RHI::Texture& texture = ctx.Get(target);
						ctx->ClearColor(texture);
						ctx->SetRenderTarget(&texture, nullptr);
						ctx->SetViewportAndScissor(0, 0, 4, 4);
						MeshRenderer::Draw(ctx, *pList);
					});
				RHI::Ref<RHI::Buffer> pBuffer = pReadback;
				graph.AddPass("Readback", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(target, RHI::ResourceState::CopySource);
						builder.Write(pBuffer, RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[target, pBuffer](RGContext& ctx) { ctx->ReadbackTexture(*pBuffer, ctx.Get(target)); });
				pRenderer->SubmitFrame();
				pRenderer->Flush();
				const uint32* pData = (const uint32*)pReadback->Map();
				REQUIRE(pData);
				const uint32 pixel = pData[0];
				pReadback->Unmap();
				return pixel;
			};

		// Frame 1 loads the cube and queues it: it is not drawn yet. Frame 2 starts with its upload on the copy queue.
		CHECK(renderFrame() == 0xFF0000FF);
		CHECK(meshRenderer.GetLastMeshCount() == 1);
		pRenderer->RequestGraphDump();
		const uint32 pixel = renderFrame();
		CHECK((pixel & 0xFF00FF00) == 0xFF00FF00);
		CHECK((pixel & 0xFF) < 40);
		CHECK((pixel >> 16 & 0xFF) < 40);
		nlohmann::json json;
		REQUIRE(pRenderer->GetLastGraph(json) > 0);
		CHECK(json["passes"][0]["name"] == "Mesh Uploads");
		CHECK(json["passes"][0]["ranOn"] == "Copy");

		meshRenderer.Release();
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Mesh renderer culls instances outside the view on the GPU", "[gpu][mesh][renderer]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	Renderer::Get()->Init(RendererDesc{});
	Renderer* pRenderer = Renderer::Get();
	{
		MeshRenderer meshRenderer;
		REQUIRE(meshRenderer.Init(Format::RGBA8_UNORM));

		// Three cubes (one batch): two in the view, one far to the side.
		Level level("Cull Test");
		const LayerId layer = level.CreateLayer("Layer");
		for (float x : { 0.f, 0.5f, 100.f })
		{
			const ECS::Entity entity = level.CreateEntity("Cube", layer);
			level.GetRegistry().Get<TransformComponent>(entity).position = glm::vec3(x, 0.f, 0.f);
			level.GetRegistry().Get<TransformComponent>(entity).scale = glm::vec3(0.25f);
			level.GetRegistry().Add<MeshComponent>(entity);
		}
		level.Update(0.f);

		RHI::Ref<RHI::Texture> pTarget = pDevice->CreateTexture(RHI::TextureDesc::RenderTarget("Cull Test Target", 4, 4, Format::RGBA8_UNORM));
		RHI::Ref<RHI::Buffer> pReadback = pDevice->CreateBuffer(RHI::BufferDesc::ReadbackBuffer("Cull Test Readback", 16));
		REQUIRE(pTarget);
		REQUIRE(pReadback);
		const glm::mat4 viewProjection = glm::scale(glm::vec3(1.f, 1.f, 0.5f)) * glm::translate(glm::vec3(0.f, 0.f, 1.f));

		// Draws the level and returns the instance count of the batch's indirect draw arguments.
		auto renderFrame = [&]()
			{
				RenderGraph& graph = pRenderer->GetGraph();
				std::shared_ptr<const MeshDrawList> pList = meshRenderer.Extract(graph, level, viewProjection);
				REQUIRE(pList->batches.size() == 1);
				CHECK(pList->batches[0].instanceCount == 3);
				const RGTexture target = graph.Import(pTarget);
				graph.AddPass("Meshes", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.WriteRenderTarget(target);
						MeshRenderer::DeclareReads(builder, *pList);
					},
					[target, pList](RGContext& ctx)
					{
						RHI::Texture& texture = ctx.Get(target);
						ctx->ClearColor(texture);
						ctx->SetRenderTarget(&texture, nullptr);
						ctx->SetViewportAndScissor(0, 0, 4, 4);
						MeshRenderer::Draw(ctx, *pList);
					});
				RHI::Ref<RHI::Buffer> pBuffer = pReadback;
				const RGBuffer args = pList->args;
				graph.AddPass("Read Arguments", RGQueue::Graphics,
					[&](RGBuilder& builder)
					{
						builder.Read(target);	// After the draws.
						builder.Read(args, RHI::ResourceState::CopySource);
						builder.Write(pBuffer, RHI::ResourceState::CopyDest);
						builder.SideEffect();
					},
					[args, pBuffer](RGContext& ctx) { ctx->CopyBufferRegion(*pBuffer, 0, ctx.Get(args), 0, 16); });
				pRenderer->SubmitFrame();
				pRenderer->Flush();
				const uint32* pData = (const uint32*)pReadback->Map();
				REQUIRE(pData);
				const uint32 vertexCount = pData[0];
				const uint32 instanceCount = pData[1];
				pReadback->Unmap();
				CHECK(vertexCount == 36);
				return instanceCount;
			};

		CHECK(renderFrame() == 2);
		Console::Get()->ExecuteCommand("r.meshCulling 0");
		CHECK(renderFrame() == 3);
		Console::Get()->ExecuteCommand("r.meshCulling 1");
		CHECK(renderFrame() == 2);
		meshRenderer.Release();
	}
	Renderer::Get()->Release();
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Mesh renderer groups many meshes into batches in parallel", "[gpu][mesh][jobs]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;
	JobSystem::Get()->Init(3);
	Renderer::Get()->Init(RendererDesc{});
	{
		MeshRenderer meshRenderer;
		REQUIRE(meshRenderer.Init(Format::RGBA8_UNORM));

		// 3000 cubes and 2000 spheres (several ranges of 1024), with 1000 more cubes in a hidden layer.
		Level level("Batch Test");
		const LayerId shown = level.CreateLayer("Shown");
		const LayerId hidden = level.CreateLayer("Hidden");
		for (uint32 i = 0; i < 6000; ++i)
		{
			const ECS::Entity entity = level.CreateEntity("Mesh", i < 5000 ? shown : hidden);
			MeshComponent& mesh = level.GetRegistry().Add<MeshComponent>(entity);
			mesh.mesh = (i % 5 < 2 && i < 5000) ? "@Sphere" : "@Cube";
		}
		level.GetLayer(hidden)->visible = false;
		level.Update(0.f);

		std::shared_ptr<const MeshDrawList> pList = meshRenderer.Extract(Renderer::Get()->GetGraph(), level, glm::mat4(1.f));
		CHECK(pList->meshCount == 5000);
		CHECK(pList->instanceCount == 5000);
		REQUIRE(pList->batches.size() == 2);
		uint32 cubes = 0, spheres = 0;
		for (const MeshDrawList::Batch& batch : pList->batches)
			(batch.pMesh->indexCount == 36 ? cubes : spheres) += batch.instanceCount;
		CHECK(cubes == 3000);
		CHECK(spheres == 2000);
		CHECK(meshRenderer.GetLastBatchCount() == 2);

		Renderer::Get()->SubmitFrame();
		Renderer::Get()->Flush();
		meshRenderer.Release();
	}
	Renderer::Get()->Release();
	JobSystem::Get()->Release();
	CHECK(errors.GetCount() == 0);
}
