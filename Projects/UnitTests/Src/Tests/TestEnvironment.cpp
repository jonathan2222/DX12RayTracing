#include "TestEnvironment.h"
#include "Catch2/catch_amalgamated.hpp"

#include <atomic>

namespace
{
	std::atomic<uint32> s_ErrorLogCount = 0;
	bool s_DeviceCreationFailed = false;

	class TestRunListener : public Catch::EventListenerBase
	{
	public:
		using Catch::EventListenerBase::EventListenerBase;

		void testRunStarting(Catch::TestRunInfo const&) override
		{
			RS::Logger::Init();
			RS::Logger::AddListener([](const std::string&, spdlog::level::level_enum level)
				{
					if (level == spdlog::level::err || level == spdlog::level::critical)
						s_ErrorLogCount++;
				});
			RS::Engine::SetInternalDataFilePath(RS_TEST_ENGINE_ASSETS_PATH);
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

Test::ErrorLogCounter::ErrorLogCounter()
	: m_Start(s_ErrorLogCount)
{
}

uint32 Test::ErrorLogCounter::GetCount() const
{
	return s_ErrorLogCount - m_Start;
}
