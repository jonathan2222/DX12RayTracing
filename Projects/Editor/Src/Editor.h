#pragma once

#include "RSEngine.h"
#include "Render/ImGuiRenderer.h"
#include "Graphics/RHI/RHI.h"

#include "Windows/EditorWindow.h"

namespace RSE
{
	class Editor
	{
	public:
		RS_NO_COPY_AND_MOVE(Editor);
		~Editor() = default;

		static Editor* Get();

		void Init();
		void Release();

		void Update();
		void FixedUpdate();
		void Render();		// Queues the ImGui draw calls. Call inside ImGuiRenderer::Draw.
		void Present();		// Renders ImGui to the window and presents. Call once per frame after Render.

		void Resize(uint32 width, uint32 height);

	private:
		Editor() = default;

		void RenderMenuBar();

		void RegisterEditorWindows();

		template<class T>
		EditorWindow* RegisterEditorWindow(const std::string& name, bool enabled = false);

		void RenderToastDemo();

		void LoadPersistentData();
		void SavePersistentData();
	private:
		ImGuiDockNodeFlags m_DockspaceFlags = ImGuiDockNodeFlags_PassthruCentralNode;

		std::vector<EditorWindow*> m_EditorWindows;

		bool m_ShowImGuiDemoWindow;
		bool m_ShowToastDemoWindow;
		inline static const std::string m_sToastDemoWindowName = "Toast Demo";
		inline static const std::string m_sImGuiDemoWindowName = "ImGui Demo";

		inline static const std::string m_sPersistentDataPath = RS_PROJECT_NAME "/PersistentData.cfg";
		RS::VMap m_PersistentData;

		RS::RHI::Ref<RS::RHI::Texture> m_pWindowTarget; // ImGui is drawn here, then presented. Follows the window size.
	};

	template<class T>
	inline EditorWindow* Editor::RegisterEditorWindow(const std::string& name, bool enabled)
	{
		EditorWindow* pWindow = new T(name, enabled);
		m_EditorWindows.push_back(pWindow);
		return pWindow;
	}
}