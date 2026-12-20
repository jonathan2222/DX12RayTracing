#pragma once

#include "Graphics/RHI/RHIResources.h"
#include "Graphics/RHI/RHIShaderBindings.h"

namespace RS::RHI
{
	// ------------------------------------------------------ Shader ------------------------------------------------------
	struct ShaderDesc
	{
		std::string path;					// Path relative to the shader folder, for example "Core/MeshShader.hlsl".
		bool isInternalPath = false;		// true: engine shader folder. false: the application's shader folder.
		// Which stages to compile. Auto compiles every stage it finds an entry point for in the file.
		ShaderTypeFlags typeFlags = ShaderTypeFlag::Auto;
		// Overrides of the default entry points (VertexMain, PixelMain, ComputeMain, GeometryMain, HullMain, DomainMain).
		std::vector<std::pair<ShaderTypeFlag, std::string>> customEntryPoints;
		std::vector<std::string> defines;	// Example: { "USE_BINDLESS", "COUNT 2" }

		// The C++ bindings struct of an .rshader file: &ShaderBindingLayout::Get<MyBindings>(). See RHIShaderBindings.h.
		// .rshader files are compiled for the bindless binding layout (Device::GetBindlessBindingLayout).
		const ShaderBindingLayout* bindings = nullptr;
	};

	// A set of compiled shader stages from one source file. Shaders are hot reloaded when the source changes.
	class Shader : public CountedObject
	{
	public:
		virtual ~Shader() = default;

		const ShaderDesc& GetDesc() const { return m_Desc; }
		// The stages that were successfully compiled.
		virtual ShaderTypeFlags GetCompiledStages() const = 0;
		bool HasStage(ShaderTypeFlag stage) const { return (GetCompiledStages() & stage) != 0; }
		// True for .rshader files. They need the bindless binding layout and take their resources from SetBindings.
		bool UsesBindlessLayout() const;

		// Full path on disk of the shader source.
		static std::string GetDiskPath(const std::string& path, bool isInternalPath);

	protected:
		explicit Shader(const ShaderDesc& desc) : m_Desc(desc) {}
		ShaderDesc m_Desc;
	};

	// -------------------------------------------------- Binding layout --------------------------------------------------
	/*
		A binding layout describes which resources a pipeline reads (Root signature in D3D12, pipeline layout in Vulkan).
		It is an ordered list of parameters. The index of a parameter is used when binding resources on a command context.

		Example:
			BindingLayoutDesc desc;
			desc.parameters.push_back(BindingParameter::PushConstants(0, 4));						// b0, 4 x 32bit values
			desc.parameters.push_back(BindingParameter::ConstantBuffer(1));							// b1
			desc.parameters.push_back(BindingParameter::Table({ DescriptorRange::SRV(0, 2) }));	// t0-t1
			desc.staticSamplers.push_back({ SamplerDesc::Create(Filter::Linear, AddressMode::Clamp), 0 }); // s0
	*/
	enum class DescriptorRangeType : uint32
	{
		ShaderResource,		// t registers
		UnorderedAccess,	// u registers
		ConstantBuffer,		// b registers
		Sampler,			// s registers
	};

	struct DescriptorRange
	{
		DescriptorRangeType type = DescriptorRangeType::ShaderResource;
		uint32 baseRegister = 0;
		uint32 count = 1;
		uint32 registerSpace = 0;

		static DescriptorRange SRV(uint32 baseRegister, uint32 count = 1, uint32 space = 0) { return { DescriptorRangeType::ShaderResource, baseRegister, count, space }; }
		static DescriptorRange UAV(uint32 baseRegister, uint32 count = 1, uint32 space = 0) { return { DescriptorRangeType::UnorderedAccess, baseRegister, count, space }; }
		static DescriptorRange CBV(uint32 baseRegister, uint32 count = 1, uint32 space = 0) { return { DescriptorRangeType::ConstantBuffer, baseRegister, count, space }; }
		static DescriptorRange Samplers(uint32 baseRegister, uint32 count = 1, uint32 space = 0) { return { DescriptorRangeType::Sampler, baseRegister, count, space }; }
	};

	enum class BindingType : uint32
	{
		PushConstants,			// A few 32 bit values stored directly in the layout (root constants / push constants).
		ConstantBuffer,			// A constant buffer bound by GPU address.
		ShaderResourceBuffer,	// A read only buffer bound by GPU address.
		UnorderedAccessBuffer,	// A read/write buffer bound by GPU address.
		DescriptorTable,		// A table of views (textures, buffers or samplers).
	};
	const char* ToString(BindingType type);

