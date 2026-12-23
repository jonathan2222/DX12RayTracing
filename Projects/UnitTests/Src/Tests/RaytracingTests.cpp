#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include "Graphics/RHI/RHIShaderPreprocessor.h"

#include <cstring>

// Acceleration structures (RHIResources.h) and inline ray tracing. The [gpu] tests trace rays with
// Assets/Shaders/Tests/RayQuery.rshader. Run only them with: UnitTests.exe [raytracing]
using namespace RS::RHI;

namespace
{
	struct RayQueryTestBindings : public ShaderBindings
	{
		RSE_ACCELERATION_STRUCTURE_BINDING(scene);
		RSE_BUFFER_RW_BINDING(hits);
		RSE_BUFFER_RW_BINDING(distances);
		RSE_SCALAR_BINDING(uint32, width);
	};

	constexpr uint32 GridWidth = 5;	// Rays at x and y = -2, -1, 0, 1, 2.

	RaytracingInstance MakeInstance(uint32 id, float scale, float x, float z, const Buffer& blas)
	{
		RaytracingInstance instance;
		instance.transform[0][0] = scale;
		instance.transform[1][1] = scale;
		instance.transform[2][2] = scale;
		instance.transform[0][3] = x;
		instance.transform[2][3] = z;
		instance.instanceID = id;
		instance.accelerationStructure = blas.GetGPUAddress();
		return instance;
	}

	std::vector<uint32> ReadBack(Device& device, Buffer& buffer)
	{
		Ref<Buffer> pReadback = device.CreateBuffer(BufferDesc::ReadbackBuffer("Test Readback", buffer.GetSize()));
		REQUIRE(pReadback);
		auto pContext = device.BeginCommandContext("Test Readback");
		pContext->CopyBuffer(*pReadback, buffer);
		pContext->Finish(true);
		std::vector<uint32> result(buffer.GetSize() / sizeof(uint32));
		const void* pData = pReadback->Map();
		REQUIRE(pData);
		memcpy(result.data(), pData, buffer.GetSize());
		pReadback->Unmap();
		return result;
	}

	float AsFloat(uint32 value)
	{
		float f;
		memcpy(&f, &value, sizeof(f));
		return f;
	}
}

TEST_CASE("Acceleration structure buffers are validated", "[raytracing]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsRaytracing)
		SKIP("The GPU has no ray tracing support.");

	{
		Test::ErrorLogCounter errors;
		Ref<Buffer> pStructure = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Structure", 4096));
		REQUIRE(pStructure);
		CHECK(pStructure->GetCurrentState() == ResourceState::AccelerationStructure);
		CHECK(pStructure->GetGPUAddress() != 0);
		BufferView* pView = pStructure->GetDefaultView();
		REQUIRE(pView);
		CHECK(pView->GetDesc().type == BufferViewType::AccelerationStructure);
		CHECK(pView->GetBindlessIndex() != InvalidBindlessIndex);
		CHECK(errors.GetCount() == 0);
	}
	{
		Test::ErrorLogCounter errors;
		BufferDesc desc = BufferDesc::AccelerationStructure("Test Bad Structure", 4096);
		desc.usage |= BufferUsage::UnorderedAccess;
		CHECK_FALSE(pDevice->CreateBuffer(desc));
		desc = BufferDesc::AccelerationStructure("Test Upload Structure", 4096);
		desc.memoryType = MemoryType::Upload;
		CHECK_FALSE(pDevice->CreateBuffer(desc));
		CHECK(errors.GetCount() == 2);
	}
	{
		Test::ErrorLogCounter errors;
		Ref<Buffer> pStructure = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Structure Views", 4096));
		REQUIRE(pStructure);
		CHECK(pStructure->GetDefaultRWView() == nullptr);
		BufferViewDesc viewDesc;
		viewDesc.type = BufferViewType::Structured;
		CHECK_FALSE(pDevice->CreateBufferView(pStructure, viewDesc));
		CHECK(errors.GetCount() == 2);
	}
}

