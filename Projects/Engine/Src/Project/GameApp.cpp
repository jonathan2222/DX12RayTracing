#include "PreCompiled.h"
#include "Project/GameApp.h"

#include "RSEngine.h"
#include "Core/Console.h"
#include "Core/CorePlatform.h"
#include "Core/InputActions.h"
#include "Graphics/RHI/ShaderPack.h"
#include "GUI/LogNotifier.h"
#include "Profiler/Profiler.h"
#include "Project/GamePlayer.h"
#include "Project/PackagedGame.h"
#include "Project/Project.h"
#include "Render/ImGuiRenderer.h"
#include "Render/Renderer.h"
#include "Scene/Camera.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRenderer.h"

#include <filesystem>
#include <fstream>

namespace
{
	using namespace RS;

	// Where everything is that the game reads and writes.
	struct GamePaths
	{
		bool		isPackaged = false;
		std::string	project;
		std::string	engineRoot;		// These end with '/'.
		std::string	userFolder;		// Empty: the project's Debug folder.
		std::string	shaderPack;
	};

	GamePaths FindPaths(const GameAppDesc& desc)
	{
		const std::string folder = CorePlatform::GetExecutableFolder();
		GamePaths paths;
		std::error_code ec;
		paths.isPackaged = std::filesystem::is_regular_file(folder + PackagedGame::ProjectFile, ec);
		if (paths.isPackaged)
		{
			paths.project = folder + PackagedGame::ProjectFile;
			paths.engineRoot = folder + PackagedGame::EngineFolder;
			paths.shaderPack = folder + PackagedGame::ShaderFile;
			// If it cannot be read, opening it says why.
			Project fallback;
			fallback.name = std::filesystem::path(CorePlatform::GetExecutablePath()).stem().string();
			paths.userFolder = PackagedGame::GetUserFolder(Project::Load(paths.project).value_or(fallback));
		}
		else if (desc.engineRoot.empty())
		{
			std::ifstream file(folder + PackagedGame::DevelopmentFile);
			std::getline(file, paths.engineRoot);
			std::getline(file, paths.project);
			paths.engineRoot += "/";
		}
		else
		{
			paths.project = desc.project;
			paths.engineRoot = desc.engineRoot + "/";
		}

		// The log needs it, before there are launch arguments.
		const std::vector<std::string> arguments = CorePlatform::GetArguments();
		for (size_t i = 1; i + 1 < arguments.size(); ++i)
		{
			if (Utils::ToLower(arguments[i]) == "-userfolder")
				paths.userFolder = Utils::ReplaceAll(arguments[i + 1], "\\", "/") + "/";
		}
		return paths;
	}

