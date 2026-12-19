#pragma once

#include "Core/Format.h"
#include "dxgiformat.h"

namespace RS::DX12
{
	Format ToFormat(DXGI_FORMAT format);
	DXGI_FORMAT ToDXFormat(Format format);
}