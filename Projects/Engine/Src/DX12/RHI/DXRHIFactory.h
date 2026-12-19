#pragma once

#include "Graphics/RHI/RHIDevice.h"

// The only entry point into the DX12 backend from API agnostic code. Used by RHI::Device::Create.
namespace RS::DX12
{
	std::unique_ptr<RHI::Device> CreateRHIDevice(const RHI::DeviceDesc& desc);
}
