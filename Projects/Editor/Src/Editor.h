#pragma once

#include "RSEngine.h"
#include "Render/ImGuiRenderer.h"
#include "Graphics/RHI/RHI.h"

#include "EditorHistory.h"
#include "Windows/EditorWindow.h"
#include "Scene/Level.h"

#include <functional>
#include <optional>

namespace RS
{
	class GameModule;
}

namespace RSE
{
	// What the user has selected in the editor: one entity, one layer, the level itself (its settings) or nothing.
	struct EditorSelection
	{
		enum class Kind { None, Entity, Layer, Level };

		Kind				kind = Kind::None;
		RS::ECS::Entity		entity;
		RS::LayerId			layer = RS::InvalidLayerId;
		uint64				version = 0;	// Changes every time the selection changes.

		void SelectEntity(RS::ECS::Entity e) { kind = Kind::Entity; entity = e; layer = RS::InvalidLayerId; ++version; }
		void SelectLayer(RS::LayerId id) { kind = Kind::Layer; entity = RS::ECS::NullEntity; layer = id; ++version; }
		void SelectLevel() { kind = Kind::Level; entity = RS::ECS::NullEntity; layer = RS::InvalidLayerId; ++version; }
		void Clear() { if (kind != Kind::None) ++version; kind = Kind::None; entity = RS::ECS::NullEntity; layer = RS::InvalidLayerId; }

		bool IsEntity(RS::ECS::Entity e) const { return kind == Kind::Entity && entity == e; }
		bool IsLayer(RS::LayerId id) const { return kind == Kind::Layer && layer == id; }
		bool IsLevel() const { return kind == Kind::Level; }
	};

	class Editor
	{
	public:
		RS_NO_COPY_AND_MOVE(Editor);
		~Editor() = default;

		static Editor* Get();

		// 'pModule' (may be null) is the game's code. Opens the last level, or the project's start level.
		void Init(RS::GameModule* pModule = nullptr);
		void Release();

		// Where the editor's own files for the active project go (layout, recent levels). Needs a project.
		static std::string GetProjectDataFolder();

		void Update();
		void FixedUpdate();
		void Render();		// Queues the ImGui draw calls. Call inside ImGuiRenderer::Draw.
		void Present();		// Renders ImGui to the window and presents. Call once per frame after Render.

		void Resize(uint32 width, uint32 height);

		// ---------------------------------------------- Level editing ----------------------------------------------
		RS::Level* GetLevel();
		EditorSelection& GetSelection() { return m_Selection; }
		// Whether the level differs from its file (or from a new, empty level). Checked a few times a second.
		bool HasUnsavedChanges() const { return m_HasUnsavedChanges; }

		// Runs 'action' after every window has been drawn this frame. Windows use it to change the level while they
		// iterate over it.
		void Defer(std::function<void()> action) { m_DeferredActions.push_back(std::move(action)); }

		// The layer new root entities go to: the selected layer, the layer of the selected entity, or the first layer
		// (a "Default" layer is created if there is none).
		RS::LayerId GetTargetLayer();
		// Creates an entity, selects it and returns it. A null parent makes a root of GetTargetLayer(). 'worldPosition'
		// places it in the world (converted to the parent's space); otherwise it is at the parent's origin.
		RS::ECS::Entity AddEntity(const std::string& name, bool withSprite, RS::ECS::Entity parent = RS::ECS::NullEntity,
			std::optional<glm::vec3> worldPosition = std::nullopt);
		// AddEntity with a MeshComponent showing 'mesh' ("@Cube", an FBX file, ...), scaled to the size of a new sprite.
		RS::ECS::Entity AddMeshEntity(const std::string& name, const std::string& mesh, RS::ECS::Entity parent = RS::ECS::NullEntity,
			std::optional<glm::vec3> worldPosition = std::nullopt);
		RS::LayerId AddLayer();
		void DeleteSelection();
		void DuplicateSelection();
		// Delete, Ctrl+D. Call from a window that has focus.
		void HandleSelectionShortcuts();
		// Fits the selected entity and its children in the Canvas view (F, from any window).
		void FocusSelection();

		// ----------------------------------------------- Level files -----------------------------------------------
		// These ask to save unsaved changes first, and run after the windows are drawn (Defer).
		// A new, empty level. Without a dimension it is the same kind (2D or 3D) as the open level.
		void NewLevel(std::optional<RS::LevelDimension> dimension = std::nullopt);
		void OpenLevel();							// Asks for a file.
		void OpenLevel(const std::string& path);
		// Saves to the level's file, or asks for one (SaveLevelAs) if it has none. Returns false if not saved.
		bool SaveLevel();
		bool SaveLevelAs();

