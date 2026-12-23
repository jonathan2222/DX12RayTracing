#include "PreCompiled.h"
#include "Scene/UISystem.h"

#include "Core/Input.h"
#include "Core/InputActions.h"

namespace RS
{
	namespace
	{
		constexpr float FirstRepeat = 0.4f;		// Seconds.
		constexpr float NextRepeats = 0.12f;

		struct DirectionKey { InputSource source; glm::ivec2 direction; };	// Y goes down.
		const DirectionKey s_DirectionKeys[] = {
			{ Key::LEFT, { -1, 0 } }, { Key::RIGHT, { 1, 0 } }, { Key::UP, { 0, -1 } }, { Key::DOWN, { 0, 1 } },
			{ Key::A, { -1, 0 } }, { Key::D, { 1, 0 } }, { Key::W, { 0, -1 } }, { Key::S, { 0, 1 } },
			{ GamepadButton::DpadLeft, { -1, 0 } }, { GamepadButton::DpadRight, { 1, 0 } }, { GamepadButton::DpadUp, { 0, -1 } }, { GamepadButton::DpadDown, { 0, 1 } },
		};
		const InputSource s_ClickKeys[] = { Key::ENTER, Key::KP_ENTER, Key::SPACE, GamepadButton::A };
		const InputSource s_StickSources[] = { GamepadStick::Left, GamepadAxis::LeftStickX, GamepadAxis::LeftStickY };

		// Also if it is already over.
		bool IsDown(const InputSource& source)
		{
			const Input::SourceState state = Input::Get()->GetSourceState(source);
			return state.wentDown || state.value.x >= 0.5f;
		}
		bool WentDown(const InputSource& source) { return Input::Get()->GetSourceState(source).wentDown; }

		glm::ivec2 GetHeldDirection()
		{
			for (const DirectionKey& key : s_DirectionKeys)
			{
				if (IsDown(key.source))
					return key.direction;
			}
			const glm::vec2 stick = Input::Get()->GetSourceState(GamepadStick::Left).value;
			if (glm::length(stick) < 0.5f)
				return glm::ivec2(0);
			return std::abs(stick.x) > std::abs(stick.y) ? glm::ivec2(stick.x > 0.f ? 1 : -1, 0) : glm::ivec2(0, stick.y > 0.f ? -1 : 1);
		}

		bool IsEnabledButton(const ECS::Registry& registry, ECS::Entity entity)
		{
			const UIButtonComponent* pButton = registry.TryGet<UIButtonComponent>(entity);
			return pButton && pButton->enabled;
		}
	}

	void UISystem::Update(const ECS::SystemContext& context)
	{
		m_Time += context.frameTime;
	}

	bool UISystem::WasClicked(const ECS::SystemContext& context, const std::string& action)
	{
		bool wasClicked = false;
		context.registry.Each<UIButtonStateComponent, UIButtonComponent>([&](ECS::Entity, UIButtonStateComponent& state, UIButtonComponent& button)
			{ wasClicked |= state.wasClicked && button.action == action; });
		return wasClicked;
	}

	bool UISystem::WasClicked(const ECS::SystemContext& context, ECS::Entity button)
	{
		const UIButtonStateComponent* pState = context.registry.TryGet<UIButtonStateComponent>(button);
		return pState && pState->wasClicked;
	}

	ECS::Entity UISystem::GetFocus(const Level& level)
	{
		for (ECS::Entity entity : level.GetRegistry().GetEntitiesWith<UIButtonStateComponent>())
		{
			if (level.GetRegistry().Get<UIButtonStateComponent>(entity).hasFocus)
				return entity;
		}
		return ECS::NullEntity;
	}

	void UISystem::SetFocus(const ECS::SystemContext& context, ECS::Entity button)
	{
		if (UISystem* pSystem = context.pLevel ? context.pLevel->GetSystems().Get<UISystem>() : nullptr)
			pSystem->m_Focus = button;
	}

	bool UISystem::IsPointerOver(Level& level)
	{
		const UISystem* pSystem = level.GetSystems().Get<UISystem>();
		return pSystem && pSystem->m_IsPointerOver;
	}

	void UISystem::ProcessInput(Level& level)
	{
		if (UISystem* pSystem = level.GetSystems().Get<UISystem>())
			pSystem->Process(level);
	}

	void UISystem::EndFrame(Level& level)
	{
		level.GetRegistry().Each<UIButtonStateComponent>([](ECS::Entity, UIButtonStateComponent& state) { state.wasClicked = false; });
	}

