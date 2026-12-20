#pragma once

#include "Graphics/RHI/RHIResources.h"

#include <glm/glm.hpp>
#include <string_view>
#include <typeinfo>

/*
	Shader bindings: the resources and values a shader reads, declared once as a C++ struct.

	The engine generates the HLSL declarations for the struct, so a shader never names registers, spaces or root
	parameters. Shaders that use bindings are .rshader files (HLSL with a 'bindings' block, see ShaderPreprocessor).

	C++:
		enum { GFX_BLUR_RADIUS = 4 };

		struct BlurBindings : public RS::RHI::ShaderBindings
		{
			RSE_BUFFER_BINDING(weights);				// StructuredBuffer, ByteAddressBuffer or Buffer<T>
			RSE_TEXTURE_BINDING(source);				// Texture2D, Texture2DArray, TextureCube...
			RSE_TEXTURE_RW_BINDING(destination);		// RWTexture2D...
			RSE_SCALAR_CONSTANT_BINDING(GFX_BLUR_RADIUS);	// static const in the shader, fixed at compile time
			RSE_SCALAR_BINDING(float, strength);		// a value in the constant buffer
		};

		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Blur.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<BlurBindings>();
		...
		BlurBindings bindings;
		bindings.weights = pWeightBuffer;			// A Buffer (its default view) or a BufferView.
		bindings.source = pSourceTexture;			// A Texture (its default view) or a TextureView.
		bindings.destination = pTargetTexture;		// A Texture (its default read/write view) or a writable TextureView.
		bindings.strength = 0.5f;
		context->SetPipeline(*pPipeline);
		context->SetBindings(bindings);				// Transitions the resources and uploads the values.
		context->Dispatch2D(width, height);

	Blur.rshader:
		bindings BlurBindings
		{
			StructuredBuffer<float> weights;
			Texture2D<float4> source;
			RWTexture2D<float4> destination;
		}

		[numthreads(8, 8, 1)]
		void ComputeMain(uint3 id : SV_DispatchThreadID)
		{
			float4 sum = 0;
			for (int i = -GFX_BLUR_RADIUS; i <= GFX_BLUR_RADIUS; ++i)
				sum += source.SampleLevel(LinearClampSampler, ..., 0) * weights[i + GFX_BLUR_RADIUS];
			destination[id.xy] = sum * strength;
		}

	Rules:
	- Binding members must be declared with the RSE_* macros. Other members are allowed but not sent to the shader.
	- Supported scalar types: float, int32, uint32, bool, glm::vec2/3/4, glm::ivec2/3/4, glm::uvec2/3/4, glm::mat4.
	  Matrices are transposed on upload, so mul(m, v) in HLSL equals m * v in C++.
	- Constants are integers, floats, bools or enum values. They are fixed when the shader compiles.
	- The struct keeps raw pointers to views. Keep the resources alive until the commands are submitted.
*/

namespace RS::RHI
{
	enum class ShaderBindingKind : uint32
	{
		Buffer,			// Read only buffer view.
		RWBuffer,		// Read/write buffer view.
		Texture,		// Read only texture view.
		RWTexture,		// Read/write texture view.
		AccelerationStructure,	// Ray tracing acceleration structure (RaytracingAccelerationStructure). Optional.
		Scalar,			// Value in the generated constant buffer.
		Constant,		// Compile time constant (static const).
	};
	const char* ToString(ShaderBindingKind kind);
	inline bool IsResource(ShaderBindingKind kind) { return kind <= ShaderBindingKind::AccelerationStructure; }
	inline bool IsWritable(ShaderBindingKind kind) { return kind == ShaderBindingKind::RWBuffer || kind == ShaderBindingKind::RWTexture; }
	inline bool IsTexture(ShaderBindingKind kind) { return kind == ShaderBindingKind::Texture || kind == ShaderBindingKind::RWTexture; }

	enum class ShaderScalarType : uint32
	{
		Float, Float2, Float3, Float4,
		Int, Int2, Int3, Int4,
		UInt, UInt2, UInt3, UInt4,
		Bool,
		Float4x4,
	};
	const char* ToHLSL(ShaderScalarType type);
	uint32 GetSize(ShaderScalarType type);	// Bytes in the constant buffer.

