#include "PreCompiled.h"
#include "Canvas.h"

#include "../Editor.h"
#include "Core/Display.h"
#include "Core/Remote/RemoteControl.h"
#include "GUI/IconsFontAwesome6.h"
#include "Profiler/Profiler.h"
#include "Scene/Systems.h"

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	const Format s_TargetFormat = Format::RGBA8_UNORM;
	const float s_ClearColor[4] = { 0.13f, 0.13f, 0.15f, 1.0f };
	const float s_MinZoom = 0.02f;
	const float s_MaxZoom = 50.f;

	// Point in a convex quad (corners in order, either winding).
	bool IsInsideQuad(const glm::vec2 corners[4], const glm::vec2& point)
	{
		float sign = 0.f;
		for (int i = 0; i < 4; ++i)
		{
			const glm::vec2 edge = corners[(i + 1) % 4] - corners[i];
			const glm::vec2 toPoint = point - corners[i];
			const float cross = edge.x * toPoint.y - edge.y * toPoint.x;
			if (cross == 0.f)
				continue;
			if (sign == 0.f)
				sign = cross;
			else if ((cross > 0.f) != (sign > 0.f))
				return false;
		}
		return sign != 0.f;
	}
}

void RSE::Canvas::Init()
{
	RS_ASSERT(RHI::GetDevice(), "Canvas: the RHI device must be created before the editor windows.");
	m_SpriteRenderer.Init(s_TargetFormat);
	CreateRenderTarget(std::max(Display::Get()->GetWidth(), 1u), std::max(Display::Get()->GetHeight(), 1u));
	RegisterRemoteCommands();
}

void RSE::Canvas::Release()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::UnregisterCommand("editor.canvas_view");
#endif
	// The device keeps the GPU objects alive until the GPU is done with them.
	m_pRenderTarget.reset();
	m_SpriteRenderer.Release();
}

void RSE::Canvas::Update()
{
	if (!m_pRenderTarget)
		return;

	// Follow the size of the window.
	if (m_WantedWidth > 0 && m_WantedHeight > 0 &&
		(m_WantedWidth != m_pRenderTarget->GetWidth() || m_WantedHeight != m_pRenderTarget->GetHeight()))
	{
		CreateRenderTarget(m_WantedWidth, m_WantedHeight);
		if (!m_pRenderTarget)
			return;
	}

	RS_PROFILE_SCOPE_G("Editor", "Canvas", 0);
	const uint32 width = m_pRenderTarget->GetWidth();
	const uint32 height = m_pRenderTarget->GetHeight();
	auto pContext = RHI::GetDevice()->BeginCommandContext("Canvas");
	{
		RS_PROFILE_GPU_SCOPE_G(*pContext, "Editor", "Canvas", 0);
		pContext->Transition(*m_pRenderTarget, RHI::ResourceState::RenderTarget);
		pContext->SetRenderTarget(m_pRenderTarget.get());
		pContext->ClearColor(*m_pRenderTarget, s_ClearColor);
		pContext->SetViewportAndScissor(0, 0, width, height);

		if (Level* pLevel = Editor::Get()->GetLevel())
			m_SpriteRenderer.Render(*pContext, *pLevel, GetViewProjection((float)width, (float)height));
	}
	// The texture is read by ImGui later this frame.
	pContext->Transition(*m_pRenderTarget, RHI::ResourceState::PixelShaderResource);
	pContext->Finish();
}

