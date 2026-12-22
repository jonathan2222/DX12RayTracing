#include "PreCompiled.h"
#include "Project/GameApp.h"

#include "RSEngine.h"
#include "Core/Console.h"
#include "Core/CorePlatform.h"
#include "GUI/LogNotifier.h"
#include "Profiler/Profiler.h"
#include "Project/GamePlayer.h"
#include "Project/Project.h"
#include "Render/ImGuiRenderer.h"
#include "Render/Renderer.h"
#include "Scene/Camera.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRenderer.h"

namespace
{
	using namespace RS;

	class GameApp
	{
	public:
		void Init(GameModule* pModule);
		void Release();
		void FixedTick() { m_Player.FixedUpdate(EngineLoop::Get()->GetFixedDeltaTime()); }
		void Tick(const FrameStats& frameStats);
		bool HasError() const { return !m_Player.GetError().empty(); }

	private:
		static constexpr Format ColorFormat = Format::RGBA8_UNORM;
		static constexpr Format DepthFormat = Format::D32_FLOAT;

		void DrawLevel();
		void DrawUI();
		void DrawErrorScreen();

		GamePlayer				m_Player;
		SceneRenderer			m_SceneRenderer;
		RHI::Ref<RHI::Texture>	m_pColorTarget;
		RHI::Ref<RHI::Texture>	m_pDepthTarget;
		bool					m_HasCamera = true;
	};

	void GameApp::Init(GameModule* pModule)
	{
		m_SceneRenderer.Init(ColorFormat, DepthFormat);
		SceneManager::Get()->Init(pModule);

		std::string level = Project::GetActive() ? Project::GetActive()->startLevel : "";
		if (LaunchArguments::Contains(LaunchParams::level))
		{
			const std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::level);
			level = args.empty() ? "" : args[0];
		}
		m_Player.Start(level);
	}

	void GameApp::Release()
	{
		SceneManager::Get()->Release();
		m_SceneRenderer.Release();
		m_pColorTarget.reset();
		m_pDepthTarget.reset();
	}

	void GameApp::Tick(const FrameStats& frameStats)
	{
		RS_PROFILE_SCOPE_G("Game", "Tick", 0);
		m_Player.Update(frameStats.frame.currentDT, EngineLoop::Get()->GetFixedTickFraction());
		if (SceneManager::Get()->TakeQuitRequest())
			Display::Get()->Close();

		// The game may have locked the mouse before it failed.
		if (HasError() && Input::Get()->IsMouseLocked())
			Input::Get()->UnlockMouse();

		DrawLevel();
		ImGuiRenderer::Get()->Draw([this]() { DrawUI(); });
	}

	void GameApp::DrawLevel()
	{
		const uint32 width = Display::Get()->GetWidth();
		const uint32 height = Display::Get()->GetHeight();
		if (width == 0 || height == 0)
			return; // Minimized.

		if (!m_pColorTarget || m_pColorTarget->GetWidth() != width || m_pColorTarget->GetHeight() != height)
		{
			m_pColorTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Game Color", width, height, ColorFormat));
			m_pDepthTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::DepthStencil("Game Depth", width, height, DepthFormat, 0.f));
			if (!m_pColorTarget || !m_pDepthTarget)
				RS_LOG_ERROR("Failed to create the game's render targets ({}x{}).", width, height);
		}
		if (!m_pColorTarget)
			return;

		SceneTarget target;
		target.name = "Game";
		target.pColor = m_pColorTarget;
		target.pDepth = m_pDepthTarget;
		target.ui = UIView{ glm::vec2((float)width, (float)height) };
		const Level* pLevel = SceneManager::Get()->GetActiveLevel();
		if (pLevel)
			target.view = MakeCameraView(*pLevel, FindActiveCamera(*pLevel), (float)width / (float)height);
		if (m_HasCamera && pLevel && !target.view)
			RS_LOG_WARNING("The level '{}' has no active camera, so nothing is drawn.", pLevel->GetName());
		m_HasCamera = !pLevel || target.view.has_value();

		m_SceneRenderer.Render(Renderer::Get()->GetGraph(), pLevel, { target });
		Renderer::Get()->Present(m_pColorTarget);
	}

	void GameApp::DrawUI()
	{
		if (HasError())
			DrawErrorScreen();
		else if (!m_HasCamera)
		{
			const char* pText = "The level has no active camera.";
			const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
			const ImVec2 size = ImGui::CalcTextSize(pText);
			ImGui::GetBackgroundDrawList()->AddText(ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f), IM_COL32(200, 200, 200, 200), pText);
		}

		Console::Get()->Render();