	template<typename T> struct ShaderScalarTraits { static constexpr bool Supported = false; };
#define RS_RHI_SHADER_SCALAR(cppType, scalarType) \
	template<> struct ShaderScalarTraits<cppType> { static constexpr bool Supported = true; static constexpr ShaderScalarType Type = ShaderScalarType::scalarType; }
	RS_RHI_SHADER_SCALAR(float, Float);
	RS_RHI_SHADER_SCALAR(glm::vec2, Float2);
	RS_RHI_SHADER_SCALAR(glm::vec3, Float3);
	RS_RHI_SHADER_SCALAR(glm::vec4, Float4);
	RS_RHI_SHADER_SCALAR(int32, Int);
	RS_RHI_SHADER_SCALAR(glm::ivec2, Int2);
	RS_RHI_SHADER_SCALAR(glm::ivec3, Int3);
	RS_RHI_SHADER_SCALAR(glm::ivec4, Int4);
	RS_RHI_SHADER_SCALAR(uint32, UInt);
	RS_RHI_SHADER_SCALAR(glm::uvec2, UInt2);
	RS_RHI_SHADER_SCALAR(glm::uvec3, UInt3);
	RS_RHI_SHADER_SCALAR(glm::uvec4, UInt4);
	RS_RHI_SHADER_SCALAR(bool, Bool);
	RS_RHI_SHADER_SCALAR(glm::mat4, Float4x4);
#undef RS_RHI_SHADER_SCALAR

	// One member of a bindings struct.
	struct ShaderBindingEntry
	{
		std::string name;
		ShaderBindingKind kind = ShaderBindingKind::Buffer;
		ShaderScalarType scalarType = ShaderScalarType::UInt;	// Scalar only. Resources are sent as a uint index.
		uint32 memberOffset = 0;		// Byte offset of the member in the C++ struct.
		uint32 cbufferOffset = 0;		// Byte offset in the generated constant buffer. Not used by constants.
		std::string constantType;		// Constant only: HLSL type (uint, int, float or bool).
		std::string constantValue;		// Constant only: HLSL literal.
	};

	// The layout of a bindings struct: its members and the generated constant buffer. Get one with Get<T>().
	class ShaderBindingLayout
	{
	public:
		// Name of the generated HLSL constant buffer, bound at register b0, space0.
		static constexpr const char* ConstantBufferName = "RS_Bindings";

		// The layout of a struct derived from ShaderBindings. Built the first time it is asked for, then cached.
		template<typename T>
		static const ShaderBindingLayout& Get();

		const std::string& GetName() const { return m_Name; }	// The struct name, without namespaces.
		const std::vector<ShaderBindingEntry>& GetEntries() const { return m_Entries; }
		const ShaderBindingEntry* Find(std::string_view name) const;
		uint32 GetStructSize() const { return m_StructSize; }
		uint32 GetConstantBufferSize() const { return m_ConstantBufferSize; } // Multiple of 16, at least 16.

		// Writes the constant buffer for an instance of the struct. 'pDest' must hold GetConstantBufferSize() bytes.
		// Resources that are not set get 'missingIndex'. Returns the number of resources that were not set.
		uint32 Pack(const void* pBindings, void* pDest, uint32 missingIndex) const;

		// HLSL for the constants and the constant buffer (see ShaderPreprocessor).
		std::string GenerateHLSLDeclarations() const;

		// For tests and the recorder. Computes the constant buffer offsets of the entries (HLSL packing rules).
		ShaderBindingLayout(std::string name, uint32 structSize, std::vector<ShaderBindingEntry> entries);

	private:
		std::string m_Name;
		uint32 m_StructSize = 0;
		uint32 m_ConstantBufferSize = 16;
		std::vector<ShaderBindingEntry> m_Entries;
	};

	// Base class of all bindings structs.
	struct ShaderBindings {};

	namespace Detail
	{
		// Collects the members while Get<T>() constructs a T. Members only record while a recorder is active.
		class ShaderBindingRecorder
		{
		public:
			ShaderBindingRecorder(std::string name, const void* pObject, uint32 objectSize);
			~ShaderBindingRecorder();
			ShaderBindingLayout Build();

			static void Record(const void* pMember, const char* pName, ShaderBindingKind kind, ShaderScalarType scalarType = ShaderScalarType::UInt);
			static void RecordConstant(const void* pMember, const char* pName, const char* pType, std::string value);
			static bool IsRecording();

		private:
			void Add(const void* pMember, ShaderBindingEntry entry);

			std::string m_Name;
			const uint8* m_pObject;
			uint32 m_ObjectSize;
			std::vector<ShaderBindingEntry> m_Entries;
			ShaderBindingRecorder* m_pPrevious;
		};

		// "struct NS::Foo" -> "Foo"
		std::string CleanTypeName(const char* pRawName);

