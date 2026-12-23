#include "PreCompiled.h"
#include "GameView.h"

#include "../Editor.h"
#include "Audio/AudioSystem.h"
#include "ColliderOverlay.h"
#include "EditorWidgets.h"
#include "Core/Input.h"
#include "Core/Remote/RemoteControl.h"
#include "GUI/IconsFontAwesome6.h"
#include "Scene/Camera.h"
#include "Scene/SceneManager.h"

#include <imgui_internal.h>
#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	const RSE::GameView::AspectRatio s_AspectRatios[] = {
		{ "Free", 0.f },
		{ "16:9", 16.f / 9.f },
		{ "16:10", 16.f / 10.f },
		{ "21:9", 21.f / 9.f },
		{ "4:3", 4.f / 3.f },
		{ "9:16", 9.f / 16.f },
	};

	void AddCenteredText(ImDrawList* pDrawList, const ImVec2& center, const char* pText, ImU32 color)
	{
		const ImVec2 size = ImGui::CalcTextSize(pText);
		pDrawList->AddText(ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f), color, pText);
	}
}

void RSE::GameView::Init()
{
	SetAspect(Editor::Get()->GetWindowData(m_Name).Fetch("Aspect", std::string(s_AspectRatios[0].pName)));
	RegisterRemoteCommands();
}

void RSE::GameView::Release()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::UnregisterCommand("editor.game_view");
#endif
	m_pRenderTarget.reset();
	m_pDepthTarget.reset();
}

void RSE::GameView::Update()
{
	if (m_WantedWidth > 0 && m_WantedHeight > 0 &&
		(!m_pRenderTarget || m_WantedWidth != m_pRenderTarget->GetWidth() || m_WantedHeight != m_pRenderTarget->GetHeight()))
		CreateRenderTargets(m_WantedWidth, m_WantedHeight);
}

void RSE::GameView::CreateRenderTargets(uint32 width, uint32 height)
{
	m_pRenderTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Game View Texture", width, height, Editor::SceneColorFormat));
	if (!m_pRenderTarget)
		RS_LOG_ERROR("Game view: failed to create the render target ({}x{}).", width, height);
	m_pDepthTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::ReadableDepthStencil("Game View Depth", width, height, Editor::SceneDepthFormat, 0.f));
	if (!m_pDepthTarget)
		RS_LOG_ERROR("Game view: failed to create the depth target ({}x{}). 3D levels are drawn without a depth test.", width, height);
}

void RSE::GameView::AddSceneTargets(std::vector<SceneTarget>& targets)
{
	if (!m_IsVisible || !m_pRenderTarget)
		return;
	SceneTarget target;
	target.name = "Game View";
	target.pColor = m_pRenderTarget;
	target.pDepth = m_pDepthTarget;
	// The picture's shape on screen, not the texture's: that follows a frame later.
	target.ui = UIView{ glm::vec2((float)m_WantedWidth, (float)m_WantedHeight) };
	if (const Level* pLevel = Editor::Get()->GetLevel())
		target.view = MakeCameraView(*pLevel, FindActiveCamera(*pLevel), GetPictureAspect());
	targets.push_back(std::move(target));
}

float RSE::GameView::GetPictureAspect() const
{
	if (s_AspectRatios[m_Aspect].value > 0.f)
		return s_AspectRatios[m_Aspect].value;
	return m_WantedWidth > 0 && m_WantedHeight > 0 ? (float)m_WantedWidth / (float)m_WantedHeight : 16.f / 9.f;
}

