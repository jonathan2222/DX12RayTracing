#pragma once

#include "RSEngine.h"
#include "Graphics/RHI/RHI.h"

/*
	Shared setup for the unit tests.
	- The logger is started before the first test (see TestEnvironment.cpp).
	- GPU tests call GetTestDevice(). The device is created the first time and destroyed after the last test,
	  because the DX12 backend can only be created once per process.
	- ErrorLogCounter counts error and critical log messages, so tests can check that the debug layer was quiet.
*/
namespace Test
{
	// Returns the shared device without a window (no swap chain). Returns nullptr if no device could be created.
	RS::RHI::Device* GetTestDevice();

	// Counts error and critical log messages written while it is alive.
	class ErrorLogCounter
	{
	public:
		ErrorLogCounter();
		uint32 GetCount() const;
	private:
		uint32 m_Start;
	};
}

// Skips the test (with a message) when there is no GPU device, for example on a machine without DX12 support.
#define REQUIRE_TEST_DEVICE(pDevice) \
	RS::RHI::Device* pDevice = Test::GetTestDevice(); \
	if (!pDevice) { SKIP("No graphics device could be created."); }
