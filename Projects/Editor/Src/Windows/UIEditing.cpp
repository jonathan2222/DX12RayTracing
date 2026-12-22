#include "PreCompiled.h"
#include "UIEditing.h"

#include "../Editor.h"

using namespace RS;

namespace
{
	const ImU32 s_SelectionColor = IM_COL32(255, 170, 40, 255);
	const float s_HandleRadius = 4.f;	// Pixels.
	const float s_HandleReach = 8.f;

	bool ShowsSomething(const ECS::Registry& registry, ECS::Entity entity)
	{
		return registry.Has<UIImageComponent>(entity) || registry.Has<UIProgressBarComponent>(entity) || registry.Has<UIButtonComponent>(entity) || registry.Has<TextComponent>(entity);
	}

	// Such as a menu's background. Moving it by accident would be easy, and is hardly ever wanted.
	bool FillsParent(const UIElementComponent& element)
	{
		return element.anchorMin.x != element.anchorMax.x && element.anchorMin.y != element.anchorMax.y;
	}

	ECS::Entity GetSelectedElement(const Level& level)
	{
		const RSE::EditorSelection& selection = RSE::Editor::Get()->GetSelection();
		const bool isElement = selection.kind == RSE::EditorSelection::Kind::Entity && level.IsValid(selection.entity) && level.GetRegistry().Has<UIElementComponent>(selection.entity);
		return isElement ? selection.entity : ECS::NullEntity;
	}
}

ImVec2 RSE::UIEditing::View::ToScreen(const glm::vec2& point) const
{
	const glm::vec2 pixel = camera.GetViewportSize() * 0.5f + (glm::vec2(point.x, point.y) + glm::vec2(-camera.center.x, camera.center.y)) * camera.zoom;
	return ImVec2(min.x + pixel.x, min.y + pixel.y);
}

glm::vec2 RSE::UIEditing::View::ToUI(const ImVec2& screen) const
{
	const glm::vec2 pixel(screen.x - min.x, screen.y - min.y);
	return (pixel - camera.GetViewportSize() * 0.5f) / camera.zoom - glm::vec2(-camera.center.x, camera.center.y);
}

UILayout RSE::UIEditing::MakeLayout(const Level& level)
{
	return UI::MakeLayout(level, UI::GetReferencePicture(Editor::Get()->GetGameAspect()), GetSelectedElement(level));
}

ECS::Entity RSE::UIEditing::Pick(const Level& level, const UILayout& layout, const glm::vec2& point)
{
	const ECS::Registry& registry = level.GetRegistry();
	for (size_t i = layout.items.size(); i-- > 0;)
	{
		const UILayout::Item& item = layout.items[i];
		if (!item.isVisible || item.isLocked || !item.rect.Contains(point) || !ShowsSomething(registry, item.entity))
			continue;
		const ECS::Entity parent = level.GetParent(item.entity);
		const bool isLabel = registry.Has<TextComponent>(item.entity) && !parent.IsNull() &&
			(registry.Has<UIButtonComponent>(parent) || registry.Has<UIProgressBarComponent>(parent));
		const ECS::Entity selected = GetSelectedElement(level);
		return isLabel && selected != parent && selected != item.entity ? parent : item.entity;
	}
	return ECS::NullEntity;
}

std::optional<glm::ivec2> RSE::UIEditing::FindHandle(const View& view, const UIRect& rect, const ImVec2& mouse)
{
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			if (x == 0 && y == 0)
				continue;
			const ImVec2 handle = view.ToScreen(glm::mix(rect.min, rect.max, glm::vec2((float)x, (float)y) * 0.5f + 0.5f));
			if (std::abs(handle.x - mouse.x) <= s_HandleReach && std::abs(handle.y - mouse.y) <= s_HandleReach)
				return glm::ivec2(x, y);
		}
	}
	return std::nullopt;
}