	// What the player chose before, or the project's window for a new player and after an update that changed it.
	void LoadDisplaySettings(DisplayDescription& description)
	{
		const Project::Window window = Project::GetActive() ? Project::GetActive()->window : Project::Window();
		description.Width = window.width;
		description.Height = window.height;
		description.Fullscreen = window.fullscreen;
		description.UseWindowedFullscreen = window.borderless;
		description.VSync = window.vsync;

		const std::string defaults = std::format("{}x{} {} {} {}", window.width, window.height, window.fullscreen, window.borderless, window.vsync);
		const char* pKey = "Display/ProjectDefaults";
		const std::string previous = Config::Map.Fetch(pKey, "");
		if (previous == defaults)
			description.LoadFromConfig();
		Config::Map[pKey] = defaults;
	}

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
		RHI::Ref<RHI::Texture>	m_pSmallTarget;		// The level, if it has fewer pixels than the window.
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
		m_pSmallTarget.reset();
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
			const uint32 maxHeight = Project::GetActive() ? Project::GetActive()->window.maxRenderHeight : 0;
			const bool isSmall = maxHeight > 0 && maxHeight < height;
			const uint32 levelHeight = isSmall ? maxHeight : height;
			const uint32 levelWidth = isSmall ? std::max(1u, (uint32)((uint64)width * maxHeight / height)) : width;
			m_pSmallTarget = isSmall ? RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Game Level Color", levelWidth, levelHeight, ColorFormat)) : nullptr;
			m_pDepthTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::ReadableDepthStencil("Game Depth", levelWidth, levelHeight, DepthFormat, 0.f));
			if (!m_pColorTarget || !m_pDepthTarget || (isSmall && !m_pSmallTarget))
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

		if (m_pSmallTarget && target.view)
		{
			// The UI goes over it with all pixels.
			SceneTarget window;
			window.name = "Game Window";
			window.pColor = m_pColorTarget;
			window.ui = target.ui;
			window.drawLevel = false;
			window.pPicture = m_pSmallTarget;
			target.pColor = m_pSmallTarget;
			target.ui.reset();
			m_SceneRenderer.Render(Renderer::Get()->GetGraph(), pLevel, { target, window });
		}
		else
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
	const GamePaths paths = FindPaths(desc);
	Engine::SetInternalDataFilePath(paths.engineRoot + "Assets/");
	Engine::SetDataFilePath(paths.engineRoot + "Assets/");
	Engine::SetDebugFilePath(paths.userFolder.empty() ? paths.engineRoot + "Debug/" : paths.userFolder);
	Engine::SetTempFilePath(paths.userFolder.empty() ? paths.engineRoot + "Debug/Tmp/" : paths.userFolder);

	Logger::Init();
	LaunchArguments::Init(argc, argv);

	std::string error;
	if (paths.isPackaged)
	{
		std::optional<RHI::ShaderPack> pack = RHI::ShaderPack::Load(paths.shaderPack, &error);
		if (pack)
			RHI::ShaderPack::SetActive(std::move(pack));
	}
	else if (paths.project.empty() && !LaunchArguments::Contains(LaunchParams::project))
		error = std::string("The game's files are missing: '") + PackagedGame::DataFolder + "' must be in the same folder as the program.";
	if (!error.empty())
		Project::ReportStartError(error);

	// Before the config is read: it is in the project's folder.
	if (!error.empty() || !Project::OpenAtStartup(paths.project, desc.pModule))
	{
		LaunchArguments::Release();
		return 1;
	}
	if (!paths.userFolder.empty())
		Engine::SetTempFilePath(paths.userFolder);
	Config::Get()->Init("Config/Player.cfg");

	std::string packFile;
	if (LaunchArguments::Contains(LaunchParams::packShaders) && !paths.isPackaged)
	{
		const std::vector<std::string> args = LaunchArguments::GetArgs(LaunchParams::packShaders);
		packFile = args.empty() ? "" : args[0];
		if (packFile.empty())
			RS_LOG_ERROR("-packShaders needs a file.");
		else
			RHI::ShaderPack::StartRecording();
	}

	DisplayDescription displayDesc;
	displayDesc.Title = Project::GetActive() ? Project::GetActive()->name : "Game";
	LoadDisplaySettings(displayDesc);
	displayDesc.Hidden = LaunchArguments::Contains(LaunchParams::hideWindow);
	Display::Get()->Init(displayDesc);
	if (Project::GetActive() && !Project::GetActive()->icon.empty())
		Display::Get()->SetIcon(AppIcon::LoadImages(Project::GetActive()->icon));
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
		pEngineLoop->quitsOnEscape = [&]() { return app.HasError() || !InputActions::IsBound(Key::ESCAPE); };
		Display::Get()->AddOnSizeChangeCallback("EngineLoop SizeChangeCallback", pEngineLoop.get());
		pEngineLoop->Run();
		Display::Get()->RemoveOnSizeChangeCallback("EngineLoop SizeChangeCallback");
		pEngineLoop->additionalFixedTickFunction = nullptr;
		pEngineLoop->additionalTickFunction = nullptr;
		pEngineLoop->quitsOnEscape = nullptr;
		hasError = app.HasError();
		app.Release();
	}
	ImGuiRenderer::Get()->Release();
	pEngineLoop->Release();

	if (!packFile.empty())
	{
		if (RHI::ShaderPack::SaveRecorded(packFile, &error))
			RS_LOG_INFO("Wrote the shaders to '{}'.", packFile);
		else
		{
			RS_LOG_ERROR("{}", error);
			hasError = true;
		}
	}

	Display::Get()->GetDescriptionToSave().SaveToConfig();
	Display::Get()->Release();
	Config::Get()->Destroy();
	LaunchArguments::Release();
	return hasError ? 1 : 0;
}
