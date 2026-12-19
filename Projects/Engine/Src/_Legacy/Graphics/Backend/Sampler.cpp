#include "PreCompiled.h"
#include "Sampler.h"

#include "Graphics/RenderCore.h"

#include "DX12/Final/DXSamplerDesc.h"

void RS::Sampler::SetAddressMode(AddressMode addressMode)
{
	addressModeU = addressMode;
	addressModeV = addressMode;
	addressModeW = addressMode;
}

void RS::Sampler::SetFilter(Filter filter)
{
	minFilter = filter;
	magFilter = filter;
	mipFilter = filter;
}

void RS::Sampler::Create()
{
	if (RenderCore::GraphicsAPI == RenderCore::GraphicsAPIType::DX12)
		DX12::DXSamplerDesc::CreateDescriptor(*this);
}
