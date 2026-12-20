#pragma once

#include "Graphics/RHI/RHI.h"
#include "Scene/SpriteRenderer.h"

#include "EditorWindow.h"

namespace RSE
{
	/*
		Shows the open level through a 2D editor camera, and lets the user place and move its entities.

		- Mouse wheel: zoom around the cursor. Middle mouse drag: pan.
		- Left click: select the topmost sprite under the cursor (hidden and locked layers are skipped); drag to move it.
		- Right click: add a sprite or an entity at the cursor, duplicate or delete.
		- F: frame the selected entity. Delete and Ctrl+D as in the Hierarchy.

		The level is rendered in Update() into an offscreen texture that follows the window size; Render() shows it and
		draws the grid and the selection outline on top with ImGui.
	*/
	class Canvas : public EditorWindow
	{
	public:
		Canvas(const std::string& name, bool enabled) : EditorWindow(name, enabled) {}

		virtual void Init() override;
		virtual void Release() override;

	protected:
		virtual void Update() override;
		virtual void Render() override;

	private:
		void CreateRenderTarget(uint32 width, uint32 height);
		void DrawToolbar();
		void HandleInput(const ImVec2& imageMin, const ImVec2& imageSize);
		void DrawGrid(ImDrawList* pDrawList, const ImVec2& imageMin, const ImVec2& imageSize) const;
		void DrawSelection(ImDrawList* pDrawList) const;
		void DrawContextMenu();

		glm::mat4 GetViewProjection(float width, float height) const;
		glm::vec2 ScreenToWorld(const ImVec2& screen) const;
		ImVec2 WorldToScreen(const glm::vec2& world) const;
		RS::ECS::Entity PickEntity(const glm::vec2& world) const;
		// The four corners of the entity's sprite in world space (XY). False if it has no sprite.
		bool GetSpriteCorners(RS::ECS::Entity entity, glm::vec2 outCorners[4]) const;
		void FrameSelection();

		void RegisterRemoteCommands();

	private:
		RS::SpriteRenderer						m_SpriteRenderer;
		RS::RHI::Ref<RS::RHI::Texture>			m_pRenderTarget;

		// Size of the ImGui window content, the render target is resized to it in Update().
		uint32									m_WantedWidth = 0;
		uint32									m_WantedHeight = 0;

		// Editor camera: the world point at the center of the view, and pixels per world unit.
		glm::vec2								m_CameraCenter = glm::vec2(0.f);
		float									m_Zoom = 1.f;
		bool									m_ShowGrid = true;

		// Where the image was drawn last frame, for converting between screen and world.
		ImVec2									m_ImageMin = ImVec2(0, 0);
		ImVec2									m_ImageSize = ImVec2(0, 0);

		RS::ECS::Entity							m_DraggedEntity;
		glm::vec2								m_ContextMenuWorld = glm::vec2(0.f);
	};
}