	struct BindingParameter
	{
		BindingType type = BindingType::PushConstants;
		ShaderVisibility visibility = ShaderVisibility::All;
		uint32 shaderRegister = 0;			// Not used by descriptor tables.
		uint32 registerSpace = 0;			// Not used by descriptor tables.
		uint32 num32BitValues = 0;			// Only for PushConstants.
		std::vector<DescriptorRange> ranges;	// Only for DescriptorTable. Cannot mix samplers with other range types.

		static BindingParameter PushConstants(uint32 shaderRegister, uint32 num32BitValues, uint32 space = 0, ShaderVisibility visibility = ShaderVisibility::All);
		static BindingParameter ConstantBuffer(uint32 shaderRegister, uint32 space = 0, ShaderVisibility visibility = ShaderVisibility::All);
		static BindingParameter BufferSRV(uint32 shaderRegister, uint32 space = 0, ShaderVisibility visibility = ShaderVisibility::All);
		static BindingParameter BufferUAV(uint32 shaderRegister, uint32 space = 0, ShaderVisibility visibility = ShaderVisibility::All);
		static BindingParameter Table(const std::vector<DescriptorRange>& ranges, ShaderVisibility visibility = ShaderVisibility::All);
	};

	struct StaticSampler
	{
		SamplerDesc sampler;
		uint32 shaderRegister = 0;
		uint32 registerSpace = 0;
		ShaderVisibility visibility = ShaderVisibility::All;
	};

	struct BindingLayoutDesc
	{
		static constexpr uint32 MaxParameters = 16;

		std::string name = "Unnamed Binding Layout";
		std::vector<BindingParameter> parameters;
		std::vector<StaticSampler> staticSamplers;
		bool allowInputLayout = true; // Must be true when the pipeline uses vertex buffers with an input layout.
		bool bindless = false;			// Shaders may read views through ResourceDescriptorHeap. Set by the device for its bindless layout.
	};

	class BindingLayout : public CountedObject
	{
	public:
		virtual ~BindingLayout() = default;
		const BindingLayoutDesc& GetDesc() const { return m_Desc; }

	protected:
		explicit BindingLayout(const BindingLayoutDesc& desc) : m_Desc(desc) {}
		BindingLayoutDesc m_Desc;
	};

	// ----------------------------------------------------- Pipelines -----------------------------------------------------
	struct GraphicsPipelineDesc
	{
		static constexpr uint32 MaxRenderTargets = 8;

		std::string name = "Unnamed Graphics Pipeline";

		// All stages compiled in 'shader' are used. A per stage shader overrides the stage from 'shader'.
		Ref<Shader> shader;
		Ref<Shader> vertexShader;
		Ref<Shader> pixelShader;
		Ref<Shader> geometryShader;
		Ref<Shader> hullShader;
		Ref<Shader> domainShader;

		// Null = the device's bindless layout, when the shaders are .rshader files.
		Ref<BindingLayout> bindingLayout;

		BlendState blendState;
		RasterizerState rasterizerState;
		DepthStencilState depthStencilState;
		uint32 sampleMask = 0xFFFFFFFF;
		PrimitiveTopologyType primitiveTopologyType = PrimitiveTopologyType::Triangle;
		std::vector<InputElementDesc> inputLayout;
		std::vector<Format> renderTargetFormats;
		Format depthStencilFormat = Format::UNKNOWN;
		uint32 sampleCount = 1;
		uint32 sampleQuality = 0;
		IndexBufferStripCutValue stripCutValue = IndexBufferStripCutValue::Disabled;
	};

	class GraphicsPipeline : public CountedObject
	{
	public:
		virtual ~GraphicsPipeline() = default;
		const GraphicsPipelineDesc& GetDesc() const { return m_Desc; }

	protected:
		explicit GraphicsPipeline(const GraphicsPipelineDesc& desc) : m_Desc(desc) {}
		GraphicsPipelineDesc m_Desc;
	};

	struct ComputePipelineDesc
	{
		std::string name = "Unnamed Compute Pipeline";
		Ref<Shader> shader;					// Must contain a compute stage.
		Ref<BindingLayout> bindingLayout;	// Null = the device's bindless layout, when the shader is an .rshader file.
	};

	class ComputePipeline : public CountedObject
	{
	public:
		virtual ~ComputePipeline() = default;
		const ComputePipelineDesc& GetDesc() const { return m_Desc; }

	protected:
		explicit ComputePipeline(const ComputePipelineDesc& desc) : m_Desc(desc) {}
		ComputePipelineDesc m_Desc;
	};
}
