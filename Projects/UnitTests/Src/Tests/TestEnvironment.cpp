#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"
#include "Core/CorePlatform.h"

#include <atomic>

namespace
{
	std::atomic<uint32> s_ErrorLogCount = 0;
	std::atomic<uint32> s_WarningLogCount = 0;
	bool s_DeviceCreationFailed = false;
	std::string s_CurrentTest;
	std::string s_DeviceLostTest;
	bool s_DeviceLostFailureTaken = false;

	class TestRunListener : public Catch::EventListenerBase
	{
	public:
		using Catch::EventListenerBase::EventListenerBase;

		void testRunStarting(Catch::TestRunInfo const&) override
		{
			RS::CorePlatform::UseUtf8Paths();
			if (!IsDebuggerPresent()) // Else the debugger can stop where it fails.
				RS::CorePlatform::DisableErrorDialogs();
			RS::Logger::Init();
			RS::Logger::AddListener([](const std::string&, spdlog::level::level_enum level)
				{
					if (level == spdlog::level::err || level == spdlog::level::critical)
						s_ErrorLogCount++;
					else if (level == spdlog::level::warn)
						s_WarningLogCount++;
				});
			RS::Engine::SetInternalDataFilePath(RS_TEST_ENGINE_ASSETS_PATH);
		}

		void testCaseStarting(Catch::TestCaseInfo const& info) override
		{
			s_CurrentTest = info.name;
		}

		// After every run of a test's sections.
		void testCasePartialEnded(Catch::TestCaseStats const& stats, uint64_t) override
		{
			if (s_DeviceLostTest.empty() && RS::RHI::Device::IsCreated() && RS::RHI::GetDevice()->IsLost())
			{
				s_DeviceLostTest = s_CurrentTest;
				s_DeviceLostFailureTaken = stats.totals.assertions.failed > 0; // The run fails already.
			}
		}

		void testRunEnded(Catch::TestRunStats const&) override
		{
			if (RS::RHI::Device::IsCreated())
				RS::RHI::Device::Destroy();
			LOG_FLUSH();
		}
	};
}
CATCH_REGISTER_LISTENER(TestRunListener)

RS::RHI::Device* Test::GetTestDevice()
{
	if (RS::RHI::Device::IsCreated())
		return RS::RHI::GetDevice();
	if (s_DeviceCreationFailed)
		return nullptr;

	RS::RHI::DeviceDesc desc;
	desc.api = RS::RHI::GraphicsAPI::DX12;
	desc.pNativeWindowHandle = nullptr; // No swap chain.
#ifdef RS_CONFIG_DEBUG
	desc.enableDebugLayer = true; // Debug layer errors are logged, and the tests check the error count.
#endif
	if (!RS::RHI::Device::Create(desc))
	{
		s_DeviceCreationFailed = true;
		return nullptr;
	}
	return RS::RHI::GetDevice();
}

const std::string& Test::GetDeviceLostTest()
{
	return s_DeviceLostTest;
}

bool Test::TakeDeviceLostFailure()
{
	return !std::exchange(s_DeviceLostFailureTaken, true);
}

Test::ErrorLogCounter::ErrorLogCounter()
	: m_Start(s_ErrorLogCount)
	, m_WarningStart(s_WarningLogCount)
{
}

uint32 Test::ErrorLogCounter::GetCount() const
{
	return s_ErrorLogCount - m_Start;
}

uint32 Test::ErrorLogCounter::GetWarningCount() const
{
	return s_WarningLogCount - m_WarningStart;
}
