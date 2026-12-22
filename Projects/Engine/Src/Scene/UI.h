#pragma once

#include "Render/FontCache.h"
#include "Scene/Components.h"
#include "Scene/Level.h"

#include <glm/glm.hpp>

#include <vector>

namespace RS
{
	// (0, 0) is the top left corner of the picture, and Y goes down.
	struct UIRect
	{
		glm::vec2 min = glm::vec2(0.f);
		glm::vec2 max = glm::vec2(0.f);

		glm::vec2 GetSize() const { return max - min; }
		glm::vec2 GetCenter() const { return (min + max) * 0.5f; }
		bool Contains(const glm::vec2& point) const { return point.x >= min.x && point.y >= min.y && point.x < max.x && point.y < max.y; }
	};

	// Where every element of a level's UI is in a picture. In pixels of a picture of UI::ReferenceSize.
	struct UILayout
	{
		struct Item
		{
			ECS::Entity	entity;
			UIRect		rect;
			UIRect		parentRect;			// The parent element's, or the picture's.
			bool		isVisible = true;	// So are its layer and its ancestors.
			bool		isLocked = false;	// Its layer is.
		};

		float				scale = 1.f;	// Pixels of the picture per unit.
		glm::vec2			size = glm::vec2(0.f);	// Of the picture. At least UI::ReferenceSize.
		std::vector<Item>	items;			// In draw order: later ones are on top.

		const Item* Find(ECS::Entity entity) const;
		// The visible element on top at this point that stops the mouse: a button, or one that blocks input. Null if none.
		const Item* FindAt(const Level& level, const glm::vec2& point) const;
	};

	/*
		The game's UI: entities with a UIElementComponent (Scene/Components.h). What it shows are other components of the
		entity: UIImageComponent, UIProgressBarComponent, UIButtonComponent and TextComponent. SpriteRenderer::ExtractUI
		draws it on top of the level. UISystem (Scene/UISystem.h) says what the player clicks.

		Lengths are pixels in a picture of ReferenceSize. In another size everything is scaled, so that the picture is at least
		as large as ReferenceSize in both directions. A wider or taller one has more room, which the anchors use.
	*/
	namespace UI
	{
		inline constexpr glm::vec2 ReferenceSize(1920.f, 1080.f);

		float GetScale(const glm::vec2& pictureSize);	// In pixels.
		// 'shown': for an editor. Its hidden ancestors and itself count as visible.
		UILayout MakeLayout(const Level& level, const glm::vec2& pictureSize, ECS::Entity shown = ECS::NullEntity);
		// The size of a picture of this shape (width / height) whose scale is 1, in whole pixels.
		glm::vec2 GetReferencePicture(float aspect);
		// Takes the space of a layout to a picture that shows all of it.
		glm::mat4 GetProjection(const UILayout& layout);

		UIRect GetRect(const UIElementComponent& element, const UIRect& parent);
		// Changes the position and the size, so that the element is there. Its anchors stay.
		void SetRect(UIElementComponent& element, const UIRect& parent, const UIRect& rect);

		// 0, 0.5 or 1.
		float GetFraction(TextAlign align);
		float GetFraction(TextVerticalAlign align);
		TextStyle MakeTextStyle(const TextComponent& text, float wrapWidth);
		// The color of the button's image. 'pState' may be null.
		glm::vec4 GetButtonColor(const UIButtonComponent& button, const UIButtonStateComponent* pState, const glm::vec4& imageColor);
		UIRect GetFilledPart(const UIProgressBarComponent& bar, const UIRect& rect);
	}
}