void RSE::GameView::Render()
{
	Editor* pEditor = Editor::Get();
	const bool gameHasInput = pEditor->GameHasInput();
	m_IsVisible = false;

	// The first time, as a tab next to the Canvas. It does not take the Canvas's place when the editor starts.
	if (const ImGuiWindow* pCanvas = ImGui::FindWindowByName("Canvas"))
		ImGui::SetNextWindowDockID(pCanvas->DockId, ImGuiCond_FirstUseEver);
	ImGuiWindowFlags flags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::GetFrameCount() < 5)
		flags |= ImGuiWindowFlags_NoFocusOnAppearing;
	if (gameHasInput)
		flags |= ImGuiWindowFlags_NoNav; // The keys are the game's.
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
	const bool visible = ImGui::Begin(m_Name.c_str(), nullptr, flags);
	ImGui::PopStyleVar();
	const bool focused = visible && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
	if (!focused)
		pEditor->OnGameViewNotFocused();
	if (!visible)
	{
		ImGui::End();
		return;
	}

	DrawToolbar();

	const ImVec2 areaMin = ImGui::GetCursorScreenPos();
	const ImVec2 area = ImGui::GetContentRegionAvail();
	if (area.x < 1.f || area.y < 1.f)
	{
		ImGui::End();
		return;
	}
	m_IsVisible = true;

	// The picture: as large as fits, in the middle.
	ImVec2 size = area;
	if (const float aspect = s_AspectRatios[m_Aspect].value; aspect > 0.f)
		size = area.x / area.y > aspect ? ImVec2(area.y * aspect, area.y) : ImVec2(area.x, area.x / aspect);
	size = ImVec2(std::max(std::floor(size.x), 1.f), std::max(std::floor(size.y), 1.f));
	const ImVec2 min(std::floor(areaMin.x + (area.x - size.x) * 0.5f), std::floor(areaMin.y + (area.y - size.y) * 0.5f));
	const ImVec2 max(min.x + size.x, min.y + size.y);
	m_WantedWidth = (uint32)size.x;
	m_WantedHeight = (uint32)size.y;
	Input::Get()->SetView(glm::vec2(min.x, min.y), glm::vec2(size.x, size.y));

	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	pDrawList->AddRectFilled(areaMin, ImVec2(areaMin.x + area.x, areaMin.y + area.y), IM_COL32(0, 0, 0, 255));

	Level* pLevel = pEditor->GetLevel();
	const bool hasCamera = pLevel && !FindActiveCamera(*pLevel).IsNull();
	if (m_pRenderTarget && hasCamera)
	{
		ImGui::SetCursorScreenPos(min);
		ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(m_pRenderTarget), size);
		const std::optional<SceneView> view = MakeCameraView(*pLevel, FindActiveCamera(*pLevel), GetPictureAspect());
		if (m_ShowColliders && view)
		{
			pDrawList->PushClipRect(min, max, true);
			DrawColliders({ pDrawList, view->GetViewProjection(), min, size }, *pLevel);
			pDrawList->PopClipRect();
		}
	}

	const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
	bool overButton = false;
	if (pLevel && !hasCamera)
	{
		AddCenteredText(pDrawList, ImVec2(center.x, center.y - ImGui::GetTextLineHeight() * 1.5f), "The level has no active camera.", IM_COL32(200, 200, 200, 200));
		const char* pLabel = ICON_FA_VIDEO " Add Camera";
		const float width = ImGui::CalcTextSize(pLabel).x + ImGui::GetStyle().FramePadding.x * 2.f;
		ImGui::SetCursorScreenPos(ImVec2(center.x - width * 0.5f, center.y));
		if (ImGui::Button(pLabel))
			pEditor->Defer([pEditor]() { pEditor->AddCamera(); });
		overButton = ImGui::IsItemHovered();
		ImGui::SetItemTooltip("Add a camera that sees what the Canvas shows.");
	}

	// One button over the picture takes the mouse, so dragging does not move the window.
	if (!overButton)
	{
		ImGui::SetCursorScreenPos(min);

		ImGui::InvisibleButton("GameInput", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	}
	const SceneManager* pScenes = SceneManager::Get();
	const bool isRunning = pScenes->IsPlaying() && !pScenes->IsPaused();
	const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
	if (clicked && isRunning)
	{
		if (!overButton && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
			pEditor->GiveGameInput();
		else if (gameHasInput)
			pEditor->TakeInputBack(); // The toolbar, or outside of the picture.
	}

	if (pScenes->IsPlaying())
	{
		pDrawList->AddRect(min, max, ImGui::GetColorU32(Widgets::PlayColor(pScenes->IsPaused())), 0.f, 0, gameHasInput ? 4.f : 1.f);
		if (isRunning && !gameHasInput)
		{
			const char* pHint = "Click to give the keyboard and mouse to the game";
			const ImVec2 textSize = ImGui::CalcTextSize(pHint);
			const ImVec2 textCenter(center.x, max.y - textSize.y * 1.5f);
			pDrawList->AddRectFilled(ImVec2(textCenter.x - textSize.x * 0.5f - 8.f, textCenter.y - textSize.y * 0.5f - 4.f),
				ImVec2(textCenter.x + textSize.x * 0.5f + 8.f, textCenter.y + textSize.y * 0.5f + 4.f), IM_COL32(0, 0, 0, 150), 4.f);
			AddCenteredText(pDrawList, textCenter, pHint, IM_COL32(230, 230, 230, 230));
		}
	}
	ImGui::End();
}

void RSE::GameView::DrawToolbar()
{
	if (!ImGui::BeginMenuBar())
		return;

	ImGui::SetNextItemWidth(ImGui::CalcTextSize("16:10").x + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.f);
	if (ImGui::BeginCombo("##Aspect", s_AspectRatios[m_Aspect].pName))
	{
		for (size_t i = 0; i < std::size(s_AspectRatios); ++i)
			if (ImGui::Selectable(s_AspectRatios[i].pName, i == m_Aspect))
				SetAspect(s_AspectRatios[i].pName);
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Aspect ratio of the picture. Free: the shape of the window.");

	Editor* pEditor = Editor::Get();
	if (Level* pLevel = pEditor->GetLevel())
	{
		if (const ECS::Entity camera = FindActiveCamera(*pLevel); !camera.IsNull())
		{
			if (ImGui::Button((ICON_FA_VIDEO " " + pLevel->GetEntityName(camera) + "###Camera").c_str()))
				pEditor->GetSelection().SelectEntity(camera);
			ImGui::SetItemTooltip("The camera the level is seen through: the active one with the highest priority. Click to select it.");
		}
	}
	ImGui::Checkbox("Colliders", &m_ShowColliders);
	ImGui::SetItemTooltip("Show the outlines of all colliders over the game.\n%s", ColliderColorsText);
	AudioSystem* pAudio = AudioSystem::Get();
	if (ImGui::Button(pAudio->IsMuted() ? ICON_FA_VOLUME_XMARK "###Mute" : ICON_FA_VOLUME_HIGH "###Mute"))
		pAudio->SetMuted(!pAudio->IsMuted());
	ImGui::SetItemTooltip(pAudio->IsMuted() ? "Hear sounds again" : "Mute all sounds until the editor is closed");
	ImGui::TextDisabled("%u x %u", m_WantedWidth, m_WantedHeight);
	if (pEditor->GameHasInput())
		ImGui::TextDisabled("|  The game has the keyboard and mouse. Escape gives them back.");
	ImGui::EndMenuBar();
}

bool RSE::GameView::SetAspect(const std::string& name)
{
	for (size_t i = 0; i < std::size(s_AspectRatios); ++i)
	{
		if (name == s_AspectRatios[i].pName)
		{
			m_Aspect = i;
			Editor::Get()->GetWindowData(m_Name)["Aspect"] = name;
			return true;
		}
	}
	return false;
}

nlohmann::json RSE::GameView::GetHistoryState() const
{
	return { {"aspect", s_AspectRatios[m_Aspect].pName}, {"colliders", m_ShowColliders} };
}

void RSE::GameView::SetHistoryState(const nlohmann::json& state)
{
	SetAspect(state.value("aspect", std::string(s_AspectRatios[m_Aspect].pName)));
	m_ShowColliders = state.value("colliders", m_ShowColliders);
}

std::string RSE::GameView::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	if (before.value("colliders", false) != after.value("colliders", false))
		return after.value("colliders", false) ? "Show colliders in the game" : "Hide colliders in the game";
	return "Aspect ratio " + after.value("aspect", std::string());
}

nlohmann::json RSE::GameView::GetStateJson() const
{
	nlohmann::json result = {
		{"visible", m_Enabled && m_IsVisible},
		{"aspect", s_AspectRatios[m_Aspect].pName},
		{"pixels", { m_WantedWidth, m_WantedHeight }},
		{"colliders", m_ShowColliders},
		{"input", Editor::Get()->GameHasInput() ? "game" : "editor"},
		{"mouseLocked", Input::Get()->IsMouseLocked()},
		{"camera", nullptr},
	};
	if (const Level* pLevel = Editor::Get()->GetLevel())
	{
		if (const ECS::Entity camera = FindActiveCamera(*pLevel); !camera.IsNull())
			result["camera"] = { {"entity", pLevel->GetId(camera)}, {"name", pLevel->GetEntityName(camera)} };
	}
	return result;
}

void RSE::GameView::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::RegisterCommand({ "editor.game_view",
		"The editor's Game window, which shows the level through its active camera (the Camera component with the highest "
		"priority). 'aspect' sets the aspect ratio of the picture, 'show': true opens the window and brings it to the front, "
		"'colliders' shows the outlines of all colliders over it, and 'input' gives the keyboard and mouse to the 'game' (only while playing) or back to the 'editor'. The answer is the "
		"state afterwards: whether it is visible, the picture's size, the camera, who has the input, and whether the mouse is locked.",
		R"({"type":"object","properties":{"aspect":{"type":"string","enum":["Free","16:9","16:10","21:9","4:3","9:16"]},)"
		R"("show":{"type":"boolean"},"colliders":{"type":"boolean"},"input":{"type":"string","enum":["game","editor"]}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			const std::string input = params.value("input", std::string());
			if (!input.empty() && input != "game" && input != "editor")
				throw std::runtime_error("'input' must be game or editor.");
			if (input == "game" && (!SceneManager::Get()->IsPlaying() || SceneManager::Get()->IsPaused()))
				throw std::runtime_error("The game can have the input only while it is playing.");
			if (params.contains("aspect") && !SetAspect(params["aspect"].get<std::string>()))
				throw std::runtime_error("'aspect' must be Free, 16:9, 16:10, 21:9, 4:3 or 9:16.");
			m_ShowColliders = params.value("colliders", m_ShowColliders);
			const bool show = params.value("show", false);
			if (show)
				m_Enabled = true;
			Editor::Get()->Defer([this, input, show]()
				{
					if (show)
						ImGui::SetWindowFocus(m_Name.c_str());
					if (input == "game")
						Editor::Get()->GiveGameInput();
					else if (input == "editor")
						Editor::Get()->TakeInputBack();
				});
			// After the window was drawn with the change.
			RemoteControl::AddFrameTask([this, reply, frames = 3]() mutable
				{
					if (--frames > 0)
						return false;
					reply.Ok(GetStateJson());
					return true;
				});
		});
#endif
}
