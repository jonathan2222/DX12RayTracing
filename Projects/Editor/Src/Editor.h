#pragma once

#include "RSEngine.h"
#include "Render/ImGuiRenderer.h"
#include "Graphics/RHI/RHI.h"

#include "AssetThumbnails.h"
#include "EditorHistory.h"
#include "ProjectSettings.h"
#include "Windows/EditorWindow.h"
#include "Assets/AssetFiles.h"
#include "Assets/AssetLibrary.h"
#include "Project/BuildJob.h"
#include "Scene/Level.h"
#include "Scene/Prefab.h"
#include "Scene/SceneRenderer.h"

#include <functional>
#include <optional>

namespace RS
{
	class GameModule;
}

namespace RSE
{
	// What the user has selected in the editor: entities, one layer, the level itself (its settings) or nothing.
	struct EditorSelection
	{
		enum class Kind { None, Entity, Layer, Level };

		Kind				kind = Kind::None;
		RS::ECS::Entity		entity;			// The main one: the last that was selected.
		std::vector<RS::ECS::Entity> entities;	// All of them, the main one last.
		RS::LayerId			layer = RS::InvalidLayerId;
		uint64				version = 0;	// Changes every time the selection changes.

		void SelectEntity(RS::ECS::Entity e) { SelectEntities({ e }); }
		// The last becomes the main one. None: clears the selection.
		void SelectEntities(const std::vector<RS::ECS::Entity>& list);
		// Selects it too, or no longer.
		void ToggleEntity(RS::ECS::Entity e);
		void SelectLayer(RS::LayerId id) { Reset(Kind::Layer); layer = id; }
		void SelectLevel() { Reset(Kind::Level); }
		void Clear() { if (kind != Kind::None) Reset(Kind::None); }

		// One of them, not only the main one.
		bool IsEntity(RS::ECS::Entity e) const { return std::find(entities.begin(), entities.end(), e) != entities.end(); }
		bool HasSeveral() const { return entities.size() > 1; }
		bool IsLayer(RS::LayerId id) const { return kind == Kind::Layer && layer == id; }
		bool IsLevel() const { return kind == Kind::Level; }

	private:
		void Reset(Kind newKind) { kind = newKind; entity = RS::ECS::NullEntity; entities.clear(); layer = RS::InvalidLayerId; ++version; }
	};

	class AssetsWindow;
	class Canvas;
	class GameView;
	class MaterialsWindow;

	class Editor
	{
	public:
		// Of the textures in SceneTargets (EditorWindow::AddSceneTargets).
		static constexpr RS::Format SceneColorFormat = RS::Format::RGBA8_UNORM;
		static constexpr RS::Format SceneDepthFormat = RS::Format::D32_FLOAT;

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
		// An entity with a CameraComponent for the level's kind (MakeDefaultCamera). Without a parent it sees what the Canvas
		// shows; otherwise it is at the parent's origin.
		RS::ECS::Entity AddCamera(RS::ECS::Entity parent = RS::ECS::NullEntity);
		// An entity with a light (MakeDefaultLight), in the middle of what the Canvas shows unless a place is given. A
		// directional one shines down at an angle, a spot light straight down.
		RS::ECS::Entity AddLight(RS::LightType type, RS::ECS::Entity parent = RS::ECS::NullEntity,
			std::optional<glm::vec3> worldPosition = std::nullopt);
		// Its range suits the size of what the Canvas shows.
		RS::LightComponent MakeDefaultLight(RS::LightType type) const;
		// Its distances fit what the Canvas shows, for when it is made 3D.
		RS::SoundComponent MakeDefaultSound() const;
		// A menu of the types of light, that adds the one that is clicked.
		void DrawAddLightMenu(RS::ECS::Entity parent = RS::ECS::NullEntity, std::optional<glm::vec3> worldPosition = std::nullopt);
		// An entity with text in the world, a twentieth of what the Canvas shows high.
		RS::ECS::Entity AddText(RS::ECS::Entity parent = RS::ECS::NullEntity, std::optional<glm::vec3> worldPosition = std::nullopt);
		RS::TextComponent MakeDefaultText() const;
		// UI (Scene/UI.h). Its center is at 'point' of the layout, or in the middle of its parent. The Canvas goes to its UI view.
		enum class UIKind { Panel, Image, Text, Button, ProgressBar, Group };
		RS::ECS::Entity AddUI(UIKind kind, RS::ECS::Entity parent = RS::ECS::NullEntity, std::optional<glm::vec2> point = std::nullopt,
			std::optional<glm::vec2> size = std::nullopt);
		// Items of a menu for each kind.
		void DrawAddUIItems(RS::ECS::Entity parent, std::optional<glm::vec2> point = std::nullopt);
		// A menu with them, and with text in the world.
		void DrawAddUIMenu(RS::ECS::Entity parent = RS::ECS::NullEntity, std::optional<glm::vec3> worldPosition = std::nullopt);
		// Opens the Materials window with this material.
		void ShowMaterial(const std::string& material);
		RS::LayerId AddLayer();
		// An instance of a prefab, placed as AddEntity does.
		RS::ECS::Entity AddPrefab(const std::string& prefab, RS::ECS::Entity parent = RS::ECS::NullEntity,
			std::optional<glm::vec3> worldPosition = std::nullopt);
		// A menu of the prefabs in the Prefabs folder, that adds the one that is clicked.
		void DrawAddPrefabMenu(RS::ECS::Entity parent = RS::ECS::NullEntity, std::optional<glm::vec3> worldPosition = std::nullopt);
		void DeleteSelection();
		void DuplicateSelection();
		// Every entity of the visible layers that are not locked.
		void SelectAll();
		// To the clipboard of Windows, as text (EntityGroup::Copy). False if no entity is selected.
		bool CopySelection();
		void CutSelection();
		// Adds what is in the clipboard next to the main selected entity or below it, or to the selected layer, and selects it.
		// 'position' moves the middle of it there.
		std::vector<RS::ECS::Entity> PasteEntities(bool below = false, std::optional<glm::vec3> position = std::nullopt, std::string* pError = nullptr);
		// Delete, Ctrl+A, C, X, V and D. Call from a window that has focus.
		void HandleSelectionShortcuts();
		// Items of a menu for them.
		void DrawSelectionMenuItems(std::optional<glm::vec3> pastePosition = std::nullopt);
		// What an entity that is dragged in the Hierarchy stands for: all that are selected, if it is one of them.
		std::vector<RS::ECS::Entity> GetDragged(RS::ECS::Entity entity) const;
		// Moves those below 'parent', or to the layer. Tells the user if some cannot be moved.
		void MoveDragged(RS::ECS::Entity entity, RS::ECS::Entity parent, RS::LayerId layer);
		// Fits the selected entities and their children in the Canvas view (F, from any window).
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