TEST_CASE("Shader bindings check acceleration structure types", "[raytracing][ShaderBindings]")
{
	const ShaderBindingLayout& layout = ShaderBindingLayout::Get<RayQueryTestBindings>();
	const ShaderBindingEntry* pScene = layout.Find("scene");
	REQUIRE(pScene);
	CHECK(pScene->kind == ShaderBindingKind::AccelerationStructure);
	CHECK(IsResource(pScene->kind));

	std::string output, error;
	CHECK(ShaderPreprocessor::Process("bindings RayQueryTestBindings { RaytracingAccelerationStructure scene; }\n", "Test.rshader", &layout, output, error));
	CHECK(error.empty());
	CHECK(output.find("RaytracingAccelerationStructure RS_Get_scene()") != std::string::npos);
	// Without a declaration the type still is an acceleration structure.
	CHECK(ShaderPreprocessor::Process("void f() {}\n", "Test.rshader", &layout, output, error));
	CHECK(output.find("RaytracingAccelerationStructure RS_Get_scene()") != std::string::npos);
	// A buffer type for an acceleration structure binding, and the other way around.
	CHECK_FALSE(ShaderPreprocessor::Process("bindings RayQueryTestBindings { ByteAddressBuffer scene; }\n", "Test.rshader", &layout, output, error));
	CHECK(error.find("RaytracingAccelerationStructure") != std::string::npos);
	CHECK_FALSE(ShaderPreprocessor::Process("bindings RayQueryTestBindings { RaytracingAccelerationStructure hits; }\n", "Test.rshader", &layout, output, error));
	CHECK(error.find("RSE_ACCELERATION_STRUCTURE_BINDING") != std::string::npos);
}

