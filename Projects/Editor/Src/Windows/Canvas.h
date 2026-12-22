#pragma once

#include "Graphics/RHI/RHI.h"
#include "Render/MeshAsset.h"

#include "EditorCamera.h"
#include "EditorWindow.h"
#include "Scene/Level.h"
#include "UIEditing.h"

#include <nlohmann/json_fwd.hpp>

namespace RSE
{
	/*
		Shows the open level and lets the user place and move its entities. The level is 3D (a sprite is a flat
		rectangle placed by its entity's 3D transform); the toolbar switches the camera between a 2D and a 3D view.

		Both views:
		- Mouse wheel: zoom around the cursor. Middle mouse drag: pan.
		- Left click: select the sprite or mesh under the cursor (hidden and locked layers are skipped), or the marker
		  of an entity without a sprite. Drag to move it, parallel to the view.
		- The selected entity shows a gizmo: W move, E rotate, R scale. Hold Ctrl to snap.
		- Right click: add a sprite or an entity at the cursor, duplicate or delete.
		- F (in any editor window): focus the selected entity, fitting it and its children in the view. Delete and
		  Ctrl+D as in the Hierarchy.

		UI view: only the level's UI (Scene/UI.h), in a picture with the shape of the Game window's. UIEditing.h tells how to
		change it. The camera of the level is kept meanwhile. Focusing an element of the UI also switches to it.

		When a level opens, the view switches to the level's kind (LevelSettings: 2D or 3D) and frames all of it. It
		switches again when that setting changes.

		2D view (EditorCamera::Mode::View2D): orthographic, looking down -Z. Sprites are drawn in the level's draw order.
		Right drag pans. The gizmo works in the XY plane.

		3D view: perspective, with the grid on the XZ plane (Y up). Sprites are sorted by depth and depth tested. Right drag or Alt + left drag orbits,
		Shift + right drag pans, and W/A/S/D/Q/E move the camera while the right button is held.

		Render() shows an offscreen texture (it follows the window size, in Update()) and draws the grid, the selection
		outline and the gizmo on top with ImGui. The editor draws the level into the texture (AddSceneTargets) after every
		window and deferred edit of the frame: the image then uses the same camera and transforms as the overlays, so
		nothing lags behind the camera or the gizmo.

		Entities with a CameraComponent show a camera icon. The camera the Game view uses shows what it sees faintly, and a
		selected one clearly.

		The collider of the selected entity shows its outline, and with "Colliders" on, every collider does (ColliderOverlay.h).
	*/
	class Canvas : public EditorWindow
	{
	public:
		enum class GizmoOperation { Translate, Rotate, Scale };

