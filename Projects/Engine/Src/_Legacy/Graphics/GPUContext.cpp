#include "PreCompiled.h"
#include "GPUContext.h"

#include "Utils/Misc/StringUtils.h"
#include "Graphics/RenderCore.h"

#include "DX12/Final/DXCommandContext.h"

namespace GPUGraphicsContext_Internal
{
	static RS::DX12::DXGraphicsContext* GetDXContext(void* pContext)
	{
		return reinterpret_cast<RS::DX12::DXGraphicsContext*>(pContext);
	}
}

#define pDXContext GPUGraphicsContext_Internal::GetDXContext(m_pInternalContext)

RS::GPUGraphicsContext::GPUGraphicsContext(void* pInternalContext)
	: m_pInternalContext(pInternalContext)
{
}

RS::GPUGraphicsContext RS::GPUGraphicsContext::Begin(const std::string& id)
{
	const std::wstring wID(Utils::ToWString(id));
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DX12::DXGraphicsContext* pContext = &DX12::DXGraphicsContext::Begin(wID);
		return GPUGraphicsContext((void*)pContext);
	}
	RS_ASSERT_ALWAYS("Invalid graphics API!");
	return GPUGraphicsContext(nullptr);
}

void RS::GPUGraphicsContext::SetShader(const Shader& shader)
{
	RS_UNUSED(&shader);
}

void RS::GPUGraphicsContext::Draw(uint32 vertexCount, uint32 vertexStartOffset)
{
	RS_ASSERT(m_pInternalContext, "Invalid Context!");
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DX12::DXGraphicsContext* dx12GraphicsContext = static_cast<DX12::DXGraphicsContext*>(m_pInternalContext);
		dx12GraphicsContext->Draw(vertexCount, vertexStartOffset);
	}
	RS_ASSERT_ALWAYS("Invalid graphics API!");
}

void RS::GPUGraphicsContext::DrawIndexed(uint32 indexCount, uint32 startIndexLocation, int32 baseVertexLocation)
{
	RS_ASSERT(m_pInternalContext, "Invalid Context!");
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DX12::DXGraphicsContext* dx12GraphicsContext = static_cast<DX12::DXGraphicsContext*>(m_pInternalContext);
		dx12GraphicsContext->DrawIndexed(indexCount, startIndexLocation, baseVertexLocation);
	}
	RS_ASSERT_ALWAYS("Invalid graphics API!");
}

void RS::GPUGraphicsContext::DrawInstanced(uint32 vertexCountPerInstance, uint32 instanceCount, uint32 startVertexLocation, uint32 startInstanceLocation)
{
	RS_ASSERT(m_pInternalContext, "Invalid Context!");
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DX12::DXGraphicsContext* dx12GraphicsContext = static_cast<DX12::DXGraphicsContext*>(m_pInternalContext);
		dx12GraphicsContext->DrawInstanced(vertexCountPerInstance, instanceCount, startVertexLocation, startInstanceLocation);
	}
	RS_ASSERT_ALWAYS("Invalid graphics API!");
}

void RS::GPUGraphicsContext::DrawIndexedInstanced(uint32 indexCountPerInstance, uint32 instanceCount, uint32 startIndexLocation, int32 baseVertexLocation, uint32 startInstanceLocation)
{
	RS_ASSERT(m_pInternalContext, "Invalid Context!");
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		DX12::DXGraphicsContext* dx12GraphicsContext = static_cast<DX12::DXGraphicsContext*>(m_pInternalContext);
		dx12GraphicsContext->DrawIndexedInstanced(indexCountPerInstance, instanceCount, startIndexLocation, startInstanceLocation, startInstanceLocation);
	}
	RS_ASSERT_ALWAYS("Invalid graphics API!");
}

void RS::GPUGraphicsContext::Finish()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
	{
		pDXContext->Finish();
	}
}

#undef pDXContext

