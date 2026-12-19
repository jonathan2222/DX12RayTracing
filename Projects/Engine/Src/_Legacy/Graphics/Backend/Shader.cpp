#include "PreCompiled.h"
#include "Shader.h"

#include "Graphics/RenderCore.h"

#include "DX12/Final/DXShader.h"

namespace Shader_Internal
{
	static RS::DX12::DXShader* GetDXShader(void* pShader)
	{
		return reinterpret_cast<RS::DX12::DXShader*>(pShader);
	}
}
#define pDXShader Shader_Internal::GetDXShader(m_pInternalShader)

std::string RS::Shader::GetDiskPathFromVirtualPath(const std::string& virtualPath, bool isInternal)
{
	std::string finalPath(Engine::GetDataFilePath(isInternal));
	finalPath += RS_SHADER_PATH;
	finalPath += virtualPath;
	return finalPath;
}

RS::Shader::Shader()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		m_pInternalShader = new RS::DX12::DXShader();
}

RS::Shader::~Shader()
{
	if (m_pInternalShader)
	{
		delete m_pInternalShader;
		m_pInternalShader = nullptr;
	}
}

bool RS::Shader::Create(const Description& description)
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXShader->Create(description);
	return false;
}

void RS::Shader::Release()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXShader->Release();
}

void RS::Shader::Invalidate()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		pDXShader->Invalidate();
}

const std::string& RS::Shader::GetPath() const
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXShader->GetPath();
	RS_ASSERT_ALWAYS("Invalid graphics API");
	return "";
}

const std::string& RS::Shader::GetVirtualPath() const
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXShader->GetVirtualPath();
	RS_ASSERT_ALWAYS("Invalid graphics API");
	return "";
}
const RS::Shader::Description& RS::Shader::GetDescription() const
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXShader->GetDescription();
	RS_ASSERT_ALWAYS("Invalid graphics API");
	return Description();
}

RS::ShaderTypeFlags RS::Shader::GetTypes() const
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		return pDXShader->GetTypes();
	RS_ASSERT_ALWAYS("Invalid graphics API");
	return ShaderTypeFlag::NONE;
}

#undef pDXShader