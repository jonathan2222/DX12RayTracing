#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include <atomic>
#include <thread>

/*
	Tests for work on several queues: fence values, waits between queues, explicit state tracking, the commands each
	queue accepts, and submitting from several threads. Run only the GPU ones with: UnitTests.exe [gpu]
*/
using namespace RS::RHI;

// ================================================== Without a device ==================================================

TEST_CASE("Fence values carry their queue", "[rhi][queues]")
{
	for (QueueType queue : { QueueType::Graphics, QueueType::Compute, QueueType::Copy })
	{
		const uint64 value = MakeFenceValue(queue, 42);
		CHECK(GetFenceQueue(value) == queue);
		CHECK(GetFenceCounter(value) == 42);
		CHECK(MakeFenceValue(queue, 43) > value); // Values of one queue grow with the counter.
	}
	// The same counter on different queues gives different values.
	CHECK(MakeFenceValue(QueueType::Graphics, 1) != MakeFenceValue(QueueType::Compute, 1));
	CHECK(MakeFenceValue(QueueType::Compute, 1) != MakeFenceValue(QueueType::Copy, 1));
	// Graphics values are the plain counter, so 0 means "nothing to wait for".
	CHECK(MakeFenceValue(QueueType::Graphics, 0) == 0);
	CHECK(GetFenceQueue(0) == QueueType::Graphics);
	CHECK(GetFenceCounter(FenceCounterMask) == FenceCounterMask);
}

TEST_CASE("Resource states allowed on each queue", "[rhi][queues]")
{
	using S = ResourceState;
	for (QueueType queue : { QueueType::Graphics, QueueType::Compute, QueueType::Copy })
	{
		CHECK(IsStateValidOnQueue(S::Common, queue));
		CHECK(IsStateValidOnQueue(S::CopyDest, queue));
		CHECK(IsStateValidOnQueue(S::CopySource, queue));
	}

	CHECK(IsStateValidOnQueue(S::RenderTarget, QueueType::Graphics));
	CHECK(IsStateValidOnQueue(S::ShaderResource, QueueType::Graphics));
	CHECK(IsStateValidOnQueue(S::GenericRead, QueueType::Graphics));

	CHECK(IsStateValidOnQueue(S::UnorderedAccess, QueueType::Compute));
	CHECK(IsStateValidOnQueue(S::NonPixelShaderResource, QueueType::Compute));
	CHECK(IsStateValidOnQueue(S::VertexAndConstantBuffer, QueueType::Compute));
	CHECK(IsStateValidOnQueue(S::IndirectArgument, QueueType::Compute));
	CHECK_FALSE(IsStateValidOnQueue(S::PixelShaderResource, QueueType::Compute));
	CHECK_FALSE(IsStateValidOnQueue(S::ShaderResource, QueueType::Compute));
	CHECK_FALSE(IsStateValidOnQueue(S::RenderTarget, QueueType::Compute));
	CHECK_FALSE(IsStateValidOnQueue(S::DepthWrite, QueueType::Compute));
	CHECK_FALSE(IsStateValidOnQueue(S::GenericRead, QueueType::Compute));

	CHECK_FALSE(IsStateValidOnQueue(S::UnorderedAccess, QueueType::Copy));
	CHECK_FALSE(IsStateValidOnQueue(S::NonPixelShaderResource, QueueType::Copy));
	CHECK_FALSE(IsStateValidOnQueue(S::CopyDest | S::RenderTarget, QueueType::Copy));
}

TEST_CASE("Shader resource state on the compute queue", "[rhi][queues]")
{
	using S = ResourceState;
	CHECK(AdaptStateToQueue(S::ShaderResource, QueueType::Compute) == S::NonPixelShaderResource);
	CHECK(AdaptStateToQueue(S::ShaderResource, QueueType::Graphics) == S::ShaderResource);
	CHECK(AdaptStateToQueue(S::UnorderedAccess, QueueType::Compute) == S::UnorderedAccess);
	CHECK(AdaptStateToQueue(S::PixelShaderResource, QueueType::Compute) == S::PixelShaderResource); // Not valid there, left for validation to report.
}

