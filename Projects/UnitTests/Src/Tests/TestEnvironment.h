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

	// The test that was running when the GPU device was lost. Empty if it was not lost.
	const std::string& GetDeviceLostTest();
	// True once, if the test that lost the device did not fail: the next GPU test fails instead of being skipped, so the loss is noticed.
	bool TakeDeviceLostFailure();

	// Counts error and critical log messages written while it is alive.
	class ErrorLogCounter
	{
	public:
		ErrorLogCounter();
		uint32 GetCount() const;
		uint32 GetWarningCount() const;	// Not in GetCount.
	private:
		uint32 m_Start;
		uint32 m_WarningStart;
	};
}

// Skips the test (with a message) when there is no GPU device, for example on a machine without DX12 support, or when
// an earlier test lost it (a GPU crash).
#define REQUIRE_TEST_DEVICE(pDevice) \
	RS::RHI::Device* pDevice = Test::GetTestDevice(); \
	if (!pDevice) { SKIP("No graphics device could be created."); } \
	if (pDevice->IsLost()) \
	{ \
		if (Test::TakeDeviceLostFailure()) { FAIL("The GPU device was lost in the test '" << Test::GetDeviceLostTest() << "'. See the report in the log."); } \
		SKIP("The GPU device was lost in the test '" << Test::GetDeviceLostTest() << "'."); \
	}
