#include "PreCompiled.h"
#include "Graphics/RHI/RHIShaderBindings.h"

#include <glm/gtc/type_ptr.hpp>

namespace RS::RHI
{
	const char* ToString(ShaderBindingKind kind)
	{
		switch (kind)
		{
		case ShaderBindingKind::Buffer:		return "Buffer";
		case ShaderBindingKind::RWBuffer:	return "RWBuffer";
		case ShaderBindingKind::Texture:	return "Texture";
		case ShaderBindingKind::RWTexture:	return "RWTexture";
		case ShaderBindingKind::AccelerationStructure:	return "AccelerationStructure";
		case ShaderBindingKind::Scalar:		return "Scalar";
		case ShaderBindingKind::Constant:	return "Constant";
		default:							return "Unknown";
		}
	}

	const char* ToHLSL(ShaderScalarType type)
	{
		switch (type)
		{
		case ShaderScalarType::Float:		return "float";
		case ShaderScalarType::Float2:		return "float2";
		case ShaderScalarType::Float3:		return "float3";
		case ShaderScalarType::Float4:		return "float4";
		case ShaderScalarType::Int:			return "int";
		case ShaderScalarType::Int2:		return "int2";
		case ShaderScalarType::Int3:		return "int3";
		case ShaderScalarType::Int4:		return "int4";
		case ShaderScalarType::UInt:		return "uint";
		case ShaderScalarType::UInt2:		return "uint2";
		case ShaderScalarType::UInt3:		return "uint3";
		case ShaderScalarType::UInt4:		return "uint4";
		case ShaderScalarType::Bool:		return "bool";
		case ShaderScalarType::Float4x4:	return "float4x4";
		default:							return "uint";
		}
	}

	uint32 GetSize(ShaderScalarType type)
	{
		switch (type)
		{
		case ShaderScalarType::Float2: case ShaderScalarType::Int2: case ShaderScalarType::UInt2:	return 8;
		case ShaderScalarType::Float3: case ShaderScalarType::Int3: case ShaderScalarType::UInt3:	return 12;
		case ShaderScalarType::Float4: case ShaderScalarType::Int4: case ShaderScalarType::UInt4:	return 16;
		case ShaderScalarType::Float4x4:															return 64;
		default:																					return 4; // Scalars and bool.
		}
	}

	// ================================================ ShaderBindingLayout ================================================
	ShaderBindingLayout::ShaderBindingLayout(std::string name, uint32 structSize, std::vector<ShaderBindingEntry> entries)
		: m_Name(std::move(name))
		, m_StructSize(structSize)
		, m_Entries(std::move(entries))
	{
		// HLSL constant buffer packing: members are packed in order into 16 byte rows. A member may not cross a row,
		// and matrices start on a new row.
		uint32 offset = 0;
		for (ShaderBindingEntry& entry : m_Entries)
		{
			if (entry.kind == ShaderBindingKind::Constant)
				continue;
			const uint32 size = IsResource(entry.kind) ? 4 : GetSize(entry.scalarType);
			const bool isMatrix = !IsResource(entry.kind) && entry.scalarType == ShaderScalarType::Float4x4;
			if (isMatrix || (offset % 16) + size > 16)
				offset = (offset + 15) & ~15u;
			entry.cbufferOffset = offset;
			offset += size;
		}
		m_ConstantBufferSize = std::max(16u, (offset + 15) & ~15u);
	}

	const ShaderBindingEntry* ShaderBindingLayout::Find(std::string_view name) const
	{
		for (const ShaderBindingEntry& entry : m_Entries)
			if (entry.name == name)
				return &entry;
		return nullptr;
	}

	uint32 ShaderBindingLayout::Pack(const void* pBindings, void* pDest, uint32 missingIndex) const
	{
		const uint8* pSrc = (const uint8*)pBindings;
		uint8* pDst = (uint8*)pDest;
		memset(pDst, 0, m_ConstantBufferSize);

		uint32 missingCount = 0;
		for (const ShaderBindingEntry& entry : m_Entries)
		{
			const uint8* pMember = pSrc + entry.memberOffset;
			uint8* pOut = pDst + entry.cbufferOffset;
			switch (entry.kind)
			{
			case ShaderBindingKind::Buffer:
			case ShaderBindingKind::RWBuffer:
			case ShaderBindingKind::AccelerationStructure:
			{
				// BufferBindingT and AccelerationStructureBinding have the same layout: one BufferView pointer.
				static_assert(sizeof(BufferBinding) == sizeof(AccelerationStructureBinding));
				// BufferBindingT<true> and <false> have the same layout.
				const BufferView* pView = ((const BufferBinding*)pMember)->GetView();
				const uint32 index = pView ? pView->GetBindlessIndex() : missingIndex;
				missingCount += pView ? 0 : 1;
				memcpy(pOut, &index, sizeof(index));
				break;
			}
			case ShaderBindingKind::Texture:
			case ShaderBindingKind::RWTexture:
			{
				const TextureView* pView = ((const TextureBinding*)pMember)->GetView();
				const uint32 index = pView ? pView->GetBindlessIndex() : missingIndex;
				missingCount += pView ? 0 : 1;
				memcpy(pOut, &index, sizeof(index));
				break;
			}
			case ShaderBindingKind::Scalar:
				switch (entry.scalarType)
				{
				case ShaderScalarType::Bool:
				{
					const uint32 value = *(const bool*)pMember ? 1u : 0u;
					memcpy(pOut, &value, sizeof(value));
					break;
				}
				case ShaderScalarType::Float4x4:
				{
					// Shaders are compiled with row major packing, glm is column major.
					const glm::mat4 transposed = glm::transpose(*(const glm::mat4*)pMember);
					memcpy(pOut, glm::value_ptr(transposed), sizeof(transposed));
					break;
				}
				default:
					memcpy(pOut, pMember, GetSize(entry.scalarType));
					break;
				}
				break;
			default:
				break;
			}
		}
		return missingCount;
	}