TEST_CASE("Resource state compatibility", "[rhi][queues]")
{
	using S = ResourceState;
	// Equal states always work.
	CHECK(IsStateCompatible(S::RenderTarget, S::RenderTarget));
	CHECK(IsStateCompatible(S::Common, S::Common));
	// A combined read state covers each of its parts.
	CHECK(IsStateCompatible(S::ShaderResource, S::PixelShaderResource));
	CHECK(IsStateCompatible(S::ShaderResource, S::NonPixelShaderResource));
	CHECK(IsStateCompatible(S::GenericRead, S::IndexBuffer));
	CHECK(IsStateCompatible(S::DepthRead | S::ShaderResource, S::DepthRead));
	// ...but not more than it has.
	CHECK_FALSE(IsStateCompatible(S::PixelShaderResource, S::ShaderResource));
	CHECK_FALSE(IsStateCompatible(S::CopySource, S::IndexBuffer));
	// Write states and Common need an exact match.
	CHECK_FALSE(IsStateCompatible(S::UnorderedAccess, S::NonPixelShaderResource));
	CHECK_FALSE(IsStateCompatible(S::GenericRead, S::Common));
	CHECK_FALSE(IsStateCompatible(S::Common, S::CopySource));
	CHECK_FALSE(IsStateCompatible(S::CopyDest, S::CopySource));

	CHECK(IsWriteState(S::UnorderedAccess));
	CHECK(IsWriteState(S::CopyDest));
	CHECK_FALSE(IsWriteState(S::GenericRead));
	CHECK_FALSE(IsWriteState(S::Common));
}

// ================================================== On the GPU ==================================================

namespace
{
	std::vector<uint32> ReadBufferOnGraphics(Device& device, Buffer& buffer, uint64 waitFence = 0)
	{
		Ref<Buffer> pReadback = device.CreateBuffer(BufferDesc::ReadbackBuffer("Queue Test Readback", buffer.GetSize()));
		REQUIRE(pReadback);

		auto pContext = device.BeginCommandContext("Queue Test Read");
		pContext->AddQueueWait(waitFence);
		pContext->CopyBuffer(*pReadback, buffer);
		pContext->Finish(true);

		std::vector<uint32> result(buffer.GetSize() / sizeof(uint32));
		const void* pData = pReadback->Map();
		REQUIRE(pData);
		memcpy(result.data(), pData, buffer.GetSize());
		pReadback->Unmap();
		return result;
	}

	Ref<ComputePipeline> CreateWriteIndicesPipeline(Device& device)
	{
		BindingLayoutDesc layoutDesc;
		layoutDesc.name = "Queue Test Compute Layout";
		layoutDesc.parameters = { BindingParameter::ConstantBuffer(0), BindingParameter::BufferUAV(0) };

		ShaderDesc shaderDesc;
		shaderDesc.path = "Tests/WriteIndices.hlsl"; // output[i] = i * multiplier
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = RS::ShaderTypeFlag::Compute;

		ComputePipelineDesc pipelineDesc;
		pipelineDesc.name = "Queue Test Compute Pipeline";
		pipelineDesc.shader = device.CreateShader(shaderDesc);
		pipelineDesc.bindingLayout = device.CreateBindingLayout(layoutDesc);
		return device.CreateComputePipeline(pipelineDesc);
	}

	// Records "output[i] = i * multiplier" for 'count' elements.
	void RecordWriteIndices(CommandContext& context, ComputePipeline& pipeline, Buffer& output, uint32 count, uint32 multiplier)
	{
		context.SetPipeline(pipeline);
		const uint32 constants[2] = { count, multiplier };
		context.SetDynamicConstantBuffer(0, sizeof(constants), constants);
		context.SetBufferUAV(1, output);
		context.Dispatch1D(count, 64);
	}
}

