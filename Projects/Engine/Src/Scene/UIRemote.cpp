#include "PreCompiled.h"
#include "Scene/UIRemote.h"

#include "Core/Input.h"
#include "Core/Remote/RemoteControl.h"
#include "Scene/SceneManager.h"
#include "Scene/UI.h"

#include <nlohmann/json.hpp>

#include <stdexcept>

namespace RS::UIRemote
{
#if RS_REMOTE_CONTROL_ENABLED
	namespace
	{
		using json = nlohmann::json;

		json GetState(const json& params)
		{
			const Level* pLevel = SceneManager::Get()->GetActiveLevel();
			if (!pLevel)
				throw std::runtime_error("No level is open.");
			glm::vec2 size = Input::Get()->GetViewSize();
			if (const auto it = params.find("size"); it != params.end())
				size = glm::max(glm::vec2(it->at(0).get<float>(), it->at(1).get<float>()), glm::vec2(1.f));
			const bool all = params.value("all", false);

			const UILayout layout = UI::MakeLayout(*pLevel, size);
			const ECS::Registry& registry = pLevel->GetRegistry();
			json elements = json::array();
			for (const UILayout::Item& item : layout.items)
			{
				if (!item.isVisible && !all)
					continue;
				const glm::vec2 min = item.rect.min * layout.scale;
				const glm::vec2 max = item.rect.max * layout.scale;
				json element{ {"id", pLevel->GetId(item.entity)}, {"name", pLevel->GetEntityName(item.entity)}, {"min", { min.x, min.y }}, {"max", { max.x, max.y }} };
				if (all)
					element["visible"] = item.isVisible;
				if (const TextComponent* pText = registry.TryGet<TextComponent>(item.entity))
					element["text"] = pText->text;
				if (const UIProgressBarComponent* pBar = registry.TryGet<UIProgressBarComponent>(item.entity))
					element["value"] = pBar->value;
				if (const UIButtonComponent* pButton = registry.TryGet<UIButtonComponent>(item.entity))
				{
					const UIButtonStateComponent* pState = registry.TryGet<UIButtonStateComponent>(item.entity);
					element["button"] = json{ {"action", pButton->action}, {"enabled", pButton->enabled}, {"focus", pState && pState->hasFocus}, {"pressed", pState && pState->isPressed} };
				}
				elements.push_back(std::move(element));
			}
			return json{ {"size", { size.x, size.y }}, {"scale", layout.scale}, {"elements", std::move(elements)} };
		}
	}
#endif

	void RegisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::RegisterCommand({ "ui.state",
			"The visible elements of the level's UI, those on top last: where they are in the game's picture in pixels, with their text, "
			"the value of a progress bar, and whether a button has the focus. 'all' gives the hidden ones too. 'size' gives them for a picture of another size, "
			"for example [1280, 720]. To use the UI, see input.simulate: the arrow keys and Enter.",
			R"({"type":"object","properties":{"all":{"type":"boolean"},"size":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2}}})" },
			[](const json& params, RemoteControl::Reply reply) { reply.Ok(GetState(params)); });
#endif
	}

	void UnregisterCommands()
	{
#if RS_REMOTE_CONTROL_ENABLED
		RemoteControl::UnregisterCommand("ui.state");
#endif
	}
}