void RSE::Canvas::Render()
{
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
	const bool visible = ImGui::Begin(m_Name.c_str(), nullptr, ImGuiWindowFlags_MenuBar);
	ImGui::PopStyleVar();
	if (!visible)
	{
		ImGui::End();
		return;
	}

	DrawToolbar();

	const ImVec2 imageMin = ImGui::GetCursorScreenPos();
	const ImVec2 imageSize = ImGui::GetContentRegionAvail();
	m_WantedWidth = (uint32)std::max(imageSize.x, 0.f);
	m_WantedHeight = (uint32)std::max(imageSize.y, 0.f);
	if (imageSize.x < 1.f || imageSize.y < 1.f)
	{
		ImGui::End();
		return;
	}

	if (m_pRenderTarget)
		ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(m_pRenderTarget), imageSize);
	else
		ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Canvas render target is missing, see the log.");

	m_ImageMin = imageMin;
	m_ImageSize = imageSize;

	// One button over the whole image takes the mouse, so dragging does not move the window.
	ImGui::SetCursorScreenPos(imageMin);
	ImGui::InvisibleButton("CanvasInput", imageSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
	HandleInput(imageMin, imageSize);
	DrawContextMenu();

	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	pDrawList->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);
	if (m_ShowGrid)
		DrawGrid(pDrawList, imageMin, imageSize);
	DrawSelection(pDrawList);
	if (Level* pLevel = Editor::Get()->GetLevel(); pLevel && pLevel->GetEntityCount() == 0)
	{
		const char* pHint = "Right-click to add a sprite, or use the Hierarchy.";
		const ImVec2 textSize = ImGui::CalcTextSize(pHint);
		pDrawList->AddText(ImVec2(imageMin.x + (imageSize.x - textSize.x) * 0.5f, imageMin.y + imageSize.y * 0.5f - textSize.y),
			IM_COL32(200, 200, 200, 160), pHint);
	}
	pDrawList->PopClipRect();

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
	{
		Editor::Get()->HandleSelectionShortcuts();
		if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F, false))
			FrameSelection();
	}

	ImGui::End();
}

void RSE::Canvas::DrawToolbar()
{
	if (!ImGui::BeginMenuBar())
		return;

	Editor* pEditor = Editor::Get();
	if (ImGui::Button(ICON_FA_PLUS " Sprite"))
	{
		const glm::vec2 center = m_CameraCenter;
		pEditor->Defer([pEditor, center]() { pEditor->AddEntity("Sprite", true, ECS::NullEntity, center); });
	}
	ImGui::SetItemTooltip("Add a sprite in the middle of the view, to the selected layer.");
	if (ImGui::Button(ICON_FA_EXPAND " Reset View"))
	{
		m_CameraCenter = glm::vec2(0.f);
		m_Zoom = 1.f;
	}
	if (ImGui::Button(ICON_FA_CROSSHAIRS " Frame"))
		FrameSelection();
	ImGui::SetItemTooltip("Center the view on the selected entity (F).");
	ImGui::Checkbox("Grid", &m_ShowGrid);

	ImGui::Separator();
	ImGui::TextDisabled("Zoom %.0f%%  |  %u sprites, %u draws", m_Zoom * 100.f, m_SpriteRenderer.GetLastSpriteCount(), m_SpriteRenderer.GetLastDrawCount());
	if (ImGui::IsWindowHovered() && m_ImageSize.x > 0.f)
	{
		const ImVec2 mouse = ImGui::GetMousePos();
		if (mouse.x >= m_ImageMin.x && mouse.y >= m_ImageMin.y && mouse.x < m_ImageMin.x + m_ImageSize.x && mouse.y < m_ImageMin.y + m_ImageSize.y)
		{
			const glm::vec2 world = ScreenToWorld(mouse);
			ImGui::TextDisabled("|  %.1f, %.1f", world.x, world.y);
		}
	}
	ImGui::EndMenuBar();
}

