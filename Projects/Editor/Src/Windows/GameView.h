#pragma once

#include "EditorWindow.h"
#include "Graphics/RHI/RHI.h"

#include <optional>

namespace RSE
{
	/*
		Shows the level as the player sees it: through its active camera (Scene/Camera.h), also while editing. The toolbar
		sets the aspect ratio of the picture, which is as large as fits in the window, and shows the colliders over it.

		While the level plays, a click on the picture gives the keyboard and the mouse to the game (Editor::GiveGameInput).
		Escape or another window gives them back to the editor.
	*/
	class GameView : public EditorWindow
	{
	public:
		inline static const char* Name = "Game";

		struct AspectRatio
		{
			const char* pName;
			float		value;		// Width / height. 0: the window's.
		};

		GameView(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		virtual void Init() override;
		virtual void Release() override;
		virtual void AddSceneTargets(std::vector<RS::SceneTarget>& targets) override;

		// Width / height of the picture. Before it was shown for the first time: the chosen one, or 16:9.
		float GetPictureAspect() const;
		// Whether it was drawn this frame: open, and not behind another tab.
		bool IsVisible() const { return m_IsVisible; }

		// Undo history: the aspect ratio and whether colliders show.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;

	protected:
		virtual void Update() override;
		virtual void Render() override;

	private:
		void DrawToolbar();
		void CreateRenderTargets(uint32 width, uint32 height);
		bool SetAspect(const std::string& name);	// False if there is no such ratio.
		void RegisterRemoteCommands();
		nlohmann::json GetStateJson() const;

	private:
		RS::RHI::Ref<RS::RHI::Texture>	m_pRenderTarget;
		RS::RHI::Ref<RS::RHI::Texture>	m_pDepthTarget;
		uint32							m_WantedWidth = 0;	// Of the picture; the targets follow in Update().
		uint32							m_WantedHeight = 0;
		size_t							m_Aspect = 0;		// Index in the list of ratios.
		bool							m_IsVisible = false;
		bool							m_ShowColliders = false;
	};
}