		template<typename T>
		void RecordConstant(const void* pMember, const char* pName, T value)
		{
			using V = typename std::conditional_t<std::is_enum_v<T>, std::underlying_type<T>, std::type_identity<T>>::type;
			const V v = static_cast<V>(value);
			if constexpr (std::is_same_v<V, bool>)
				ShaderBindingRecorder::RecordConstant(pMember, pName, "bool", v ? "true" : "false");
			else if constexpr (std::is_floating_point_v<V>)
				ShaderBindingRecorder::RecordConstant(pMember, pName, "float", std::to_string((float)v) + "f");
			else if constexpr (std::is_integral_v<V>)
			{
				if (v < 0)
					ShaderBindingRecorder::RecordConstant(pMember, pName, "int", std::to_string((int64)v));
				else
					ShaderBindingRecorder::RecordConstant(pMember, pName, "uint", std::to_string((uint64)v) + "u");
			}
			else
				static_assert(sizeof(T) == 0, "RSE_SCALAR_CONSTANT_BINDING: the constant must be an integer, float, bool or enum value.");
		}
	}

	// ------------------------------------------------- Binding members -------------------------------------------------
	template<bool Writable>
	class BufferBindingT
	{
	public:
		explicit BufferBindingT(const char* pName) { if (Detail::ShaderBindingRecorder::IsRecording()) Detail::ShaderBindingRecorder::Record(this, pName, Writable ? ShaderBindingKind::RWBuffer : ShaderBindingKind::Buffer); }
		BufferBindingT(const BufferBindingT&) = default;
		BufferBindingT& operator=(const BufferBindingT&) = default;

		BufferBindingT& operator=(BufferView* pView) { m_pView = pView; return *this; }
		BufferBindingT& operator=(BufferView& view) { m_pView = &view; return *this; }
		BufferBindingT& operator=(const Ref<BufferView>& pView) { m_pView = pView.get(); return *this; }
		// Uses the buffer's default view (GetDefaultView, or GetDefaultRWView for RW bindings).
		BufferBindingT& operator=(Buffer* pBuffer) { m_pView = pBuffer ? (Writable ? pBuffer->GetDefaultRWView() : pBuffer->GetDefaultView()) : nullptr; return *this; }
		BufferBindingT& operator=(Buffer& buffer) { return *this = &buffer; }
		BufferBindingT& operator=(const Ref<Buffer>& pBuffer) { return *this = pBuffer.get(); }
		BufferBindingT& operator=(std::nullptr_t) { m_pView = nullptr; return *this; }

		BufferView* GetView() const { return m_pView; }

	private:
		BufferView* m_pView = nullptr;
	};

	template<bool Writable>
	class TextureBindingT
	{
	public:
		explicit TextureBindingT(const char* pName) { if (Detail::ShaderBindingRecorder::IsRecording()) Detail::ShaderBindingRecorder::Record(this, pName, Writable ? ShaderBindingKind::RWTexture : ShaderBindingKind::Texture); }
		TextureBindingT(const TextureBindingT&) = default;
		TextureBindingT& operator=(const TextureBindingT&) = default;

		TextureBindingT& operator=(TextureView* pView) { m_pView = pView; return *this; }
		TextureBindingT& operator=(TextureView& view) { m_pView = &view; return *this; }
		TextureBindingT& operator=(const Ref<TextureView>& pView) { m_pView = pView.get(); return *this; }
		// Uses the texture's default view (GetDefaultView, or GetDefaultRWView for RW bindings).
		TextureBindingT& operator=(Texture* pTexture) { m_pView = pTexture ? (Writable ? pTexture->GetDefaultRWView() : pTexture->GetDefaultView()) : nullptr; return *this; }
		TextureBindingT& operator=(Texture& texture) { return *this = &texture; }
		TextureBindingT& operator=(const Ref<Texture>& pTexture) { return *this = pTexture.get(); }
		TextureBindingT& operator=(std::nullptr_t) { m_pView = nullptr; return *this; }

		TextureView* GetView() const { return m_pView; }

	private:
		TextureView* m_pView = nullptr;
	};

	// A top level acceleration structure (a buffer with BufferUsage::AccelerationStructure). Unlike other resources it is
	// optional: when it is not set the shader gets an empty structure, so every ray misses.
	class AccelerationStructureBinding
	{
	public:
		explicit AccelerationStructureBinding(const char* pName) { if (Detail::ShaderBindingRecorder::IsRecording()) Detail::ShaderBindingRecorder::Record(this, pName, ShaderBindingKind::AccelerationStructure); }
		AccelerationStructureBinding(const AccelerationStructureBinding&) = default;
		AccelerationStructureBinding& operator=(const AccelerationStructureBinding&) = default;

