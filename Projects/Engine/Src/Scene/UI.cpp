#include "PreCompiled.h"
#include "Scene/UI.h"

#include <glm/gtc/matrix_transform.hpp>

namespace RS
{
	const UILayout::Item* UILayout::Find(ECS::Entity entity) const
	{
		for (const Item& item : items)
		{
			if (item.entity == entity)
				return &item;
		}
		return nullptr;
	}

	const UILayout::Item* UILayout::FindAt(const Level& level, const glm::vec2& point) const
	{
		const ECS::Registry& registry = level.GetRegistry();
		for (size_t i = items.size(); i-- > 0;)
		{
			const Item& item = items[i];
			if (item.isVisible && item.rect.Contains(point) &&
				(registry.Has<UIButtonComponent>(item.entity) || registry.Get<UIElementComponent>(item.entity).blocksInput))
				return &item;
		}
		return nullptr;
	}

	namespace UI
	{
		float GetScale(const glm::vec2& pictureSize)
		{
			return std::max(std::min(pictureSize.x / ReferenceSize.x, pictureSize.y / ReferenceSize.y), 1e-4f);
		}

		glm::vec2 GetReferencePicture(float aspect)
		{
			aspect = std::max(aspect, 0.01f);
			return glm::round(glm::max(ReferenceSize, glm::vec2(ReferenceSize.y * aspect, ReferenceSize.x / aspect)));
		}

		UILayout MakeLayout(const Level& level, const glm::vec2& pictureSize, ECS::Entity shown)
		{
			UILayout layout;
			layout.scale = GetScale(pictureSize);
			layout.size = pictureSize / layout.scale;

			const ECS::Registry& registry = level.GetRegistry();
			const UIRect picture{ glm::vec2(0.f), layout.size };
			const auto add = [&](const auto& self, ECS::Entity entity, const Layer& layer, const UIRect& parent, bool isParentVisible) -> void
				{
					UIRect rect = picture; // Of what is not UI, for its children.
					bool isVisible = layer.visible;
					if (const UIElementComponent* pElement = registry.TryGet<UIElementComponent>(entity))
					{
						rect = GetRect(*pElement, parent);
						isVisible = isParentVisible && (pElement->visible || (!shown.IsNull() && level.IsAncestorOf(entity, shown)));
						layout.items.push_back({ entity, rect, parent, isVisible, layer.locked });
					}
					for (ECS::Entity child : level.GetChildren(entity))
						self(self, child, layer, rect, isVisible);
				};
			for (const Layer& layer : level.GetLayers())
			{
				for (ECS::Entity root : layer.roots)
					add(add, root, layer, picture, layer.visible);
			}
			return layout;
		}

		glm::mat4 GetProjection(const UILayout& layout)
		{
			return glm::translate(glm::mat4(1.f), glm::vec3(-1.f, 1.f, 0.f)) * glm::scale(glm::mat4(1.f), glm::vec3(2.f / layout.size.x, -2.f / layout.size.y, 1.f));
		}

		UIRect GetRect(const UIElementComponent& element, const UIRect& parent)
		{
			const glm::vec2 anchorsMin = glm::mix(parent.min, parent.max, element.anchorMin);
			const glm::vec2 anchorsMax = glm::mix(parent.min, parent.max, element.anchorMax);
			const glm::vec2 size = glm::max(anchorsMax - anchorsMin + element.size, glm::vec2(0.f));
			const glm::vec2 min = glm::mix(anchorsMin, anchorsMax, element.pivot) + element.position - element.pivot * size;
			return { min, min + size };
		}

		void SetRect(UIElementComponent& element, const UIRect& parent, const UIRect& rect)
		{
			const glm::vec2 anchorsMin = glm::mix(parent.min, parent.max, element.anchorMin);
			const glm::vec2 anchorsMax = glm::mix(parent.min, parent.max, element.anchorMax);
			element.size = rect.GetSize() - (anchorsMax - anchorsMin);
			element.position = glm::mix(rect.min, rect.max, element.pivot) - glm::mix(anchorsMin, anchorsMax, element.pivot);
		}

		float GetFraction(TextAlign align)
		{
			return align == TextAlign::Left ? 0.f : align == TextAlign::Center ? 0.5f : 1.f;
		}

		float GetFraction(TextVerticalAlign align)
		{
			return align == TextVerticalAlign::Top ? 0.f : align == TextVerticalAlign::Middle ? 0.5f : 1.f;
		}

		TextStyle MakeTextStyle(const TextComponent& text, float wrapWidth)
		{
			return { .font = text.font, .size = text.size, .align = GetFraction(text.align), .wrapWidth = wrapWidth, .lineSpacing = text.lineSpacing };
		}

		glm::vec4 GetButtonColor(const UIButtonComponent& button, const UIButtonStateComponent* pState, const glm::vec4& imageColor)
		{
			if (!button.enabled)
				return button.disabledColor;
			if (pState && pState->isPressed)
				return button.pressedColor;
			return pState && pState->hasFocus ? button.focusColor : imageColor;
		}

		UIRect GetFilledPart(const UIProgressBarComponent& bar, const UIRect& rect)
		{
			const float value = std::clamp(bar.value, 0.f, 1.f);
			UIRect filled = rect;
			switch (bar.direction)
			{
			case UIFillDirection::Left:	filled.min.x = glm::mix(rect.max.x, rect.min.x, value); break;
			case UIFillDirection::Up:	filled.min.y = glm::mix(rect.max.y, rect.min.y, value); break;
			case UIFillDirection::Down:	filled.max.y = glm::mix(rect.min.y, rect.max.y, value); break;
			default:					filled.max.x = glm::mix(rect.min.x, rect.max.x, value); break;
			}
			return filled;
		}
	}
}