TEST_CASE("Rays hit the instances of a top level acceleration structure", "[gpu][raytracing]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	if (!pDevice->GetCapabilities().supportsInlineRaytracing || !pDevice->GetCapabilities().supportsBindlessResources)
		SKIP("The GPU has no inline ray tracing (DXR 1.1) or no bindless support.");
	Test::ErrorLogCounter errors;

	// A 2x2 quad at z = 0, with an index buffer.
	const float vertices[] = { -1, -1, 0,   1, -1, 0,   1, 1, 0,   -1, 1, 0 };
	const uint32 indices[] = { 0, 1, 2, 0, 2, 3 };
	Ref<Buffer> pVertices = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Quad Vertices", 4, 12), vertices);
	Ref<Buffer> pIndices = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Quad Indices", 6, 4), indices);
	REQUIRE((pVertices && pIndices));

	AccelerationStructureInputs blasInputs;
	blasInputs.type = AccelerationStructureType::BottomLevel;
	blasInputs.flags = AccelerationStructureFlags::PreferFastTrace;
	RaytracingTriangles triangles;
	triangles.pVertices = pVertices.get();
	triangles.vertexCount = 4;
	triangles.pIndices = pIndices.get();
	triangles.indexCount = 6;
	blasInputs.triangles = { triangles };
	const AccelerationStructureSizes blasSizes = pDevice->GetAccelerationStructureSizes(blasInputs);
	CHECK(blasSizes.resultSize > 0);
	CHECK(blasSizes.resultSize % 256 == 0);
	CHECK(blasSizes.scratchSize > 0);

	Ref<Buffer> pBlas = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Quad BLAS", blasSizes.resultSize));
	REQUIRE(pBlas);

	// Instance 7: the quad at half size around the origin (hit by the ray at x = y = 0, 5 units away).
	// Instance 9: at half size around x = 2, one unit further (the ray at x = 2, y = 0, 6 units away).
	const RaytracingInstance instances[] = { MakeInstance(7, 0.5f, 0.f, 0.f, *pBlas), MakeInstance(9, 0.5f, 2.f, 1.f, *pBlas) };
	Ref<Buffer> pInstances = pDevice->CreateBuffer(BufferDesc::UploadBuffer("Test Instances", sizeof(instances)), instances);
	REQUIRE(pInstances);

	AccelerationStructureInputs tlasInputs;
	tlasInputs.type = AccelerationStructureType::TopLevel;
	tlasInputs.pInstances = pInstances.get();
	tlasInputs.instanceCount = 2;
	const AccelerationStructureSizes tlasSizes = pDevice->GetAccelerationStructureSizes(tlasInputs);
	Ref<Buffer> pTlas = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test TLAS", tlasSizes.resultSize));
	AccelerationStructureInputs emptyInputs = tlasInputs;
	emptyInputs.instanceCount = 0;
	Ref<Buffer> pEmptyTlas = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Empty TLAS", pDevice->GetAccelerationStructureSizes(emptyInputs).resultSize));
	// One scratch buffer for all builds, the BLAS and the TLAS at different offsets.
	const uint64 tlasScratchOffset = blasSizes.scratchSize;
	Ref<Buffer> pScratch = pDevice->CreateBuffer(BufferDesc::RawBuffer("Test Scratch", tlasScratchOffset + tlasSizes.scratchSize, true));
	REQUIRE((pTlas && pEmptyTlas && pScratch));

	ShaderDesc shaderDesc;
	shaderDesc.path = "Tests/RayQuery.rshader";
	shaderDesc.isInternalPath = true;
	shaderDesc.typeFlags = RS::ShaderTypeFlag::Compute;
	shaderDesc.bindings = &ShaderBindingLayout::Get<RayQueryTestBindings>();
	ComputePipelineDesc pipelineDesc;
	pipelineDesc.name = "Test Ray Query";
	pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
	REQUIRE(pipelineDesc.shader);
	Ref<ComputePipeline> pPipeline = pDevice->CreateComputePipeline(pipelineDesc);
	REQUIRE(pPipeline);

	const uint32 rayCount = GridWidth * GridWidth;
	Ref<Buffer> pHits = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Hits", rayCount, sizeof(uint32), true));
	Ref<Buffer> pDistances = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Distances", rayCount, sizeof(uint32), true));
	REQUIRE((pHits && pDistances));

	auto trace = [&](Buffer* pScene, StateTracking tracking)
		{
			auto pContext = pDevice->BeginCommandContext("Test Trace", QueueType::Graphics, tracking);
			if (tracking == StateTracking::Explicit)
			{
				// Declare every state, as the render graph does. Acceleration structures stay in their one state.
				auto barrier = [&](Buffer& buffer, ResourceState state) { pContext->Barrier(buffer, buffer.GetCurrentState(), state); };
				barrier(*pVertices, ResourceState::NonPixelShaderResource);
				barrier(*pIndices, ResourceState::NonPixelShaderResource);
				barrier(*pScratch, ResourceState::UnorderedAccess);
				barrier(*pBlas, ResourceState::AccelerationStructure);
				barrier(*pTlas, ResourceState::AccelerationStructure);
				barrier(*pEmptyTlas, ResourceState::AccelerationStructure);
				barrier(*pHits, ResourceState::UnorderedAccess);
				barrier(*pDistances, ResourceState::UnorderedAccess);
			}
			// The BLAS, then the TLAS that points to it: the build's UAV barrier orders them.
			pContext->BuildAccelerationStructure(blasInputs, *pBlas, *pScratch);
			pContext->BuildAccelerationStructure(tlasInputs, *pTlas, *pScratch, tlasScratchOffset);
			pContext->BuildAccelerationStructure(emptyInputs, *pEmptyTlas, *pScratch, tlasScratchOffset);

			RayQueryTestBindings bindings;
			bindings.scene = pScene;
			bindings.hits = pHits;
			bindings.distances = pDistances;
			bindings.width = GridWidth;
			pContext->SetPipeline(*pPipeline);
			pContext->SetBindings(bindings);
			pContext->Dispatch1D(rayCount, 64);
			pContext->Finish(true);
		};
	auto expectHits = [&](bool any, float further = 0.f)
		{
			const std::vector<uint32> hits = ReadBack(*pDevice, *pHits);
			const std::vector<uint32> distances = ReadBack(*pDevice, *pDistances);
			for (uint32 i = 0; i < rayCount; ++i)
			{
				const int32 x = (int32)(i % GridWidth) - 2;
				const int32 y = (int32)(i / GridWidth) - 2;
				uint32 expected = 0;
				float distance = -1.f;
				if (any && x == 0 && y == 0) { expected = 1 + 7; distance = 5.f + further; }
				if (any && x == 2 && y == 0) { expected = 1 + 9; distance = 6.f + further; }
				INFO("ray " << i << " at x = " << x << ", y = " << y);
				CHECK(hits[i] == expected);
				CHECK(AsFloat(distances[i]) == Catch::Approx(distance));
			}
		};

	SECTION("Automatic state tracking")
	{
		trace(pTlas.get(), StateTracking::Automatic);
		expectHits(true);
	}
	SECTION("Explicit state tracking, as the render graph records")
	{
		trace(pTlas.get(), StateTracking::Explicit);
		expectHits(true);
	}
	SECTION("A bottom level structure updated from another one, and in place")
	{
		AccelerationStructureInputs inputs = blasInputs;
		inputs.flags |= AccelerationStructureFlags::AllowUpdate;
		CHECK(blasSizes.updateScratchSize == 0);
		const AccelerationStructureSizes sizes = pDevice->GetAccelerationStructureSizes(inputs);
		CHECK(sizes.updateScratchSize > 0);
		Ref<Buffer> pSource = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Update Source", sizes.resultSize));
		Ref<Buffer> pUpdated = pDevice->CreateBuffer(BufferDesc::AccelerationStructure("Test Updated BLAS", sizes.resultSize));
		Ref<Buffer> pUpdateScratch = pDevice->CreateBuffer(BufferDesc::RawBuffer("Test Update Scratch", std::max(sizes.scratchSize, sizes.updateScratchSize), true));
		// The quad one and two units further, which is half of that in the instances.
		const float moved[] = { -1, -1, 1,   1, -1, 1,   1, 1, 1,   -1, 1, 1,   -1, -1, 2,   1, -1, 2,   1, 1, 2,   -1, 1, 2 };
		Ref<Buffer> pMoved = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Test Moved Vertices", 8, 12), moved);
		REQUIRE((pSource && pUpdated && pUpdateScratch && pMoved));
		const RaytracingInstance movedInstances[] = { MakeInstance(7, 0.5f, 0.f, 0.f, *pUpdated), MakeInstance(9, 0.5f, 2.f, 1.f, *pUpdated) };
		Ref<Buffer> pMovedInstances = pDevice->CreateBuffer(BufferDesc::UploadBuffer("Test Moved Instances", sizeof(movedInstances)), movedInstances);
		REQUIRE(pMovedInstances);
		tlasInputs.pInstances = pMovedInstances.get();

		const auto update = [&](Buffer& source, uint64 offset, bool build)
			{
				auto pContext = pDevice->BeginCommandContext("Test Update", QueueType::Graphics);
				if (build)
					pContext->BuildAccelerationStructure(inputs, source, *pUpdateScratch);
				AccelerationStructureInputs movedInputs = inputs;
				movedInputs.triangles[0].pVertices = pMoved.get();
				movedInputs.triangles[0].vertexOffset = offset;
				pContext->UpdateAccelerationStructure(movedInputs, source, *pUpdated, *pUpdateScratch);
				pContext->Finish(true);
			};
		update(*pSource, 0, true);
		trace(pTlas.get(), StateTracking::Automatic);
		expectHits(true, 0.5f);
		update(*pUpdated, 4 * 12, false);
		trace(pTlas.get(), StateTracking::Automatic);
		expectHits(true, 1.f);
	}
	SECTION("An empty top level structure")
	{
		trace(pEmptyTlas.get(), StateTracking::Automatic);
		expectHits(false);
	}
	SECTION("Only instances no ray can hit, as in a level where no mesh casts shadows")
	{
		RaytracingInstance hidden[] = { instances[0], instances[1] };
		hidden[0].mask = hidden[1].mask = 0;
		Ref<Buffer> pHidden = pDevice->CreateBuffer(BufferDesc::UploadBuffer("Test Hidden Instances", sizeof(hidden)), hidden);
		REQUIRE(pHidden);
		tlasInputs.pInstances = pHidden.get();
		trace(pTlas.get(), StateTracking::Automatic);
		expectHits(false);
	}
	SECTION("No structure bound: an empty scene, without an error")
	{
		trace(nullptr, StateTracking::Automatic);
		expectHits(false);
	}
	CHECK(errors.GetCount() == 0);
}
