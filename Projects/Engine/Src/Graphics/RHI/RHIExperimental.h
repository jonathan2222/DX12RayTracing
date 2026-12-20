#pragma once

#include "Graphics/RHI/RHICommandContext.h"

/*
	Experimental features: functionality that only some APIs have, or where the RHI has not settled on a portable design.
	Code using these must check that GetExperimental() is not null and that the feature is supported.

		if (auto* pExp = RHI::GetDevice()->GetExperimental(); pExp && pExp->IsSupported(RHI::Experimental::Feature::Predication))
			...
*/
namespace RS::RHI::Experimental
{
	enum class Feature : uint32
	{
		Predication,			// Skip draws/dispatches based on a value in a buffer.
		AliasingBarriers,		// Barriers between resources sharing the same memory.
		ExecuteIndirect,		// Command signatures with several indirect commands per argument.
		Raytracing,				// Hardware ray tracing (DXR). The RHI has acceleration structures (RHIResources.h).
		MeshShaders,			// Only reported, no RHI API yet.
		VariableRateShading,	// Only reported, no RHI API yet.
	};
	const char* ToString(Feature feature);

	enum class PredicationOp : uint32
	{
		EqualZero,		// Skip commands if the value is 0.
		NotEqualZero,	// Skip commands if the value is not 0.
	};

	// What one indirect command contains.
	enum class IndirectArgumentType : uint32
	{
		Draw,
		DrawIndexed,
		Dispatch,
	};

	struct CommandSignatureDesc
	{
		std::string name = "Unnamed Command Signature";
		std::vector<IndirectArgumentType> arguments;
		uint32 byteStride = 0;	// 0 = computed from the arguments.
	};

	class CommandSignature
	{
	public:
		virtual ~CommandSignature() = default;
		const CommandSignatureDesc& GetDesc() const { return m_Desc; }
	protected:
		explicit CommandSignature(const CommandSignatureDesc& desc) : m_Desc(desc) {}
		CommandSignatureDesc m_Desc;
	};

	class ExperimentalDevice
	{
	public:
		virtual ~ExperimentalDevice() = default;
		virtual bool IsSupported(Feature feature) const = 0;
		virtual Ref<CommandSignature> CreateCommandSignature(const CommandSignatureDesc& desc) = 0;
	};

	class ExperimentalCommandContext
	{
	public:
		virtual ~ExperimentalCommandContext() = default;

		// Pass nullptr to disable predication.
		virtual void SetPredication(Buffer* pBuffer, uint64 offset, PredicationOp op) = 0;
		virtual void AliasingBarrier(Resource* pBefore, Resource* pAfter) = 0;
		virtual void ExecuteIndirect(CommandSignature& signature, Buffer& argumentBuffer, uint64 argumentOffset = 0,
			uint32 maxCommands = 1, Buffer* pCountBuffer = nullptr, uint64 countOffset = 0) = 0;
		// API specific command list (for example ID3D12GraphicsCommandList*).
		virtual void* GetNativeCommandList() = 0;
	};
}