TEST_CASE("Each queue returns its own fence values", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::RawBuffer("Queue Test Fences", 256));
	REQUIRE(pBuffer);

	for (QueueType queue : { QueueType::Graphics, QueueType::Compute, QueueType::Copy })
	{
		CAPTURE(ToString(queue));
		auto pFirst = pDevice->BeginCommandContext("Fence 1", queue);
		pFirst->FillBuffer(*pBuffer, 0, 1, 256);
		const uint64 first = pFirst->Finish();

		auto pSecond = pDevice->BeginCommandContext("Fence 2", queue);
		pSecond->FillBuffer(*pBuffer, 0, 2, 256);
		const uint64 second = pSecond->Finish();

		CHECK(GetFenceQueue(first) == queue);
		CHECK(GetFenceQueue(second) == queue);
		CHECK(second > first);

		pDevice->WaitForFence(second);
		CHECK(pDevice->IsFenceComplete(first));
		CHECK(pDevice->IsFenceComplete(second));

		// Bring the buffer back to Common, so the next queue can use it.
		auto pReset = pDevice->BeginCommandContext("Fence Reset");
		pReset->Transition(*pBuffer, ResourceState::Common);
		pDevice->WaitForFence(pReset->Finish());
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Upload on the copy queue, read on the graphics queue", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	const uint32 count = 1024;
	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Queue Test Upload", count, sizeof(uint32)));
	REQUIRE(pBuffer);

	std::vector<uint32> data(count);
	for (uint32 i = 0; i < count; ++i)
		data[i] = i * 7 + 1;

	auto pUpload = pDevice->BeginCommandContext("Copy Queue Upload", QueueType::Copy);
	pUpload->UpdateBuffer(*pBuffer, 0, data.data(), data.size() * sizeof(uint32));
	const uint64 uploaded = pUpload->Finish();
	CHECK(GetFenceQueue(uploaded) == QueueType::Copy);

	// The graphics queue waits on the GPU, so the CPU does not block here.
	CHECK(ReadBufferOnGraphics(*pDevice, *pBuffer, uploaded) == data);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Async compute writes, the graphics queue waits and reads", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<ComputePipeline> pPipeline = CreateWriteIndicesPipeline(*pDevice);
	REQUIRE(pPipeline);

	const uint32 count = 64 * 1024;
	Ref<Buffer> pOutput = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Queue Test Async Output", count, sizeof(uint32), true));
	REQUIRE(pOutput);

	SECTION("Wait with CommandContext::AddQueueWait")
	{
		auto pCompute = pDevice->BeginCommandContext("Async Compute", QueueType::Compute);
		RecordWriteIndices(*pCompute, *pPipeline, *pOutput, count, 5);
		// The graphics queue can only take the buffer from Common (or a state both queues allow).
		pCompute->Transition(*pOutput, ResourceState::Common);
		const uint64 computed = pCompute->Finish();
		CHECK(GetFenceQueue(computed) == QueueType::Compute);

		const std::vector<uint32> result = ReadBufferOnGraphics(*pDevice, *pOutput, computed);
		bool allMatch = true;
		for (uint32 i = 0; i < count; ++i)
			allMatch &= result[i] == i * 5;
		CHECK(allMatch);
	}

	SECTION("Wait with Device::QueueWait")
	{
		auto pCompute = pDevice->BeginCommandContext("Async Compute", QueueType::Compute);
		RecordWriteIndices(*pCompute, *pPipeline, *pOutput, count, 9);
		pCompute->Transition(*pOutput, ResourceState::Common);
		pDevice->QueueWait(QueueType::Graphics, pCompute->Finish());

		const std::vector<uint32> result = ReadBufferOnGraphics(*pDevice, *pOutput);
		bool allMatch = true;
		for (uint32 i = 0; i < count; ++i)
			allMatch &= result[i] == i * 9;
		CHECK(allMatch);
	}
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Explicit state tracking records the declared barriers", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::RawBuffer("Queue Test Explicit", 64));
	Ref<Buffer> pReadback = pDevice->CreateBuffer(BufferDesc::ReadbackBuffer("Queue Test Explicit Readback", 64));
	REQUIRE(pBuffer);
	REQUIRE(pReadback);
	REQUIRE(pBuffer->GetCurrentState() == ResourceState::Common);

	auto pContext = pDevice->BeginCommandContext("Explicit", QueueType::Graphics, StateTracking::Explicit);
	CHECK(pContext->GetStateTracking() == StateTracking::Explicit);
	pContext->Barrier(*pBuffer, ResourceState::Common, ResourceState::CopyDest);
	pContext->FillBuffer(*pBuffer, 0, 0xABCD, 64);
	pContext->Barrier(*pBuffer, ResourceState::CopyDest, ResourceState::CopySource);
	pContext->Barrier(*pReadback, ResourceState::CopyDest, ResourceState::CopyDest); // Declares the state, no barrier.
	pContext->CopyBuffer(*pReadback, *pBuffer);

	// Nothing reads or changes the global state while recording.
	CHECK(pBuffer->GetCurrentState() == ResourceState::Common);
	pContext->Finish(true);
	// Submitting writes the declared state back.
	CHECK(pBuffer->GetCurrentState() == ResourceState::CopySource);

	const uint32* pData = (const uint32*)pReadback->Map();
	REQUIRE(pData);
	bool allMatch = true;
	for (uint32 i = 0; i < 16; ++i)
		allMatch &= pData[i] == 0xABCD;
	pReadback->Unmap();
	CHECK(allMatch);
	CHECK(errors.GetCount() == 0);

	// An automatic context continues from the written back state.
	auto pAutomatic = pDevice->BeginCommandContext("Automatic After Explicit");
	pAutomatic->Transition(*pBuffer, ResourceState::Common);
	pAutomatic->Finish(true);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Explicit state tracking across queues", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<ComputePipeline> pPipeline = CreateWriteIndicesPipeline(*pDevice);
	REQUIRE(pPipeline);
	const uint32 count = 4096;
	Ref<Buffer> pOutput = pDevice->CreateBuffer(BufferDesc::StructuredBuffer("Queue Test Explicit Async", count, sizeof(uint32), true));
	REQUIRE(pOutput);

	// What a render graph does: a compute pass, then a graphics pass that waits for it.
	auto pCompute = pDevice->BeginCommandContext("Explicit Compute", QueueType::Compute, StateTracking::Explicit);
	pCompute->Barrier(*pOutput, ResourceState::Common, ResourceState::UnorderedAccess);
	RecordWriteIndices(*pCompute, *pPipeline, *pOutput, count, 2);
	pCompute->Barrier(*pOutput, ResourceState::UnorderedAccess, ResourceState::Common);
	const uint64 computed = pCompute->Finish();

	Ref<Buffer> pReadback = pDevice->CreateBuffer(BufferDesc::ReadbackBuffer("Queue Test Explicit Async Readback", pOutput->GetSize()));
	REQUIRE(pReadback);
	auto pGraphics = pDevice->BeginCommandContext("Explicit Graphics", QueueType::Graphics, StateTracking::Explicit);
	pGraphics->AddQueueWait(computed);
	pGraphics->Barrier(*pOutput, ResourceState::Common, ResourceState::CopySource);
	pGraphics->Barrier(*pReadback, ResourceState::CopyDest, ResourceState::CopyDest);
	pGraphics->CopyBuffer(*pReadback, *pOutput);
	pGraphics->Barrier(*pOutput, ResourceState::CopySource, ResourceState::Common);
	pGraphics->Finish(true);

	const uint32* pData = (const uint32*)pReadback->Map();
	REQUIRE(pData);
	bool allMatch = true;
	for (uint32 i = 0; i < count; ++i)
		allMatch &= pData[i] == i * 2;
	pReadback->Unmap();
	CHECK(allMatch);
	CHECK(errors.GetCount() == 0);
}