#ifndef RS_CONFIG_PRODUCTION
		ImGui::RenderNotifications();
#endif
	}

	void GameApp::DrawErrorScreen()
	{
		const ImGuiViewport* pViewport = ImGui::GetMainViewport();
		ImGui::GetBackgroundDrawList()->AddRectFilled(pViewport->Pos, ImVec2(pViewport->Pos.x + pViewport->Size.x, pViewport->Pos.y + pViewport->Size.y),
			IM_COL32(0, 0, 0, 180));

		const float width = std::min(pViewport->Size.x * 0.9f, ImGui::GetFontSize() * 50.f);
		ImGui::SetNextWindowPos(pViewport->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(width, 0.f));
		const std::string title = (Project::GetActive() ? Project::GetActive()->name : std::string("Game")) + "###GameError";
		if (ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings))
		{
			ImGui::PushTextWrapPos(0.f);
			ImGui::TextUnformatted(m_Player.GetError().c_str());
			ImGui::PopTextWrapPos();
			ImGui::Spacing();
			ImGui::Separator();
			ImGui::Spacing();
			if (ImGui::Button(SceneManager::Get()->IsPlaying() ? "Start Over" : "Try Again"))
				m_Player.StartOver();
			ImGui::SameLine();
			if (ImGui::Button("Quit"))
				Display::Get()->Close();
		}
		ImGui::End();
	}
}

int RS::RunGame(int argc, char* argv[], const GameAppDesc& desc)
{
	CorePlatform::UseUtf8Paths();
	const std::string engineRoot = desc.engineRoot + "/";
	Engine::SetInternalDataFilePath(engineRoot + "Assets/");
	Engine::SetDataFilePath(engineRoot + "Assets/");
	Engine::SetDebugFilePath(engineRoot + "Debug/");
	Engine::SetTempFilePath(engineRoot + "Debug/Tmp/");

	Logger::Init();
	LaunchArguments::Init(argc, argv);

	// Before the config is read: it is in the project's folder.
	if (!Project::OpenAtStartup(desc.project, desc.pModule))
	{
		LaunchArguments::Release();
		return 1;
	}
	Config::Get()->Init("Config/Player.cfg");

	DisplayDescription displayDesc;
	displayDesc.Title = Project::GetActive() ? Project::GetActive()->name : "Game";
	displayDesc.LoadFromConfig();
	Display::Get()->Init(displayDesc);
	Input::Get()->Init();

#ifndef RS_CONFIG_PRODUCTION
	Logger::AddListener([](const std::string& msg, spdlog::level::level_enum level)
		{
			if (level == spdlog::level::level_enum::err)
				ImGui::InsertNotification({ ImGuiToastType_Error, msg.c_str() });
			if (level == spdlog::level::level_enum::critical)
				ImGui::InsertNotification({ ImGuiToastType_Critical, msg.c_str() });
		});
#endif

	std::shared_ptr<EngineLoop> pEngineLoop = EngineLoop::Get();
	pEngineLoop->Init(); // Creates the graphics device.
	ImGuiRenderer::Get()->Init();
	ImGui::GetIO().IniFilename = nullptr; // No file with window positions in the working directory.

	bool hasError = false;
	{
		GameApp app;
		app.Init(desc.pModule);
		pEngineLoop->additionalFixedTickFunction = [&]() { app.FixedTick(); };
		pEngineLoop->additionalTickFunction = [&](const FrameStats& frameStats) { app.Tick(frameStats); };
		Display::Get()->AddOnSizeChangeCallback("EngineLoop SizeChangeCallback", pEngineLoop.get());
		pEngineLoop->Run();
		Display::Get()->RemoveOnSizeChangeCallback("EngineLoop SizeChangeCallback");
		pEngineLoop->additionalFixedTickFunction = nullptr;
		pEngineLoop->additionalTickFunction = nullptr;
		hasError = app.HasError();
		app.Release();
	}
	ImGuiRenderer::Get()->Release();
	pEngineLoop->Release();

	Display::Get()->GetDescription().SaveToConfig();
	Display::Get()->Release();
	Config::Get()->Destroy();
	LaunchArguments::Release();
	return hasError ? 1 : 0;
}