		AccelerationStructureBinding& operator=(BufferView* pView) { m_pView = pView; return *this; }
		AccelerationStructureBinding& operator=(Buffer* pBuffer) { m_pView = pBuffer ? pBuffer->GetDefaultView() : nullptr; return *this; }
		AccelerationStructureBinding& operator=(Buffer& buffer) { return *this = &buffer; }
		AccelerationStructureBinding& operator=(const Ref<Buffer>& pBuffer) { return *this = pBuffer.get(); }
		AccelerationStructureBinding& operator=(std::nullptr_t) { m_pView = nullptr; return *this; }

		BufferView* GetView() const { return m_pView; }

	private:
		BufferView* m_pView = nullptr;
	};

	using BufferBinding = BufferBindingT<false>;
	using RWBufferBinding = BufferBindingT<true>;
	using TextureBinding = TextureBindingT<false>;
	using RWTextureBinding = TextureBindingT<true>;

	template<typename T>
	class ScalarBinding
	{
		static_assert(ShaderScalarTraits<T>::Supported, "RSE_SCALAR_BINDING: unsupported type. Use float, int32, uint32, bool, glm vectors or glm::mat4.");
	public:
		explicit ScalarBinding(const char* pName) { if (Detail::ShaderBindingRecorder::IsRecording()) Detail::ShaderBindingRecorder::Record(this, pName, ShaderBindingKind::Scalar, ShaderScalarTraits<T>::Type); }
		ScalarBinding(const ScalarBinding&) = default;
		ScalarBinding& operator=(const ScalarBinding&) = default;

		ScalarBinding& operator=(const T& value) { m_Value = value; return *this; }
		operator const T& () const { return m_Value; }
		const T& Get() const { return m_Value; }
		T& Get() { return m_Value; }

	private:
		T m_Value{};
	};

	template<typename T>
	class ConstantBinding
	{
	public:
		ConstantBinding(const char* pName, T value) { if (Detail::ShaderBindingRecorder::IsRecording()) Detail::RecordConstant(this, pName, value); }
	};

	// --------------------------------------------------- Templates ---------------------------------------------------
	template<typename T>
	const ShaderBindingLayout& ShaderBindingLayout::Get()
	{
		static_assert(std::is_base_of_v<ShaderBindings, T>, "Bindings structs must derive from RS::RHI::ShaderBindings.");
		static_assert(std::is_default_constructible_v<T>, "Bindings structs must be default constructible.");
		static const ShaderBindingLayout s_Layout = []()
			{
				alignas(T) uint8 storage[sizeof(T)];
				Detail::ShaderBindingRecorder recorder(Detail::CleanTypeName(typeid(T).name()), storage, (uint32)sizeof(T));
				T* pObject = new (storage) T();
				pObject->~T();
				return recorder.Build();
			}();
		return s_Layout;
	}
}

// ------------------------------------------------------ Macros ------------------------------------------------------
#define RS_RHI_SB_CONCAT_INNER(a, b) a##b
#define RS_RHI_SB_CONCAT(a, b) RS_RHI_SB_CONCAT_INNER(a, b)

// A read only buffer: StructuredBuffer<T>, ByteAddressBuffer or Buffer<T> in the shader.
#define RSE_BUFFER_BINDING(name)			::RS::RHI::BufferBinding name{ #name }
// A read/write buffer: RWStructuredBuffer<T>, RWByteAddressBuffer or RWBuffer<T> in the shader.
#define RSE_BUFFER_RW_BINDING(name)			::RS::RHI::RWBufferBinding name{ #name }
// A read only texture: Texture2D<T>, Texture2DArray<T>, TextureCube<T>... in the shader.
#define RSE_TEXTURE_BINDING(name)			::RS::RHI::TextureBinding name{ #name }
// A read/write texture: RWTexture2D<T> or RWTexture2DArray<T> in the shader.
#define RSE_TEXTURE_RW_BINDING(name)		::RS::RHI::RWTextureBinding name{ #name }
// A ray tracing acceleration structure: RaytracingAccelerationStructure in the shader, for RayQuery. Optional.
#define RSE_ACCELERATION_STRUCTURE_BINDING(name)	::RS::RHI::AccelerationStructureBinding name{ #name }
// A value in the generated constant buffer. Assign it like a normal variable: bindings.name = value;
#define RSE_SCALAR_BINDING(type, name)		::RS::RHI::ScalarBinding<type> name{ #name }
// A compile time constant. 'name' must be a constant visible from the struct (an enum value or constexpr variable).
// The shader gets 'static const <type> name = <value>;'.
#define RSE_SCALAR_CONSTANT_BINDING(name)	[[msvc::no_unique_address]] ::RS::RHI::ConstantBinding<std::remove_cv_t<decltype(name)>> RS_RHI_SB_CONCAT(rseConstant_, name){ #name, name }