TEST_CASE("Explicit state tracking reports missing barriers", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);

	Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::RawBuffer("Queue Test Undeclared", 64));
	REQUIRE(pBuffer);
	// Put it in CopyDest for real, so the GPU work below is valid and only our check complains.
	auto pSetup = pDevice->BeginCommandContext("Setup");
	pSetup->Transition(*pBuffer, ResourceState::CopyDest);
	pSetup->Finish(true);

	SECTION("A command uses an undeclared resource")
	{
		Test::ErrorLogCounter errors;
		auto pContext = pDevice->BeginCommandContext("Undeclared", QueueType::Graphics, StateTracking::Explicit);
		pContext->FillBuffer(*pBuffer, 0, 1, 64);
		pContext->FillBuffer(*pBuffer, 0, 2, 64); // Reported once per resource.
		pContext->Finish(true);
		CHECK(errors.GetCount() == 1);
	}

	SECTION("A command needs another state than the last barrier")
	{
		Test::ErrorLogCounter errors;
		auto pContext = pDevice->BeginCommandContext("Wrong State", QueueType::Graphics, StateTracking::Explicit);
		pContext->Barrier(*pBuffer, ResourceState::CopyDest, ResourceState::CopyDest);
		// RequireState only checks, so no invalid GPU work is recorded.
		pContext->RequireState(*pBuffer, ResourceState::CopySource);
		pContext->RequireState(*pBuffer, ResourceState::CopyDest); // Fine.
		pContext->Finish(true);
		CHECK(errors.GetCount() == 1);
	}

	SECTION("Transition is refused with explicit tracking, Barrier with automatic tracking")
	{
		Test::ErrorLogCounter errors;
		auto pExplicit = pDevice->BeginCommandContext("Explicit Transition", QueueType::Graphics, StateTracking::Explicit);
		pExplicit->Transition(*pBuffer, ResourceState::CopySource);
		pExplicit->Finish(true);
		auto pAutomatic = pDevice->BeginCommandContext("Automatic Barrier");
		pAutomatic->Barrier(*pBuffer, ResourceState::CopyDest, ResourceState::CopySource);
		pAutomatic->Finish(true);
		CHECK(errors.GetCount() == 2);
		CHECK(pBuffer->GetCurrentState() == ResourceState::CopyDest);
	}

	SECTION("A barrier with states the queue cannot use is skipped")
	{
		Test::ErrorLogCounter errors;
		auto pContext = pDevice->BeginCommandContext("Copy Queue Barrier", QueueType::Copy, StateTracking::Explicit);
		pContext->Barrier(*pBuffer, ResourceState::CopyDest, ResourceState::ShaderResource);
		pContext->Finish(true);
		CHECK(errors.GetCount() == 1);
	}
}

