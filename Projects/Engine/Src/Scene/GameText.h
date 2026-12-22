#pragma once

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace RS
{
	/*
		Text on top of the game's picture, from game code. Draw it every frame, in a system's Update:

			SceneManager::Get()->GetText().Draw("Kills: 3", { .position = { 0.03f, 0.1f } });

		It is shown by the player and by the editor's Game view (SceneTarget::pText), not by the Canvas. It is cleared before
		each update of a running game, so it stays while the game is paused.
	*/
	class GameText
	{
	public:
		enum class Align { Left, Center, Right };

		struct Style
		{
			glm::vec2	position = glm::vec2(0.f);	// In the picture: (0, 0) is its top left corner, (1, 1) its bottom right one.
												// Where the text starts, is centered or ends (align), on its baseline.
			float		size = 48.f;				// Pixels in a picture 1080 high. It grows with the picture.
			glm::vec3	color = glm::vec3(1.f);
			Align		align = Align::Left;
		};
		struct Item
		{
			std::string	text;	// ASCII.
			Style		style;
		};

		void Draw(const std::string& text, const Style& style) { m_Items.push_back({ text, style }); }
		void Clear() { m_Items.clear(); }
		const std::vector<Item>& GetItems() const { return m_Items; }

	private:
		std::vector<Item> m_Items;
	};
}