	std::string ShaderBindingLayout::GenerateHLSLDeclarations() const
	{
		std::string hlsl;
		hlsl += std::format("// Generated from the C++ bindings struct '{}'.\n", m_Name);
		for (const ShaderBindingEntry& entry : m_Entries)
			if (entry.kind == ShaderBindingKind::Constant)
				hlsl += std::format("static const {} {} = {};\n", entry.constantType, entry.name, entry.constantValue);

		hlsl += std::format("cbuffer {} : register(b0, space0)\n{{\n", ConstantBufferName);
		bool hasMembers = false;
		for (const ShaderBindingEntry& entry : m_Entries)
		{
			if (IsResource(entry.kind))
				hlsl += std::format("    uint RS_Index_{}; // {}\n", entry.name, ToString(entry.kind));
			else if (entry.kind == ShaderBindingKind::Scalar)
				hlsl += std::format("    {} {};\n", ToHLSL(entry.scalarType), entry.name);
			else
				continue;
			hasMembers = true;
		}
		if (!hasMembers)
			hlsl += "    uint RS_Unused;\n";
		hlsl += "};\n";
		return hlsl;
	}

	// ================================================ Recorder ================================================
	namespace Detail
	{
		static thread_local ShaderBindingRecorder* t_pRecorder = nullptr;

		ShaderBindingRecorder::ShaderBindingRecorder(std::string name, const void* pObject, uint32 objectSize)
			: m_Name(std::move(name))
			, m_pObject((const uint8*)pObject)
			, m_ObjectSize(objectSize)
			, m_pPrevious(t_pRecorder)
		{
			t_pRecorder = this;
		}

		ShaderBindingRecorder::~ShaderBindingRecorder()
		{
			if (t_pRecorder == this)
				t_pRecorder = m_pPrevious;
		}

		ShaderBindingLayout ShaderBindingRecorder::Build()
		{
			if (t_pRecorder == this)
				t_pRecorder = m_pPrevious;
			return ShaderBindingLayout(m_Name, m_ObjectSize, std::move(m_Entries));
		}

		bool ShaderBindingRecorder::IsRecording()
		{
			return t_pRecorder != nullptr;
		}

		void ShaderBindingRecorder::Add(const void* pMember, ShaderBindingEntry entry)
		{
			const uint8* pBytes = (const uint8*)pMember;
			if (pBytes < m_pObject || pBytes >= m_pObject + m_ObjectSize)
				return; // A binding of another struct (for example a local variable in a constructor). Not ours.

			for (const ShaderBindingEntry& other : m_Entries)
				RS_ASSERT(other.name != entry.name, "[RHI] Bindings struct '{}' declares '{}' twice.", m_Name, entry.name);

			entry.memberOffset = (uint32)(pBytes - m_pObject);
			m_Entries.push_back(std::move(entry));
		}

		void ShaderBindingRecorder::Record(const void* pMember, const char* pName, ShaderBindingKind kind, ShaderScalarType scalarType)
		{
			if (!t_pRecorder)
				return;
			ShaderBindingEntry entry;
			entry.name = pName;
			entry.kind = kind;
			entry.scalarType = scalarType;
			t_pRecorder->Add(pMember, std::move(entry));
		}

		void ShaderBindingRecorder::RecordConstant(const void* pMember, const char* pName, const char* pType, std::string value)
		{
			if (!t_pRecorder)
				return;
			ShaderBindingEntry entry;
			entry.name = pName;
			entry.kind = ShaderBindingKind::Constant;
			entry.constantType = pType;
			entry.constantValue = std::move(value);
			t_pRecorder->Add(pMember, std::move(entry));
		}

		std::string CleanTypeName(const char* pRawName)
		{
			std::string_view name = pRawName;
			for (std::string_view prefix : { "struct ", "class " })
				if (name.starts_with(prefix))
					name.remove_prefix(prefix.size());
			// Drop namespaces and enclosing classes, but not inside template arguments.
			int32 depth = 0;
			size_t start = 0;
			for (size_t i = 0; i < name.size(); ++i)
			{
				if (name[i] == '<') depth++;
				else if (name[i] == '>') depth--;
				else if (depth == 0 && name[i] == ':' && i + 1 < name.size() && name[i + 1] == ':')
					start = i + 2;
			}
			return std::string(name.substr(start));
		}
	}
}