		// ------------------------------------------------- Prefabs -------------------------------------------------
		// Asks for a file and makes the entity a prefab (SceneManager::CreatePrefab).
		void CreatePrefab(RS::ECS::Entity entity);
		bool CreatePrefab(RS::ECS::Entity entity, const std::string& path);
		// Opens a prefab instead of the level, after asking about unsaved changes. LeavePrefab goes back to that level.
		void OpenPrefab(const std::string& path);
		void LeavePrefab();
		bool CanLeavePrefab() const { return !m_LevelBeforePrefab.empty(); }
		// Applies or reverts overrides of an instance, after the windows are drawn.
		void ChangeOverrides(RS::ECS::Entity root, const RS::PrefabChange& change, bool apply);

		// -------------------------------------------------- Assets --------------------------------------------------
		RS::AssetLibrary& GetAssetLibrary() { return m_AssetLibrary; }
		AssetThumbnails& GetThumbnails() { return m_Thumbnails; }
		// Opens the Assets window with it.
		void ShowAsset(const RS::AssetId& asset);

		struct Placement
		{
			RS::ECS::Entity				parent;
			RS::LayerId					layer = RS::InvalidLayerId;	// For a root. None: GetTargetLayer().
			std::optional<glm::vec3>	world;		// Else at the parent, or in the middle of the Canvas.
			std::optional<glm::vec2>	ui;			// A point of the UI layout: what can be UI becomes UI.
		};
		// Makes an entity that shows, plays or is the asset, and selects it. A material is given to 'parent', and a level is
		// opened. Returns null if there is no new entity.
		RS::ECS::Entity PlaceAsset(const RS::AssetId& asset, const Placement& placement = {});
		// Gives the entity's whole mesh the material. False if it has no mesh.
		bool AssignMaterial(RS::ECS::Entity entity, const std::string& material);

		// Change the files (AssetFiles), and everything in the editor that knows them. Not while a level plays, and only
		// after the windows are drawn (Defer). Renaming is not a step to undo: every step gets the new names.
		bool MoveAsset(const RS::AssetId& asset, const std::string& newName, std::string* pError = nullptr);
		bool DeleteAsset(const RS::AssetId& asset, std::string* pError = nullptr);
		std::vector<RS::AssetId> ImportAssets(const RS::AssetFiles::ImportPlan& plan, RS::AssetFiles::ExistingFiles existing,
			std::vector<std::string>* pErrors = nullptr);

		// ------------------------------------------------- Project -------------------------------------------------
		// Saves them in the project file. Failures are logged too.
		bool SetProjectSettings(const ProjectSettings& settings, std::string* pError = nullptr);

		// Builds the game (GameBuilder) into the folder of the Build Game window, after asking about unsaved changes. The window
		// shows it.
		void RequestBuild();
		bool StartBuild(const std::string& outputFolder, std::string* pError = nullptr);
		bool StartNewGame(const std::string& name, std::string* pError = nullptr);
		RS::BuildJob& GetBuildJob() { return m_BuildJob; }
		// Whether the last job made the editor of a new game, and not a game.
		bool IsBuildOfEditor() const { return m_IsBuildOfEditor; }
		// Opens one of the editor's windows, in front of the others.
		void ShowWindow(const std::string& name);