	void UISystem::Process(Level& level)
	{
		ECS::Registry& registry = level.GetRegistry();
		const std::shared_ptr<Input> pInput = Input::Get();
		const UILayout layout = UI::MakeLayout(level, pInput->GetViewSize());

		std::vector<const UILayout::Item*> buttons;
		for (const UILayout::Item& item : layout.items)
		{
			if (!item.isVisible || !IsEnabledButton(registry, item.entity))
				continue;
			const UILayout::Item* pTop = layout.FindAt(level, item.rect.GetCenter());
			if (pTop == &item || (pTop && level.IsAncestorOf(item.entity, pTop->entity)))
				buttons.push_back(&item);
		}
		const auto canUse = [&](ECS::Entity entity)
			{
				return std::any_of(buttons.begin(), buttons.end(), [&](const UILayout::Item* pItem) { return pItem->entity == entity; });
			};

		// The mouse.
		ECS::Entity clicked;
		const glm::vec2 pointer = pInput->GetMousePosInView() * layout.size;
		const bool hasPointer = !pInput->IsMouseLocked() && !pInput->IsExclusivelyCaptured() && pInput->GetRoute() != Input::Route::UI &&
			pointer.x >= 0.f && pointer.y >= 0.f && pointer.x < layout.size.x && pointer.y < layout.size.y;
		const UILayout::Item* pHit = hasPointer ? layout.FindAt(level, pointer) : nullptr;
		m_IsPointerOver = pHit != nullptr;
		const ECS::Entity hovered = pHit && canUse(pHit->entity) ? pHit->entity : ECS::NullEntity;
		const bool pointerMoved = m_Pointer != pointer;
		m_Pointer = pointer;

		const InputSource mouseButton = MB::LEFT;
		const bool isMouseDown = pInput->GetSourceState(mouseButton).value.x > 0.f;
		if (WentDown(mouseButton))
			m_MousePressed = hovered;
		if (!hovered.IsNull() && (pointerMoved || !m_MousePressed.IsNull()))
			m_Focus = hovered;
		if (pHit)
		{
			for (const MB button : { MB::LEFT, MB::RIGHT, MB::MIDDLE })
			{
				if (WentDown(button))
					InputActions::Consume(button);
			}
		}
		const bool isPressedByMouse = !m_MousePressed.IsNull() && m_MousePressed == hovered;
		if (!isMouseDown)
		{
			if (isPressedByMouse)
				clicked = hovered;
			m_MousePressed = ECS::NullEntity;
		}

		// Keys and gamepads.
		if (buttons.empty())
			m_Focus = ECS::NullEntity;
		else if (!canUse(m_Focus))
			m_Focus = buttons.front()->entity;

		const glm::ivec2 direction = buttons.empty() ? glm::ivec2(0) : GetHeldDirection();
		if (direction != m_Direction)
		{
			// What was already held when the menu came does not move the focus.
			if (direction != glm::ivec2(0) && m_HadButtons)
				MoveFocus(layout, buttons, direction);
			m_NextRepeat = m_HadButtons ? m_Time + FirstRepeat : std::numeric_limits<float>::max();
			m_Direction = direction;
		}
		else if (direction != glm::ivec2(0) && m_Time >= m_NextRepeat)
		{
			MoveFocus(layout, buttons, direction);
			m_NextRepeat = m_Time + NextRepeats;
		}
		m_HadButtons = !buttons.empty();

		if (m_KeyPressed && !IsDown(*m_KeyPressed))
			m_KeyPressed.reset();
		if (!buttons.empty())
		{
			for (const InputSource& key : s_ClickKeys)
			{
				if (clicked.IsNull() && WentDown(key))
				{
					clicked = m_Focus;
					m_KeyPressed = key;
					m_KeyButton = m_Focus;
				}
				InputActions::Consume(key);
			}
			for (const DirectionKey& key : s_DirectionKeys)
				InputActions::Consume(key.source);
			for (const InputSource& source : s_StickSources)
				InputActions::Consume(source);
		}

		// What the buttons show, and what the game asks.
		for (ECS::Entity entity : registry.GetEntitiesWith<UIButtonComponent>())
		{
			UIButtonStateComponent& state = registry.GetOrAdd<UIButtonStateComponent>(entity);
			state.hasFocus = entity == m_Focus;
			state.isPressed = (entity == hovered && isPressedByMouse && isMouseDown) || (m_KeyPressed && entity == m_KeyButton);
			state.wasClicked = entity == clicked;
		}
	}

	void UISystem::MoveFocus(const UILayout& layout, const std::vector<const UILayout::Item*>& buttons, const glm::ivec2& direction)
	{
		const UILayout::Item* pFrom = layout.Find(m_Focus);
		if (!pFrom)
			return;

		// The nearest one in that direction, where being off to the side counts more: a row of small buttons below a wide one is
		// not off to its side. If there is none: the one that is farthest the other way, so a list starts over.
		const glm::vec2 forward(direction);
		const glm::vec2 side(forward.y, forward.x);
		const UILayout::Item* pBest = nullptr;
		const UILayout::Item* pOther = nullptr;
		float bestScore = 0.f;
		float otherScore = 0.f;
		for (const UILayout::Item* pItem : buttons)
		{
			if (pItem == pFrom)
				continue;
			const glm::vec2 offset = pItem->rect.GetCenter() - pFrom->rect.GetCenter();
			const float along = glm::dot(offset, forward);
			const float across = std::abs(glm::dot(offset, side));
			// Of buttons that are side by side, neither is above the other.
			if (std::abs(along) < 1.f || across > std::abs(along) * 4.f)
				continue;
			const float reach = glm::dot(pItem->rect.GetSize() + pFrom->rect.GetSize(), glm::abs(side)) * 0.5f;
			const float score = std::abs(along) + std::max(across - reach, 0.f) * 2.f + across * 0.01f;
			if (along > 0.f)
			{
				if (!pBest || score < bestScore)
				{
					pBest = pItem;
					bestScore = score;
				}
			}
			else if (!pOther || score > otherScore)
			{
				pOther = pItem;
				otherScore = score;
			}
		}
		if (!pBest)
			pBest = pOther;
		if (pBest)
			m_Focus = pBest->entity;
	}
}