		// ------------------------------------------------- Playing -------------------------------------------------
		// Runs the level that is open (SceneManager::StartPlaying). It can be edited meanwhile, but not saved, and Stop
		// brings it back as it was. These run after the windows are drawn (Defer).
		void Play();						// Also resumes a paused level.
		void SetPaused(bool paused);
		void StepFrames(uint32 count);		// Pauses, and then runs this many frames, one per frame of the editor.
		void Stop();

		// ----------------------------------------------- Undo history ----------------------------------------------
		// Everything the user changes in the editor can be undone (EditorHistory.h). These run after the windows are
		// drawn (Defer).
		void Undo();
		void Redo();
		void JumpToHistoryStep(size_t index);
		const EditorHistory& GetHistory() const { return m_History; }

	private:
		friend class EditorHistory; // Reads and restores the editor's state.

		Editor() = default;

		void StartPlay();
		void StopPlay();
		void RenderPlayControls();
		// Gives the mouse back when the game is paused or stopped, and to the game when it goes on.
		void UpdateMouseLock();
		void RenderMenuBar();
		void RenderLevelStatus();
		void RenderUnsavedChangesPopup();
		// Ctrl+N/O/S, Ctrl+Shift+S, F and F5-F7, whichever window has focus.
		void HandleGlobalShortcuts();
		// Runs 'action' now if the level has no unsaved changes, otherwise after the user chose to save or discard them.
		// Stops a level that is playing first.
		void RequestLevelChange(std::function<void()> action);
		// Keeps the editor open if the window is closing with unsaved changes, and asks the user instead. Escape stops a
		// level that is playing and does not close the editor.
		void InterceptClose();
		// Closes the editor, after asking about unsaved changes.
		void RequestClose();
		void OnLevelFileChanged();	// After a load or save: recent list and persistent data.
		void LoadRecentLevels();
		void SaveRecentLevels();

		void RegisterEditorWindows();
		void SetupDefaultLayout(ImGuiID dockspaceId);
		void SaveSelectedDockTabs();
		void RestoreSelectedDockTabs();
		void RegisterRemoteCommands();
		void UnregisterRemoteCommands();

		template<class T>
		EditorWindow* RegisterEditorWindow(const std::string& name, bool enabled = false);

		void RenderToastDemo();

		void LoadPersistentData();
		void SavePersistentData();
	private:
		ImGuiDockNodeFlags m_DockspaceFlags = ImGuiDockNodeFlags_PassthruCentralNode;
		std::vector<std::pair<ImGuiID, ImGuiID>> m_SavedDockTabs;	// Dock node -> the tab selected in imgui.ini.
		int m_DockTabRestoreFrames = 3;

		std::vector<EditorWindow*> m_EditorWindows;

		bool m_ShowImGuiDemoWindow;
		bool m_ShowToastDemoWindow;
		inline static const std::string m_sToastDemoWindowName = "Toast Demo";
		inline static const std::string m_sImGuiDemoWindowName = "ImGui Demo";

		static std::string GetPersistentDataPath();
		RS::VMap m_PersistentData;

		EditorSelection m_Selection;
		uint64 m_LevelGeneration = 0;				// SceneManager's, when the selection was last valid.

		std::function<void()> m_PendingLevelChange;	// Waits for the answer of the unsaved changes popup.
		bool m_OpenUnsavedChangesPopup = false;
		bool m_CloseConfirmed = false;				// The user chose to close without saving.
		std::string m_PlayedLevelPath;				// The file of the level when play started.
		uint32 m_PendingSteps = 0;					// StepFrames: frames still to run.
		bool m_RelockMouse = false;					// The game had locked the mouse when it was paused.
		bool m_EscapeStoppedPlay = false;			// Until the key is released: it must not also close the editor.
		bool m_HasUnsavedChanges = false;			// The history checks it when it looks at the level.
		EditorHistory m_History;
		std::vector<std::string> m_RecentLevels;	// Most recent first.
		inline static const char* s_UnsavedChangesPopupName = "Unsaved Changes";
		static constexpr size_t s_MaxRecentLevels = 8;
		std::vector<std::function<void()>> m_DeferredActions;
		uint32 m_CreatedEntityCount = 0;	// Gives new sprites different colors.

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