void RSE::Canvas::HandleInput(const ImVec2& imageMin, const ImVec2& imageSize)
{
	(void)imageMin; (void)imageSize;
	Editor* pEditor = Editor::Get();
	Level* pLevel = pEditor->GetLevel();
	ImGuiIO& io = ImGui::GetIO();
	const bool hovered = ImGui::IsItemHovered();
	const bool active = ImGui::IsItemActive();

	// Zoom around the cursor.
	if (hovered && io.MouseWheel != 0.f)
	{
		const glm::vec2 before = ScreenToWorld(io.MousePos);
		m_Zoom = std::clamp(m_Zoom * std::pow(1.15f, io.MouseWheel), s_MinZoom, s_MaxZoom);
		const glm::vec2 after = ScreenToWorld(io.MousePos);
		m_CameraCenter += before - after;
	}

	// Pan.
	if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.f))
	{
		m_CameraCenter.x -= io.MouseDelta.x / m_Zoom;
		m_CameraCenter.y += io.MouseDelta.y / m_Zoom;
	}

	if (!pLevel)
		return;

	// Select, and start dragging what was clicked.
	if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		const ECS::Entity picked = PickEntity(ScreenToWorld(io.MousePos));
		if (picked)
			pEditor->GetSelection().SelectEntity(picked);
		else
			pEditor->GetSelection().Clear();
		m_DraggedEntity = picked;
	}

	// Move the dragged entity by the mouse movement, converted to its parent's space.
	if (active && m_DraggedEntity && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && pLevel->IsValid(m_DraggedEntity))
	{
		const glm::vec2 worldDelta = ScreenToWorld(io.MousePos) - ScreenToWorld(ImVec2(io.MousePos.x - io.MouseDelta.x, io.MousePos.y - io.MouseDelta.y));
		ECS::Registry& registry = pLevel->GetRegistry();
		glm::mat4 parentWorld(1.f);
		if (const WorldTransformComponent* pParentWorld = registry.TryGet<WorldTransformComponent>(pLevel->GetParent(m_DraggedEntity)))
			parentWorld = pParentWorld->matrix;
		const glm::vec3 localDelta = glm::vec3(glm::inverse(parentWorld) * glm::vec4(worldDelta, 0.f, 0.f));
		registry.Get<TransformComponent>(m_DraggedEntity).position += localDelta;
		TransformSystem::UpdateSubtree(registry, m_DraggedEntity);
	}
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		m_DraggedEntity = ECS::NullEntity;

	// Right click (without dragging): context menu at the cursor.
	if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.f)
	{
		m_ContextMenuWorld = ScreenToWorld(io.MousePos);
		const ECS::Entity picked = PickEntity(m_ContextMenuWorld);
		if (picked)
			pEditor->GetSelection().SelectEntity(picked);
		ImGui::OpenPopup("CanvasContext");
	}
	// Right drag pans too, for mice without a middle button.
	if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Right))
	{
		m_CameraCenter.x -= io.MouseDelta.x / m_Zoom;
		m_CameraCenter.y += io.MouseDelta.y / m_Zoom;
	}
}

void RSE::Canvas::DrawContextMenu()
{
	if (!ImGui::BeginPopup("CanvasContext"))
		return;

	Editor* pEditor = Editor::Get();
	const glm::vec2 world = m_ContextMenuWorld;
	if (ImGui::MenuItem(ICON_FA_IMAGE " Add Sprite Here"))
		pEditor->Defer([pEditor, world]() { pEditor->AddEntity("Sprite", true, ECS::NullEntity, world); });
	if (ImGui::MenuItem(ICON_FA_CUBE " Add Entity Here"))
		pEditor->Defer([pEditor, world]() { pEditor->AddEntity("Entity", false, ECS::NullEntity, world); });

	const EditorSelection& selection = pEditor->GetSelection();
	if (selection.kind == EditorSelection::Kind::Entity)
	{
		const ECS::Entity parent = selection.entity;
		if (ImGui::MenuItem(ICON_FA_IMAGE " Add Child Sprite Here"))
			pEditor->Defer([pEditor, parent, world]() { pEditor->AddEntity("Sprite", true, parent, world); });
		ImGui::Separator();
		if (ImGui::MenuItem(ICON_FA_COPY " Duplicate", "Ctrl+D"))
			pEditor->Defer([pEditor]() { pEditor->DuplicateSelection(); });
		if (ImGui::MenuItem(ICON_FA_TRASH " Delete", "Del"))
			pEditor->Defer([pEditor]() { pEditor->DeleteSelection(); });
	}
	ImGui::EndPopup();
}