void RSE::UIEditing::HandleInput(const View& view, Level& level, bool hovered, bool active, float snapStep)
{
	ECS::Registry& registry = level.GetRegistry();
	EditorSelection& selection = Editor::Get()->GetSelection();
	const UILayout layout = MakeLayout(level);
	const ImVec2 mousePos = ImGui::GetIO().MousePos;
	const glm::vec2 mouse = view.ToUI(mousePos);

	const auto select = [&](ECS::Entity entity)
		{
			if (entity.IsNull())
				selection.Clear();
			else
				selection.SelectEntity(entity);
		};

	const UILayout::Item* pSelected = layout.Find(GetSelectedElement(level));
	const std::optional<glm::ivec2> handle = hovered && pSelected && !pSelected->isLocked ? FindHandle(view, pSelected->rect, mousePos) : std::nullopt;
	const std::optional<glm::ivec2> shown = m_Dragged.IsNull() ? handle : std::optional<glm::ivec2>(m_Handle);
	if (shown && *shown != glm::ivec2(0))
		ImGui::SetMouseCursor(shown->x == 0 ? ImGuiMouseCursor_ResizeNS : shown->y == 0 ? ImGuiMouseCursor_ResizeEW
			: shown->x == shown->y ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);

	if (hovered && active && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		m_IsClick = false;
		if (!handle)
		{
			m_Clicked = Pick(level, layout, mouse);
			m_IsClick = pSelected && !pSelected->isLocked && pSelected->rect.Contains(mouse) && !FillsParent(registry.Get<UIElementComponent>(pSelected->entity));
			if (!m_IsClick)
			{
				select(m_Clicked);
				pSelected = layout.Find(m_Clicked);
				if (pSelected && FillsParent(registry.Get<UIElementComponent>(pSelected->entity)))
					pSelected = nullptr;
			}
		}
		m_Dragged = pSelected ? pSelected->entity : ECS::NullEntity;
		m_Handle = handle.value_or(glm::ivec2(0));
		m_StartMouse = mouse;
		m_StartRect = pSelected ? pSelected->rect : UIRect{};
	}

	if (active && !m_Dragged.IsNull() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && level.IsValid(m_Dragged))
	{
		m_IsClick = false;
		const UILayout::Item* pItem = layout.Find(m_Dragged);
		UIElementComponent* pElement = registry.TryGet<UIElementComponent>(m_Dragged);
		if (pItem && pElement)
		{
			const auto snap = [&](float value) { return snapStep > 0.f ? std::round(value / snapStep) * snapStep : std::round(value); };
			const glm::vec2 delta = mouse - m_StartMouse;
			UIRect rect = m_StartRect;
			for (int axis = 0; axis < 2; ++axis)
			{
				if (m_Handle == glm::ivec2(0))
				{
					rect.min[axis] = snap(m_StartRect.min[axis] + delta[axis]);
					rect.max[axis] = rect.min[axis] + m_StartRect.GetSize()[axis];
				}
				else if (m_Handle[axis] < 0)
					rect.min[axis] = std::min(snap(m_StartRect.min[axis] + delta[axis]), rect.max[axis] - 1.f);
				else if (m_Handle[axis] > 0)
					rect.max[axis] = std::max(snap(m_StartRect.max[axis] + delta[axis]), rect.min[axis] + 1.f);
			}
			UI::SetRect(*pElement, pItem->parentRect, rect);
		}
	}
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		if (m_IsClick && (m_Clicked.IsNull() || level.IsValid(m_Clicked)))
			select(m_Clicked);
		Reset();
	}
}

void RSE::UIEditing::Draw(const View& view, Level& level, ImDrawList* pDrawList) const
{
	const UILayout layout = MakeLayout(level);
	const auto drawRect = [&](const UIRect& rect, ImU32 color, float thickness) { pDrawList->AddRect(view.ToScreen(rect.min), view.ToScreen(rect.max), color, 0.f, 0, thickness); };
	drawRect({ glm::vec2(0.f), layout.size }, IM_COL32(255, 255, 255, 110), 1.f);
	for (const UILayout::Item& item : layout.items)
	{
		if (item.isVisible)
			drawRect(item.rect, IM_COL32(255, 255, 255, 28), 1.f);
	}
	if (layout.items.empty())
	{
		const char* pHint = "Right-click to add UI: text, images, buttons and more.";
		const ImVec2 center = view.ToScreen(layout.size * 0.5f);
		const ImVec2 textSize = ImGui::CalcTextSize(pHint);
		pDrawList->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), IM_COL32(200, 200, 200, 160), pHint);
	}

	const UILayout::Item* pSelected = layout.Find(GetSelectedElement(level));
	if (!pSelected)
		return;
	// The anchors: a cross at a point, else the part of the parent.
	const UIElementComponent& element = level.GetRegistry().Get<UIElementComponent>(pSelected->entity);
	const ImVec2 anchorsMin = view.ToScreen(glm::mix(pSelected->parentRect.min, pSelected->parentRect.max, element.anchorMin));
	const ImVec2 anchorsMax = view.ToScreen(glm::mix(pSelected->parentRect.min, pSelected->parentRect.max, element.anchorMax));
	const ImU32 anchorColor = IM_COL32(110, 200, 255, 230);
	pDrawList->AddRect(anchorsMin, anchorsMax, IM_COL32(110, 200, 255, 90));
	for (const ImVec2& p : { anchorsMin, ImVec2(anchorsMax.x, anchorsMin.y), anchorsMax, ImVec2(anchorsMin.x, anchorsMax.y) })
	{
		pDrawList->AddLine(ImVec2(p.x - 7.f, p.y), ImVec2(p.x + 7.f, p.y), anchorColor, 1.5f);
		pDrawList->AddLine(ImVec2(p.x, p.y - 7.f), ImVec2(p.x, p.y + 7.f), anchorColor, 1.5f);
	}

	drawRect(pSelected->rect, s_SelectionColor, 2.f);
	if (pSelected->isLocked)
		return;
	for (int y = -1; y <= 1; ++y)
	{
		for (int x = -1; x <= 1; ++x)
		{
			if (x == 0 && y == 0)
				continue;
			const ImVec2 p = view.ToScreen(glm::mix(pSelected->rect.min, pSelected->rect.max, glm::vec2((float)x, (float)y) * 0.5f + 0.5f));
			pDrawList->AddRectFilled(ImVec2(p.x - s_HandleRadius, p.y - s_HandleRadius), ImVec2(p.x + s_HandleRadius, p.y + s_HandleRadius), s_SelectionColor);
		}
	}
}