TEST_CASE("Queues refuse commands they cannot run", "[gpu][queues]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	Ref<ComputePipeline> pPipeline = CreateWriteIndicesPipeline(*pDevice);
	REQUIRE(pPipeline);
	Ref<Texture> pTarget = pDevice->CreateTexture(TextureDesc::RenderTarget("Queue Test Target", 4, 4, RS::Format::RGBA8_UNORM));
	REQUIRE(pTarget);

	auto pCopy = pDevice->BeginCommandContext("Copy Queue Misuse", QueueType::Copy);
	pCopy->SetPipeline(*pPipeline);	// No pipelines on the copy queue.
	pCopy->Dispatch(1);				// No dispatches either.
	pCopy->ClearColor(*pTarget);	// Nor clears.
	pCopy->Finish(true);
	CHECK(errors.GetCount() == 3);

	auto pCompute = pDevice->BeginCommandContext("Compute Queue Misuse", QueueType::Compute);
	pCompute->ClearColor(*pTarget);	// Render target clears need the graphics queue.
	pCompute->Draw(3);
	pCompute->Finish(true);
	CHECK(errors.GetCount() == 5);
}

TEST_CASE("Contexts on several threads and queues", "[gpu][queues][threads]")
{
	REQUIRE_TEST_DEVICE(pDevice);
	Test::ErrorLogCounter errors;

	// Each thread creates its own buffers, fills them on its queue and waits on the CPU, while the other threads
	// submit to the same and other queues. This exercises the context pools, fences and allocators across threads.
	constexpr uint32 threadCount = 6;
	constexpr uint32 iterations = 40;
	constexpr uint32 elementCount = 256;
	std::atomic<uint32> mismatches = 0;
	std::atomic<uint32> wrongFenceQueues = 0;

	std::vector<std::thread> threads;
	for (uint32 t = 0; t < threadCount; ++t)
	{
		threads.emplace_back([&, t]()
			{
				const QueueType queue = (QueueType)(t % QueueTypeCount);
				for (uint32 i = 0; i < iterations; ++i)
				{
					const uint32 value = t * 1000 + i;
					Ref<Buffer> pBuffer = pDevice->CreateBuffer(BufferDesc::RawBuffer("Thread Buffer", elementCount * sizeof(uint32)));
					Ref<Buffer> pReadback = pDevice->CreateBuffer(BufferDesc::ReadbackBuffer("Thread Readback", elementCount * sizeof(uint32)));

					auto pContext = pDevice->BeginCommandContext("Thread Fill", queue);
					pContext->FillBuffer(*pBuffer, 0, value, elementCount * sizeof(uint32));
					pContext->CopyBuffer(*pReadback, *pBuffer);
					const uint64 fence = pContext->Finish();
					if (GetFenceQueue(fence) != queue)
						++wrongFenceQueues;
					pDevice->WaitForFence(fence);

					const uint32* pData = (const uint32*)pReadback->Map();
					for (uint32 e = 0; pData && e < elementCount; ++e)
						if (pData[e] != value)
						{
							++mismatches;
							break;
						}
					pReadback->Unmap();
				}
			});
	}
	for (std::thread& thread : threads)
		thread.join();

	CHECK(mismatches == 0);
	CHECK(wrongFenceQueues == 0);
	CHECK(errors.GetCount() == 0);
}