void RSE::Canvas::DrawGrid(ImDrawList* pDrawList, const ImVec2& imageMin, const ImVec2& imageSize) const
{
	// Lines at a power of ten of world units, at least ~40 pixels apart. Every tenth line is brighter.
	const float step = std::pow(10.f, std::ceil(std::log10(40.f / m_Zoom)));
	const glm::vec2 worldMin = ScreenToWorld(ImVec2(imageMin.x, imageMin.y + imageSize.y));
	const glm::vec2 worldMax = ScreenToWorld(ImVec2(imageMin.x + imageSize.x, imageMin.y));
	const ImU32 minorColor = IM_COL32(255, 255, 255, 14);
	const ImU32 majorColor = IM_COL32(255, 255, 255, 34);

	for (float x = std::floor(worldMin.x / step) * step; x <= worldMax.x; x += step)
	{
		const float sx = WorldToScreen({ x, 0.f }).x;
		const bool major = std::fmod(std::abs(std::round(x / step)), 10.f) == 0.f;
		pDrawList->AddLine(ImVec2(sx, imageMin.y), ImVec2(sx, imageMin.y + imageSize.y), major ? majorColor : minorColor);
	}
	for (float y = std::floor(worldMin.y / step) * step; y <= worldMax.y; y += step)
	{
		const float sy = WorldToScreen({ 0.f, y }).y;
		const bool major = std::fmod(std::abs(std::round(y / step)), 10.f) == 0.f;
		pDrawList->AddLine(ImVec2(imageMin.x, sy), ImVec2(imageMin.x + imageSize.x, sy), major ? majorColor : minorColor);
	}

	// World axes: X red, Y green.
	const ImVec2 origin = WorldToScreen({ 0.f, 0.f });
	pDrawList->AddLine(ImVec2(imageMin.x, origin.y), ImVec2(imageMin.x + imageSize.x, origin.y), IM_COL32(220, 80, 80, 110));
	pDrawList->AddLine(ImVec2(origin.x, imageMin.y), ImVec2(origin.x, imageMin.y + imageSize.y), IM_COL32(80, 220, 80, 110));
}

void RSE::Canvas::DrawSelection(ImDrawList* pDrawList) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	if (!pLevel || selection.kind != EditorSelection::Kind::Entity || !pLevel->IsValid(selection.entity))
		return;

	const ImU32 color = IM_COL32(255, 170, 40, 255);
	glm::vec2 corners[4];
	if (GetSpriteCorners(selection.entity, corners))
	{
		ImVec2 points[4];
		for (int i = 0; i < 4; ++i)
			points[i] = WorldToScreen(corners[i]);
		pDrawList->AddPolyline(points, 4, color, ImDrawFlags_Closed, 2.f);
	}

	// The entity's origin, also for entities without a sprite.
	if (const WorldTransformComponent* pWorld = pLevel->GetRegistry().TryGet<WorldTransformComponent>(selection.entity))
	{
		const ImVec2 origin = WorldToScreen(glm::vec2(pWorld->matrix[3]));
		pDrawList->AddLine(ImVec2(origin.x - 6.f, origin.y), ImVec2(origin.x + 6.f, origin.y), color, 1.5f);
		pDrawList->AddLine(ImVec2(origin.x, origin.y - 6.f), ImVec2(origin.x, origin.y + 6.f), color, 1.5f);
	}
}

glm::mat4 RSE::Canvas::GetViewProjection(float width, float height) const
{
	const float halfWidth = width * 0.5f / m_Zoom;
	const float halfHeight = height * 0.5f / m_Zoom;
	return glm::ortho(m_CameraCenter.x - halfWidth, m_CameraCenter.x + halfWidth, m_CameraCenter.y - halfHeight, m_CameraCenter.y + halfHeight, -10000.f, 10000.f);
}

glm::vec2 RSE::Canvas::ScreenToWorld(const ImVec2& screen) const
{
	const float x = screen.x - (m_ImageMin.x + m_ImageSize.x * 0.5f);
	const float y = (m_ImageMin.y + m_ImageSize.y * 0.5f) - screen.y;
	return m_CameraCenter + glm::vec2(x, y) / m_Zoom;
}

ImVec2 RSE::Canvas::WorldToScreen(const glm::vec2& world) const
{
	const glm::vec2 offset = (world - m_CameraCenter) * m_Zoom;
	return ImVec2(m_ImageMin.x + m_ImageSize.x * 0.5f + offset.x, m_ImageMin.y + m_ImageSize.y * 0.5f - offset.y);
}