		// ------------------------------------------------- Playing -------------------------------------------------
		// Runs the level that is open (SceneManager::StartPlaying). It can be edited meanwhile, but not saved, and Stop
		// brings it back as it was. These run after the windows are drawn (Defer).
		void Play();						// Also resumes a paused level.
		void SetPaused(bool paused);
		void StepFrames(uint32 count);		// Pauses, and then runs this many frames, one per frame of the editor.
		void Stop();

		// While the level plays, either the game or the editor has the keyboard and the mouse (Input::SetRoute). Play gives
		// them to the game, if the Game view shows it. Escape, Pause, Stop and other windows give them back to the editor.
		bool GameHasInput() const { return m_GameHasInput; }
		void GiveGameInput();				// Does nothing unless the level is running. Focuses the Game view.
		void TakeInputBack() { m_GameHasInput = false; }
		void OnGameViewNotFocused();		// The Game view calls it every frame it does not have the focus.

		// ------------------------------------------------- Drawing ------------------------------------------------
		// Draws the level for every window.
		const RS::SceneRenderer& GetSceneRenderer() const { return m_SceneRenderer; }
		float GetGameAspect() const;		// Width / height of the picture in the Game view.
		// What a window keeps between sessions, per project.
		RS::VMap& GetWindowData(const std::string& windowName) { return m_PersistentData["Windows"][windowName]; }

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
		void ApplyPaused(bool paused);
		void RenderPlayControls();
		// Routes the input to the game or the editor. The mouse can be locked only while the game has it: it is unlocked when
		// the game loses the input, and locked again when it gets it back.
		void UpdateGameInput();
		void RenderMenuBar();
		void RenderAboutPopup();
		void RenderLevelStatus();
		void RenderUnsavedChangesPopup();
		void RenderNewGamePopup();
		// Tells the user when a build has ended.
		void UpdateBuild();
		// Ctrl+N/O/S, Ctrl+Shift+S, F and F5-F7, whichever window has focus.
		void HandleGlobalShortcuts();
		// Runs 'action' now if the level has no unsaved changes, otherwise after the user chose to save or discard them.
		// Stops a level that is playing first.
		void RequestLevelChange(std::function<void()> action);
		// Keeps the editor open if the window is closing with unsaved changes, and asks the user instead. While a level is
		// playing, Escape takes the input back from the game and does not close the editor.
		void InterceptClose();
		// Closes the editor, after asking about unsaved changes.
		void RequestClose();
		void OnLevelFileChanged();	// After a load or save: recent list and persistent data.
		// New entities without a parent go below the root of a prefab that is open, since it has only one.
		RS::ECS::Entity GetDefaultParent();
		// Calls 'fn', which may replace the level or make entities anew, and selects the same entities again by their ids.
		// 'pRenames' is filled in by 'fn' if it renames assets.
		void KeepSelection(const std::function<void()>& fn, const RS::AssetRenames* pRenames = nullptr);
		// Shows files that changed on the disk. The open level and its prefabs wait until the user is done with an edit.
		void UpdateAssets();
		void LoadRecentLevels();
		void SaveRecentLevels();

		void RegisterEditorWindows();
		void SetupDefaultLayout(ImGuiID dockspaceId);
		// A layout from before the Assets window gets it below the Canvas.
		void DockAssetsWindow(ImGuiID dockspaceId);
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
		Canvas* m_pCanvas = nullptr;				// Two of them.
		GameView* m_pGameView = nullptr;
		MaterialsWindow* m_pMaterials = nullptr;
		AssetsWindow* m_pAssets = nullptr;
		RS::AssetLibrary m_AssetLibrary;
		AssetThumbnails m_Thumbnails;
		bool m_CheckPrefabs = false;				// The files of some changed.
		bool m_CheckLevelFile = false;				// That of the open level changed.
		bool m_DockAssets = false;
		RS::SceneRenderer m_SceneRenderer;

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
		RS::BuildJob m_BuildJob;
		bool m_IsBuildOfEditor = false;
		bool m_WasBuilding = false;
		bool m_OpenNewGamePopup = false;
		bool m_OpenAboutPopup = false;
		std::string m_NewGameName;
		std::string m_PlayedLevelPath;				// The file of the level when play started.
		std::string m_LevelBeforePrefab;			// The file of the level that LeavePrefab opens.
		uint32 m_PendingSteps = 0;					// StepFrames: frames still to run.
		bool m_GameHasInput = false;
		bool m_GiveInputOnResume = false;			// The game had the input when it was paused.
		int m_GameFocusFrames = 0;					// How long the Game view may take to get the focus.
		bool m_ShowCanvasOnStop = false;			// Play brought the Game view in front of it.
		bool m_RelockMouse = false;					// The game had locked the mouse when it lost the input.
		bool m_EscapeHandled = false;				// Until the key is released: it must not also close the editor.
		bool m_IsEscapeForImGui = false;			// A popup was open, or something was being dragged or typed in.
		bool m_HasUnsavedChanges = false;			// The history checks it when it looks at the level.
		EditorHistory m_History;
		std::vector<std::string> m_RecentLevels;	// Most recent first.
		inline static const char* s_UnsavedChangesPopupName = "Unsaved Changes";
		inline static const char* s_NewGamePopupName = "New Game";
		inline static const char* s_AboutPopupName = "About Runestone";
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