		Canvas(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		virtual void Init() override;
		virtual void Release() override;

		// Fits the selected entity, with its children, in the view. Does nothing without a selected entity.
		void FrameSelection();
		// Fits every entity of the visible layers in the view (all layers if those are empty). An empty level resets
		// the view.
		void FrameLevel();
		// Puts an entity with a CameraComponent where the view is, so it sees the same: its position, its rotation and, if it
		// is orthographic, its size.
		void AlignCameraToView(RS::ECS::Entity camera);
		// Of the level, also while the UI is shown.
		const EditorCamera& GetCamera() const { return m_IsUI ? m_OtherCamera : m_Camera; }
		bool Is2D() const { return GetCamera().Is2D(); }
		// Switches to the UI view.
		void ShowUI();
		virtual void AddSceneTargets(std::vector<RS::SceneTarget>& targets) override;

		// Undo history: the camera, the gizmo settings and what is shown.
		virtual nlohmann::json GetHistoryState() const override;
		virtual void SetHistoryState(const nlohmann::json& state) override;
		virtual std::string DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const override;

	protected:
		virtual void Update() override;
		virtual void Render() override;

	private:
		// A world space box that grows to hold points.
		struct Bounds
		{
			glm::vec3 min = glm::vec3(FLT_MAX);
			glm::vec3 max = glm::vec3(-FLT_MAX);

			bool IsValid() const { return min.x <= max.x; }
			void Add(const glm::vec3& point) { min = glm::min(min, point); max = glm::max(max, point); }
		};

		struct PickResult
		{
			RS::ECS::Entity	entity;
			glm::vec3		point = glm::vec3(0.f);	// Where the ray hit, in world space.
		};

		void CreateRenderTargets(uint32 width, uint32 height);
		void DrawToolbar();
		void HandleInput(bool hovered, bool active);
		void HandleShortcuts();
		void DrawGrid(ImDrawList* pDrawList) const;
		void DrawEntityMarkers(ImDrawList* pDrawList) const;
		// The edges of what a camera sees.
		void DrawCameraFrustum(ImDrawList* pDrawList, RS::ECS::Entity camera, ImU32 color, float thickness) const;
		void DrawSelection(ImDrawList* pDrawList) const;
		void DrawGizmo();
		void DrawContextMenu();
		void SetCameraMode(EditorCamera::Mode mode);	// Leaves the UI view.
		void SetUI(bool ui);
		void FrameUI();					// Fits the whole picture in the UI view.
		void DrawUIContextItems();
		RS::ECS::Entity GetSelectedElement() const;		// Null if what is selected is no UI.

		// Draws a world space line, cut where it goes behind the camera.
		void DrawWorldLine(ImDrawList* pDrawList, const glm::mat4& viewProjection, const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness = 1.f) const;
		glm::vec2 ScreenToViewport(const ImVec2& screen) const;
		ImVec2 ViewportToScreen(const glm::vec2& viewport) const;
		// The point under the cursor on the ground plane (Z = 0 in 2D, Y = 0 in 3D), or the camera's focus if the ray
		// misses it.
		glm::vec3 GetPointOnGround(const glm::vec2& viewportPixel) const;
		PickResult PickEntity(const glm::vec2& viewportPixel) const;
		// What the entity shows in its local XY plane: its sprite and its text. False if it has neither, or is UI.
		static bool GetFlatBounds(const RS::ECS::Registry& registry, RS::ECS::Entity entity, glm::vec2& outMin, glm::vec2& outMax);
		// The four corners of that in world space.
		bool GetFlatCorners(RS::ECS::Entity entity, glm::vec3 outCorners[4]) const;
		// The CPU copy of a mesh for picking, loaded the first time it is asked for. Null if it cannot be loaded.
		const RS::MeshAsset* GetPickMesh(const std::string& name) const;
		bool IsEntityEditable(RS::ECS::Entity entity) const;
		// Adds what the entity shows to 'bounds': its sprite, its mesh's bounding box, or just its position if it has
		// neither. With 'withChildren', its descendants too.
		void AddEntityBounds(const RS::Level& level, RS::ECS::Entity entity, Bounds& bounds, bool withChildren) const;
		void FitBounds(const Bounds& bounds);
		// Follows the level: a new or loaded level, or a changed 2D/3D setting, switches the view and frames it.
		void FollowLevel();
		// Writes a new world matrix of an entity back to its TransformComponent.
		void SetWorldMatrix(RS::ECS::Entity entity, const glm::mat4& world, GizmoOperation operation);

		void RegisterRemoteCommands();
		// The view as the editor.canvas_view and editor.frame commands answer it.
		nlohmann::json GetViewJson() const;

	private:
		bool									m_IsVisible = false;		// Drawn this frame: open and not behind another tab.
		RS::RHI::Ref<RS::RHI::Texture>			m_pRenderTarget;
		RS::RHI::Ref<RS::RHI::Texture>			m_pDepthTarget;

		// Size of the ImGui window content, the render targets are resized to it in Update().
		uint32									m_WantedWidth = 0;
		uint32									m_WantedHeight = 0;

		EditorCamera							m_Camera;
		EditorCamera							m_OtherCamera;				// Of the UI, or of the level while the UI is shown.
		bool									m_IsUI = false;				// The UI view.
		bool									m_WasUIFramed = false;
		UIEditing								m_UIEditing;
		bool									m_ShowGrid = true;
		bool									m_ShowColliders = false;	// Of every entity. The selected one's always shows.
		uint64									m_LevelGeneration = 0;		// SceneManager's, of the level the view was set up for.
		std::string								m_LevelPath;				// Its file.
		RS::LevelDimension						m_LevelDimension = RS::LevelDimension::ThreeD;

		// Where the image was drawn last frame, for converting between screen and viewport pixels.
		ImVec2									m_ImageMin = ImVec2(0, 0);
		ImVec2									m_ImageSize = ImVec2(0, 0);

		// Dragging an entity with the left mouse button: it follows the cursor on a plane facing the camera.
		RS::ECS::Entity							m_DraggedEntity;
		glm::vec3								m_DragPlanePoint = glm::vec3(0.f);
		glm::vec3								m_DragPlaneNormal = glm::vec3(0.f, 0.f, 1.f);
		bool									m_Orbiting = false;	// Alt + left drag.

		glm::vec3								m_ContextMenuWorld = glm::vec3(0.f);
		glm::vec2								m_ContextMenuUI = glm::vec2(0.f);

		// Meshes by MeshComponent name, on the CPU, for picking (the MeshRegistry keeps only the GPU copy). Null
		// entries are meshes that could not be loaded, so they are not tried again.
		mutable std::unordered_map<std::string, std::shared_ptr<const RS::MeshAsset>> m_PickMeshes;

		// Gizmo of the selected entity.
		GizmoOperation							m_GizmoOperation = GizmoOperation::Translate;
		bool									m_GizmoLocal = false;		// Axes of the entity instead of the world.
		bool									m_GizmoSnap = false;		// Ctrl inverts it while held.
		float									m_SnapTranslate = 10.f;		// World units.
		float									m_SnapRotate = 15.f;		// Degrees.
		float									m_SnapScale = 0.1f;
		bool									m_GizmoHot = false;			// The mouse was over the gizmo, or it was in use, last frame.
	};
}