bool RSE::Canvas::GetSpriteCorners(ECS::Entity entity, glm::vec2 outCorners[4]) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	const ECS::Registry& registry = pLevel->GetRegistry();
	const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
	const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
	if (!pSprite || !pWorld)
		return false;

	static const glm::vec2 s_Corners[4] = { {-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f} };
	for (int i = 0; i < 4; ++i)
		outCorners[i] = glm::vec2(pWorld->matrix * glm::vec4(s_Corners[i] * pSprite->size, 0.f, 1.f));
	return true;
}

ECS::Entity RSE::Canvas::PickEntity(const glm::vec2& world) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return ECS::NullEntity;

	// The last hit in draw order is the one on top.
	ECS::Entity picked;
	pLevel->ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
		{
			if (!layer.visible || layer.locked)
				return;
			const SpriteComponent* pSprite = pLevel->GetRegistry().TryGet<SpriteComponent>(entity);
			if (!pSprite || !pSprite->visible)
				return;
			glm::vec2 corners[4];
			if (GetSpriteCorners(entity, corners) && IsInsideQuad(corners, world))
				picked = entity;
		});
	return picked;
}

void RSE::Canvas::FrameSelection()
{
	Level* pLevel = Editor::Get()->GetLevel();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	if (!pLevel || selection.kind != EditorSelection::Kind::Entity || !pLevel->IsValid(selection.entity))
		return;

	if (const WorldTransformComponent* pWorld = pLevel->GetRegistry().TryGet<WorldTransformComponent>(selection.entity))
		m_CameraCenter = glm::vec2(pWorld->matrix[3]);

	// Zoom so the sprite fills about half of the view.
	glm::vec2 corners[4];
	if (GetSpriteCorners(selection.entity, corners) && m_ImageSize.x > 0.f && m_ImageSize.y > 0.f)
	{
		glm::vec2 minCorner = corners[0], maxCorner = corners[0];
		for (const glm::vec2& corner : corners)
		{
			minCorner = glm::min(minCorner, corner);
			maxCorner = glm::max(maxCorner, corner);
		}
		const glm::vec2 size = glm::max(maxCorner - minCorner, glm::vec2(1.f));
		m_Zoom = std::clamp(0.5f * std::min(m_ImageSize.x / size.x, m_ImageSize.y / size.y), s_MinZoom, s_MaxZoom);
	}
}

void RSE::Canvas::CreateRenderTarget(uint32 width, uint32 height)
{
	m_pRenderTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Canvas Texture", width, height, s_TargetFormat,
		RHI::ClearValue::Color(s_ClearColor[0], s_ClearColor[1], s_ClearColor[2], s_ClearColor[3])));
	if (!m_pRenderTarget)
		RS_LOG_ERROR("Canvas: failed to create the render target ({}x{}).", width, height);
}

void RSE::Canvas::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::RegisterCommand({ "editor.canvas_view",
		"The editor canvas camera: 'center' (world point in the middle of the view) and 'zoom' (pixels per world unit, "
		"1 = 100%). Give either to change it; the answer is the view after the change, with the visible world rectangle.",
		R"({"type":"object","properties":{"center":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},"zoom":{"type":"number"}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			if (params.contains("center"))
				m_CameraCenter = glm::vec2(params["center"][0].get<float>(), params["center"][1].get<float>());
			if (params.contains("zoom"))
				m_Zoom = std::clamp(params["zoom"].get<float>(), s_MinZoom, s_MaxZoom);
			const glm::vec2 halfExtent = glm::vec2(m_ImageSize.x, m_ImageSize.y) * 0.5f / m_Zoom;
			reply.Ok({
				{"center", { m_CameraCenter.x, m_CameraCenter.y }},
				{"zoom", m_Zoom},
				{"viewPixels", { m_ImageSize.x, m_ImageSize.y }},
				{"visibleMin", { m_CameraCenter.x - halfExtent.x, m_CameraCenter.y - halfExtent.y }},
				{"visibleMax", { m_CameraCenter.x + halfExtent.x, m_CameraCenter.y + halfExtent.y }},
			});
		});
#endif
}
