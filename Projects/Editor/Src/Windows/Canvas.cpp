#include "PreCompiled.h"
#include "Canvas.h"

#include "../Editor.h"
#include "AssetWidgets.h"
#include "BoneOverlay.h"
#include "LightOverlay.h"
#include "EditorWidgets.h"
#include "Core/Display.h"
#include "Core/Remote/RemoteControl.h"
#include "GUI/IconsFontAwesome6.h"
#include "Physics/ColliderGeometry.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Scene/AnimationSystem.h"
#include "Scene/Camera.h"
#include "Scene/EntityGroup.h"
#include "Scene/SceneManager.h"
#include "Scene/SceneRemote.h"
#include "Scene/SceneRenderer.h"
#include "Scene/Systems.h"
#include "Scene/TransformMath.h"

#include <ImGuizmo.h>
#include <imgui_internal.h> // ImGui::GetActiveID
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

using namespace RS;

namespace
{
	const glm::vec3 s_ClearColor(0.12f, 0.11f, 0.15f);
	const float s_MarkerPickRadius = 8.f;	// Pixels.
	const float s_CameraPickRadius = 12.f;
	const float s_CameraHeight2D = 1000.f;	// Where AlignCameraToView puts a camera above the XY plane.
	const ImU32 s_SelectionColor = IM_COL32(255, 170, 40, 255);
	const ImU32 s_AlsoSelectedColor = IM_COL32(255, 205, 130, 200);	// Not the main one.

	// Where a ray crosses a plane, as a distance along the ray. False if it is parallel or the plane is behind.
	bool IntersectPlane(const RSE::Ray& ray, const glm::vec3& planePoint, const glm::vec3& planeNormal, float& outT)
	{
		const float denominator = glm::dot(ray.direction, planeNormal);
		if (std::abs(denominator) < 1e-6f)
			return false;
		outT = glm::dot(planePoint - ray.origin, planeNormal) / denominator;
		return outT >= 0.f;
	}

	// Where a ray enters an axis aligned box, as a distance along the ray (0 if it starts inside). False if it misses.
	bool IntersectBox(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& boxMin, const glm::vec3& boxMax, float& outT)
	{
		float tMin = 0.f;
		float tMax = std::numeric_limits<float>::max();
		for (int axis = 0; axis < 3; ++axis)
		{
			if (std::abs(direction[axis]) < 1e-12f)
			{
				if (origin[axis] < boxMin[axis] || origin[axis] > boxMax[axis])
					return false;
				continue;
			}
			const float inverse = 1.f / direction[axis];
			float t0 = (boxMin[axis] - origin[axis]) * inverse;
			float t1 = (boxMax[axis] - origin[axis]) * inverse;
			if (t0 > t1)
				std::swap(t0, t1);
			tMin = std::max(tMin, t0);
			tMax = std::min(tMax, t1);
			if (tMin > tMax)
				return false;
		}
		outT = tMin;
		return true;
	}

	// Where a ray hits a triangle from either side, as a distance along the ray (Moller-Trumbore).
	bool IntersectTriangle(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float& outT)
	{
		const glm::vec3 edge1 = b - a;
		const glm::vec3 edge2 = c - a;
		const glm::vec3 p = glm::cross(direction, edge2);
		const float determinant = glm::dot(edge1, p);
		if (std::abs(determinant) < 1e-12f)
			return false;
		const float inverse = 1.f / determinant;
		const glm::vec3 s = origin - a;
		const float u = glm::dot(s, p) * inverse;
		if (u < 0.f || u > 1.f)
			return false;
		const glm::vec3 q = glm::cross(s, edge1);
		const float v = glm::dot(direction, q) * inverse;
		if (v < 0.f || u + v > 1.f)
			return false;
		outT = glm::dot(edge2, q) * inverse;
		return outT >= 0.f;
	}

	// The nearest hit of a ray (in the mesh's space) on a mesh, as it is seen: 'pPose' is null if it is not animated.
	// 'bounds' are around it. They come first, so most misses cost one box test.
	bool IntersectMesh(const glm::vec3& origin, const glm::vec3& direction, const RS::MeshAsset& mesh, const RS::SkeletalPoseComponent* pPose, const RS::Bounds& bounds, float& outT)
	{
		float t = 0.f;
		if (!IntersectBox(origin, direction, bounds.min, bounds.max, t))
			return false;
		const std::vector<glm::vec3> posed = pPose ? mesh.GetPosedPositions(pPose->matrices) : std::vector<glm::vec3>();
		const std::vector<glm::vec3>& positions = pPose ? posed : mesh.positions;
		bool hit = false;
		outT = std::numeric_limits<float>::max();
		for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
		{
			if (IntersectTriangle(origin, direction, positions[mesh.indices[i]], positions[mesh.indices[i + 1]],
				positions[mesh.indices[i + 2]], t) && t < outT)
			{
				outT = t;
				hit = true;
			}
		}
		return hit;
	}

	nlohmann::json CameraToJson(const RSE::EditorCamera& camera)
	{
		return {
			{"mode", camera.Is2D() ? "2d" : "3d"},
			{"center", { camera.center.x, camera.center.y }},
			{"zoom", camera.zoom},
			{"target", { camera.target.x, camera.target.y, camera.target.z }},
			{"distance", camera.distance},
			{"yaw", camera.yaw},
			{"pitch", camera.pitch},
		};
	}

	void CameraFromJson(RSE::EditorCamera& camera, const nlohmann::json& c)
	{
		// The mode first: switching converts between the views' values, which are then set as they were.
		camera.SetMode(c.value("mode", std::string("3d")) == "2d" ? RSE::EditorCamera::Mode::View2D : RSE::EditorCamera::Mode::View3D);
		if (c.contains("center")) camera.center = glm::vec2(c["center"][0].get<float>(), c["center"][1].get<float>());
		if (c.contains("zoom")) camera.zoom = c["zoom"].get<float>();
		if (c.contains("target")) camera.target = glm::vec3(c["target"][0].get<float>(), c["target"][1].get<float>(), c["target"][2].get<float>());
		if (c.contains("distance")) camera.distance = c["distance"].get<float>();
		if (c.contains("yaw")) camera.yaw = c["yaw"].get<float>();
		if (c.contains("pitch")) camera.pitch = c["pitch"].get<float>();
		camera.Validate();
	}

	const char* ToString(RSE::Canvas::GizmoOperation operation)
	{
		switch (operation)
		{
		case RSE::Canvas::GizmoOperation::Rotate: return "rotate";
		case RSE::Canvas::GizmoOperation::Scale: return "scale";
		default: return "translate";
		}
	}
}

void RSE::Canvas::Init()
{
	RS_ASSERT(RHI::GetDevice(), "Canvas: the RHI device must be created before the editor windows.");
	CreateRenderTargets(std::max(Display::Get()->GetWidth(), 1u), std::max(Display::Get()->GetHeight(), 1u));
	RegisterRemoteCommands();
}

void RSE::Canvas::Release()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::UnregisterCommand("editor.canvas_view");
	RemoteControl::UnregisterCommand("editor.gizmo");
	RemoteControl::UnregisterCommand("editor.frame");
	RemoteControl::UnregisterCommand("editor.align_camera");
#endif
	// The device keeps the GPU objects alive until the GPU is done with them.
	m_pRenderTarget.reset();
	m_pDepthTarget.reset();
}

void RSE::Canvas::Update()
{
	if (!m_pRenderTarget)
		return;

	// Follow the size of the window.
	if (m_WantedWidth > 0 && m_WantedHeight > 0 &&
		(m_WantedWidth != m_pRenderTarget->GetWidth() || m_WantedHeight != m_pRenderTarget->GetHeight()))
	{
		CreateRenderTargets(m_WantedWidth, m_WantedHeight);
	}
}

void RSE::Canvas::AddSceneTargets(std::vector<SceneTarget>& targets)
{
	if (!m_pRenderTarget || !m_IsVisible)
		return;
	// The camera keeps the size on screen (Render), so the overlays match; the target catches up next frame.
	SceneTarget target;
	target.name = "Canvas";
	target.view = m_Camera.GetSceneView(s_ClearColor);
	target.pColor = m_pRenderTarget;
	target.pDepth = m_pDepthTarget;
	if (m_ShowGrid)
	{
		target.grid = SceneGrid{};
		if (m_Camera.Is2D()) // The XY plane, seen along the third axis.
			target.grid = SceneGrid{ glm::vec3(1.f, 0.f, 0.f), glm::vec3(0.f, 1.f, 0.f), false };
	}
	if (m_IsUI)
	{
		target.drawLevel = false;
		target.ui = UIView{ UI::GetReferencePicture(Editor::Get()->GetGameAspect()),
			m_Camera.GetViewProjection() * glm::scale(glm::mat4(1.f), glm::vec3(1.f, -1.f, 1.f)), GetSelectedElement() };
	}
	targets.push_back(std::move(target));
}

void RSE::Canvas::Render()
{
	m_IsVisible = false;
	ImGuizmo::BeginFrame();

	// While the mouse is over the gizmo the window must not move, so dragging a handle does not drag the window.
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
	const bool visible = ImGui::Begin(m_Name.c_str(), nullptr, ImGuiWindowFlags_MenuBar | (m_GizmoHot ? ImGuiWindowFlags_NoMove : 0));
	ImGui::PopStyleVar();
	if (!visible)
	{
		m_GizmoHot = false;
		ImGui::End();
		return;
	}

	DrawToolbar();

	const ImVec2 imageMin = ImGui::GetCursorScreenPos();
	const ImVec2 imageSize = ImGui::GetContentRegionAvail();
	m_WantedWidth = (uint32)std::max(imageSize.x, 0.f);
	m_WantedHeight = (uint32)std::max(imageSize.y, 0.f);
	if (imageSize.x < 1.f || imageSize.y < 1.f)
	{
		m_GizmoHot = false;
		ImGui::End();
		return;
	}

	if (m_pRenderTarget)
		ImGui::Image(ImGuiRenderer::Get()->GetImTextureID(m_pRenderTarget), imageSize);
	else
		ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "Canvas render target is missing, see the log.");

	m_IsVisible = true;
	m_ImageMin = imageMin;
	m_ImageSize = imageSize;
	// The render target follows the window a frame late; the camera uses the size that is on screen.
	m_Camera.SetViewportSize(imageSize.x, imageSize.y);
	m_OtherCamera.SetViewportSize(imageSize.x, imageSize.y);
	FollowLevel();
	if (m_IsUI && !m_WasUIFramed)
		FrameUI();

	// One button over the whole image takes the mouse, so dragging does not move the window. It is left out while the
	// mouse is over the gizmo (unless a drag that started on it is going on): the gizmo only takes a click when no
	// other item is hovered.
	const ImGuiID inputId = ImGui::GetID("CanvasInput");
	const bool submitInput = !m_GizmoHot || ImGui::GetActiveID() == inputId || ImGui::GetDragDropPayload();
	bool active = false;
	if (submitInput)
	{
		ImGui::SetCursorScreenPos(imageMin);
		ImGui::InvisibleButton("CanvasInput", imageSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
		active = ImGui::IsItemActive();
		HandleAssetDrop(ImGui::GetIO().MousePos);
	}
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const bool mouseInImage = mouse.x >= imageMin.x && mouse.y >= imageMin.y && mouse.x < imageMin.x + imageSize.x && mouse.y < imageMin.y + imageSize.y;
	// Also while the input button is held: by default a window does not count as hovered while one of its items is active.
	const bool hovered = mouseInImage && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
	HandleInput(hovered, active);
	DrawContextMenu();

	ImDrawList* pDrawList = ImGui::GetWindowDrawList();
	pDrawList->PushClipRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), true);
	Level* pShownLevel = Editor::Get()->GetLevel();
	if (m_IsUI && pShownLevel)
		m_UIEditing.Draw({ imageMin, m_Camera }, *pShownLevel, pDrawList);
	else if (!m_IsUI)
		DrawEntityMarkers(pDrawList);
	if (Level* pLevel = m_IsUI ? nullptr : pShownLevel)
	{
		const WorldOverlay overlay{ pDrawList, m_Camera.GetViewProjection(), imageMin, imageSize };
		const EditorSelection& selection = Editor::Get()->GetSelection();
		if (m_ShowColliders)
			DrawColliders(overlay, *pLevel);
		for (const ECS::Entity entity : selection.entities)
		{
			if (!pLevel->IsValid(entity))
				continue;
			DrawCollider(overlay, *pLevel, entity, 2.f);
			DrawLight(overlay, *pLevel, entity, 1.5f);
			DrawSound(overlay, *pLevel, entity, 1.5f);
			DrawBones(overlay, *pLevel, entity);
		}
	}
	if (!m_IsUI)
		DrawSelection(pDrawList);
	if (m_IsBox && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
	{
		const ImVec2 start = ViewportToScreen(m_BoxStart);
		const ImVec2 min(std::min(start.x, mouse.x), std::min(start.y, mouse.y)), max(std::max(start.x, mouse.x), std::max(start.y, mouse.y));
		pDrawList->AddRectFilled(min, max, IM_COL32(255, 170, 40, 28));
		pDrawList->AddRect(min, max, s_SelectionColor);
	}
	if (Level* pLevel = Editor::Get()->GetLevel(); pLevel && pLevel->GetEntityCount() == 0 && !m_IsUI)
	{
		const char* pHint = "Right-click to add a sprite, or use the Hierarchy.";
		const ImVec2 textSize = ImGui::CalcTextSize(pHint);
		pDrawList->AddText(ImVec2(imageMin.x + (imageSize.x - textSize.x) * 0.5f, imageMin.y + imageSize.y * 0.5f - textSize.y),
			IM_COL32(200, 200, 200, 160), pHint);
	}
	if (SceneManager::Get()->IsPlaying())
	{
		const ImU32 color = ImGui::GetColorU32(Widgets::PlayColor(SceneManager::Get()->IsPaused()));
		pDrawList->AddRect(imageMin, ImVec2(imageMin.x + imageSize.x, imageMin.y + imageSize.y), color, 0.f, 0, 4.f);
	}
	if (!m_IsUI)
		DrawAxes(pDrawList);
	pDrawList->PopClipRect();

	DrawGizmo();

	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		HandleShortcuts();

	ImGui::End();
}

void RSE::Canvas::DrawToolbar()
{
	if (!ImGui::BeginMenuBar())
		return;

	Editor* pEditor = Editor::Get();
	const ImVec4 activeColor = ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive);
	const auto toggleButton = [&](const char* pLabel, bool selected) -> bool
		{
			if (selected)
				ImGui::PushStyleColor(ImGuiCol_Button, activeColor);
			const bool pressed = ImGui::Button(pLabel);
			if (selected)
				ImGui::PopStyleColor();
			return pressed;
		};

	if (toggleButton("2D", !m_IsUI && m_Camera.Is2D()))
		SetCameraMode(EditorCamera::Mode::View2D);
	ImGui::SetItemTooltip("Orthographic view of the XY plane, sprites in draw order.");
	if (toggleButton("3D", !m_IsUI && !m_Camera.Is2D()))
		SetCameraMode(EditorCamera::Mode::View3D);
	ImGui::SetItemTooltip("Perspective view. Right drag or Alt + left drag: orbit. Shift + right drag: pan.\nHold the right button and use W/A/S/D/Q/E to fly.");
	if (toggleButton("UI", m_IsUI))
		SetUI(true);
	ImGui::SetItemTooltip("The game's UI alone, in a picture with the shape of the Game window's.\nClick to select, drag to move, and drag the handles to resize. Right-click to add.");
	ImGui::Separator();
	if (m_IsUI)
	{
		if (ImGui::Button(ICON_FA_EXPAND " Frame Picture"))
			FrameUI();
		if (ImGui::Button(ICON_FA_CROSSHAIRS " Focus"))
			FrameSelection();
		ImGui::SetItemTooltip("Fit the selected element in the view (F, in any editor window).");
		ImGui::Checkbox("Grid", &m_ShowGrid);
		ImGui::Checkbox("Snap", &m_GizmoSnap);
		ImGui::SetItemTooltip("Snap to %.0f units. Hold Ctrl to toggle while dragging.", m_SnapTranslate);
		ImGui::Separator();
		const glm::vec2 picture = UI::GetReferencePicture(pEditor->GetGameAspect());
		ImGui::TextDisabled("Zoom %.0f%%  |  %.0f x %.0f", m_Camera.zoom * 100.f, picture.x, picture.y);
		if (ImGui::IsWindowHovered())
		{
			const glm::vec2 point = UIEditing::View{ m_ImageMin, m_Camera }.ToUI(ImGui::GetMousePos());
			ImGui::TextDisabled("|  %.0f, %.0f", point.x, point.y);
		}
		ImGui::EndMenuBar();
		return;
	}

	if (ImGui::Button(ICON_FA_CIRCLE_PLUS " Sprite"))
	{
		const glm::vec3 position = m_Camera.GetFocus();
		pEditor->Defer([pEditor, position]() { pEditor->AddEntity("Sprite", true, ECS::NullEntity, position); });
	}
	ImGui::SetItemTooltip("Add a sprite in the middle of the view, to the selected layer.");
	if (ImGui::Button(ICON_FA_CUBE " Mesh"))
	{
		const glm::vec3 position = m_Camera.GetFocus();
		pEditor->Defer([pEditor, position]() { pEditor->AddMeshEntity("Cube", "@Cube", ECS::NullEntity, position); });
	}
	ImGui::SetItemTooltip("Add a cube (a MeshComponent with the built-in mesh @Cube) in the middle of the view, to the selected layer.\n"
		"Its Mesh field takes @Cube, @Sphere, @Plane or an FBX file in the Models folder.");
	if (ImGui::Button(ICON_FA_EXPAND " Frame Level"))
		FrameLevel();
	ImGui::SetItemTooltip("Fit every entity of the visible layers in the view.");
	if (ImGui::Button(ICON_FA_CROSSHAIRS " Focus"))
		FrameSelection();
	ImGui::SetItemTooltip("Fit the selected entity and its children in the view (F, in any editor window).");
	ImGui::Checkbox("Grid", &m_ShowGrid);
	ImGui::Checkbox("Colliders", &m_ShowColliders);
	ImGui::SetItemTooltip("Show the outlines of all colliders, not only the selected one's.\n%s", ColliderColorsText);
	ImGui::Separator();

	if (toggleButton(ICON_FA_UP_DOWN_LEFT_RIGHT, m_GizmoOperation == GizmoOperation::Translate))
		m_GizmoOperation = GizmoOperation::Translate;
	ImGui::SetItemTooltip("Move (W)");
	if (toggleButton(ICON_FA_ROTATE, m_GizmoOperation == GizmoOperation::Rotate))
		m_GizmoOperation = GizmoOperation::Rotate;
	ImGui::SetItemTooltip("Rotate (E)");
	if (toggleButton(ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER, m_GizmoOperation == GizmoOperation::Scale))
		m_GizmoOperation = GizmoOperation::Scale;
	ImGui::SetItemTooltip("Scale (R)");
	if (ImGui::Button(m_GizmoLocal ? ICON_FA_CUBE " Local" : ICON_FA_GLOBE " World"))
		m_GizmoLocal = !m_GizmoLocal;
	ImGui::SetItemTooltip("Gizmo axes: the entity's own (Local) or the world's. Scaling one entity always uses its axes.");
	if (ImGui::Button(m_GizmoEach ? ICON_FA_CUBES " Each" : ICON_FA_OBJECT_GROUP " Group"))
		m_GizmoEach = !m_GizmoEach;
	ImGui::SetItemTooltip("Several entities turn and scale around their middle (Group), or each around its own origin.");
	ImGui::Checkbox("Snap", &m_GizmoSnap);
	ImGui::SetItemTooltip("Snap moves to %.0f units, rotations to %.0f degrees and scales to %.1f. Hold Ctrl to toggle while dragging.",
		m_SnapTranslate, m_SnapRotate, m_SnapScale);

	ImGui::Separator();
	if (m_Camera.Is2D())
		ImGui::TextDisabled("Zoom %.0f%%", m_Camera.zoom * 100.f);
	else
		ImGui::TextDisabled("Distance %.0f", m_Camera.distance);
	const SpriteRenderer& sprites = pEditor->GetSceneRenderer().GetSpriteRenderer();
	const MeshRenderer& meshes = pEditor->GetSceneRenderer().GetMeshRenderer();
	ImGui::TextDisabled("|  %u sprites, %u draws, %u meshes in %u batches", sprites.GetLastSpriteCount(), sprites.GetLastDrawCount(),
		meshes.GetLastMeshCount(), meshes.GetLastBatchCount());
	if (ImGui::IsWindowHovered() && m_ImageSize.x > 0.f)
	{
		const ImVec2 mouse = ImGui::GetMousePos();
		if (mouse.x >= m_ImageMin.x && mouse.y >= m_ImageMin.y && mouse.x < m_ImageMin.x + m_ImageSize.x && mouse.y < m_ImageMin.y + m_ImageSize.y)
		{
			const glm::vec3 world = GetPointOnGround(ScreenToViewport(mouse));
			ImGui::TextDisabled("|  %.1f, %.1f", world.x, m_Camera.Is2D() ? world.y : world.z);
		}
	}
	ImGui::EndMenuBar();
}

void RSE::Canvas::SetCameraMode(EditorCamera::Mode mode)
{
	SetUI(false);
	m_Camera.SetMode(mode);
	m_DraggedEntity = ECS::NullEntity;
}

void RSE::Canvas::SetUI(bool ui)
{
	if (ui == m_IsUI)
		return;
	m_IsUI = ui;
	std::swap(m_Camera, m_OtherCamera);
	m_DraggedEntity = ECS::NullEntity;
	m_Orbiting = false;
	m_IsBox = false;
	m_UIEditing.Reset();
	if (m_IsUI)
		m_Camera.SetMode(EditorCamera::Mode::View2D);
}

void RSE::Canvas::ShowUI()
{
	SetUI(true);
}

void RSE::Canvas::FrameUI()
{
	const glm::vec2 picture = UI::GetReferencePicture(Editor::Get()->GetGameAspect());
	m_Camera.FitBox(glm::vec3(0.f, -picture.y, 0.f), glm::vec3(picture.x, 0.f, 0.f), 0.92f);
	m_WasUIFramed = true;
}

ECS::Entity RSE::Canvas::GetSelectedElement() const
{
	const Level* pLevel = Editor::Get()->GetLevel();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	const bool isElement = pLevel && selection.kind == EditorSelection::Kind::Entity && pLevel->IsValid(selection.entity) &&
		pLevel->GetRegistry().Has<UIElementComponent>(selection.entity);
	return isElement ? selection.entity : ECS::NullEntity;
}

void RSE::Canvas::HandleInput(bool hovered, bool active)
{
	Editor* pEditor = Editor::Get();
	Level* pLevel = pEditor->GetLevel();
	ImGuiIO& io = ImGui::GetIO();
	const glm::vec2 mouse = ScreenToViewport(io.MousePos);
	const glm::vec2 mouseDelta(io.MouseDelta.x, io.MouseDelta.y);
	const bool is2D = m_Camera.Is2D();

	if (hovered && io.MouseWheel != 0.f)
		m_Camera.Zoom(io.MouseWheel, mouse);

	if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.f))
		m_Camera.Pan(mouseDelta);

	// Right drag: pan in 2D, orbit in 3D (pan with Shift). Holding it in 3D, W/A/S/D/Q/E fly.
	if (active && ImGui::IsMouseDown(ImGuiMouseButton_Right))
	{
		if (ImGui::IsMouseDragging(ImGuiMouseButton_Right))
		{
			if (is2D || io.KeyShift)
				m_Camera.Pan(mouseDelta);
			else
				m_Camera.Orbit(mouseDelta);
		}
		if (!is2D && !io.WantTextInput)
		{
			glm::vec3 move(0.f);
			move.z += ImGui::IsKeyDown(ImGuiKey_W) ? 1.f : 0.f;
			move.z -= ImGui::IsKeyDown(ImGuiKey_S) ? 1.f : 0.f;
			move.x += ImGui::IsKeyDown(ImGuiKey_D) ? 1.f : 0.f;
			move.x -= ImGui::IsKeyDown(ImGuiKey_A) ? 1.f : 0.f;
			move.y += ImGui::IsKeyDown(ImGuiKey_E) ? 1.f : 0.f;
			move.y -= ImGui::IsKeyDown(ImGuiKey_Q) ? 1.f : 0.f;
			if (move != glm::vec3(0.f))
			{
				// About the distance to the target per second, so the speed suits the scale of what is looked at.
				const float speed = std::max(m_Camera.distance, 50.f) * (io.KeyShift ? 3.f : 1.f);
				m_Camera.Move(glm::normalize(move) * speed * io.DeltaTime);
			}
		}
	}

	// Alt + left drag orbits in 3D.
	if (active && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		m_Orbiting = !is2D && io.KeyAlt;
	if (m_Orbiting)
	{
		if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.f))
			m_Camera.Orbit(mouseDelta);
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			m_Orbiting = false;
	}

	if (!pLevel)
		return;

	if (m_IsUI)
	{
		const UIEditing::View view{ m_ImageMin, m_Camera };
		m_UIEditing.HandleInput(view, *pLevel, hovered, active, m_GizmoSnap != io.KeyCtrl ? m_SnapTranslate : 0.f);
		if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.f)
		{
			m_ContextMenuUI = view.ToUI(io.MousePos);
			const ECS::Entity picked = UIEditing::Pick(*pLevel, UIEditing::MakeLayout(*pLevel), m_ContextMenuUI);
			if (picked && !pEditor->GetSelection().IsEntity(picked))
				pEditor->GetSelection().SelectEntity(picked);
			ImGui::OpenPopup("CanvasContext");
		}
		return;
	}

	// Select, and start dragging what was clicked, or a box.
	EditorSelection& selection = pEditor->GetSelection();
	if (hovered && active && !m_Orbiting && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		const PickResult picked = PickEntity(mouse);
		const bool extend = io.KeyCtrl || io.KeyShift;
		m_IsBox = extend || picked.entity.IsNull();
		if (m_IsBox)
		{
			if (!extend)
				selection.Clear();
			m_BoxStart = mouse;
			m_BoxBase = selection.entities;
			m_BoxClicked = picked.entity;
		}
		else
		{
			if (!selection.IsEntity(picked.entity))
				selection.SelectEntity(picked.entity);
			m_DraggedEntity = picked.entity;
			m_DragPlanePoint = picked.point;
			m_DragPlaneNormal = -m_Camera.GetForward();
		}
	}
	if (m_IsBox && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
	{
		std::vector<ECS::Entity> entities = m_BoxBase;
		for (const ECS::Entity entity : FindInBox(glm::min(m_BoxStart, mouse), glm::max(m_BoxStart, mouse)))
		{
			if (std::find(m_BoxBase.begin(), m_BoxBase.end(), entity) == m_BoxBase.end())
				entities.push_back(entity);
		}
		if (entities != selection.entities)
			selection.SelectEntities(entities);
	}

	// Move the dragged entities with the cursor on the drag plane.
	if (active && m_DraggedEntity && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && pLevel->IsValid(m_DraggedEntity))
	{
		float t = 0.f;
		if (IntersectPlane(m_Camera.GetRay(mouse), m_DragPlanePoint, m_DragPlaneNormal, t))
		{
			const glm::vec3 hit = m_Camera.GetRay(mouse).origin + m_Camera.GetRay(mouse).direction * t;
			const glm::vec3 worldDelta = hit - m_DragPlanePoint;
			m_DragPlanePoint = hit;

			ECS::Registry& registry = pLevel->GetRegistry();
			for (const ECS::Entity entity : GetMovable())
			{
				glm::mat4 world = registry.Get<WorldTransformComponent>(entity).matrix;
				world[3] += glm::vec4(worldDelta, 0.f);
				TransformSystem::SetWorldMatrix(registry, entity, world, false, false);
			}
		}
	}
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
	{
		const bool wasDragged = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= io.MouseDragThreshold * io.MouseDragThreshold;
		if (m_IsBox && !wasDragged && pLevel->IsValid(m_BoxClicked))
			selection.ToggleEntity(m_BoxClicked);
		// One of several was clicked: that one alone.
		if (!wasDragged && selection.HasSeveral() && pLevel->IsValid(m_DraggedEntity))
			selection.SelectEntity(m_DraggedEntity);
		m_IsBox = false;
		m_DraggedEntity = ECS::NullEntity;
	}

	// Right click (without dragging): context menu at the cursor.
	// (The input button is no longer active on the frame the mouse is released.)
	if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 16.f)
	{
		const PickResult picked = PickEntity(mouse);
		m_ContextMenuWorld = picked.entity ? picked.point : GetPointOnGround(mouse);
		if (picked.entity && !selection.IsEntity(picked.entity))
			selection.SelectEntity(picked.entity);
		ImGui::OpenPopup("CanvasContext");
	}
}

void RSE::Canvas::HandleShortcuts()
{
	Editor::Get()->HandleSelectionShortcuts();
	ImGuiIO& io = ImGui::GetIO();
	// W/E/R fly the 3D camera while the right button is held.
	if (io.WantTextInput || ImGui::IsMouseDown(ImGuiMouseButton_Right) || io.KeyCtrl)
		return;
	// F (focus) is one of the editor's selection shortcuts, handled above.
	if (ImGui::IsKeyPressed(ImGuiKey_W, false))
		m_GizmoOperation = GizmoOperation::Translate;
	if (ImGui::IsKeyPressed(ImGuiKey_E, false))
		m_GizmoOperation = GizmoOperation::Rotate;
	if (ImGui::IsKeyPressed(ImGuiKey_R, false))
		m_GizmoOperation = GizmoOperation::Scale;
}

void RSE::Canvas::HandleAssetDrop(const ImVec2& mouse)
{
	Editor* pEditor = Editor::Get();
	const Level* pLevel = pEditor->GetLevel();
	const auto getEntity = [&]() { return m_IsUI ? ECS::NullEntity : PickEntity(ScreenToViewport(mouse)).entity; };
	const std::optional<AssetWidgets::Dragged> dropped = AssetWidgets::DropTarget([&](const AssetWidgets::Dragged& dragged)
		{
			if (dragged.isFolder || (!pLevel && dragged.asset.kind != AssetKind::Level))
				return false;
			if (dragged.asset.kind == AssetKind::Material)
			{
				const ECS::Entity entity = getEntity();
				return !entity.IsNull() && pLevel->GetRegistry().Has<MeshComponent>(entity);
			}
			return !m_IsUI || dragged.asset.kind != AssetKind::Mesh; // Meshes are not seen here.
		});
	if (!dropped)
		return;
	Editor::Placement placement;
	if (dropped->asset.kind == AssetKind::Material)
		placement.parent = getEntity();
	else if (m_IsUI)
		placement.ui = UIEditing::View{ m_ImageMin, m_Camera }.ToUI(mouse);
	else
		placement.world = GetPointOnGround(ScreenToViewport(mouse));
	ImGui::SetWindowFocus();
	pEditor->Defer([pEditor, asset = dropped->asset, placement]() { pEditor->PlaceAsset(asset, placement); });
}

void RSE::Canvas::DrawContextMenu()
{
	if (!ImGui::BeginPopup("CanvasContext"))
		return;

	Editor* pEditor = Editor::Get();
	if (m_IsUI)
	{
		DrawUIContextItems();
		ImGui::EndPopup();
		return;
	}
	const glm::vec3 world = m_ContextMenuWorld;
	if (ImGui::MenuItem(ICON_FA_IMAGE " Add Sprite Here"))
		pEditor->Defer([pEditor, world]() { pEditor->AddEntity("Sprite", true, ECS::NullEntity, world); });
	if (ImGui::MenuItem(ICON_FA_CUBE " Add Entity Here"))
		pEditor->Defer([pEditor, world]() { pEditor->AddEntity("Entity", false, ECS::NullEntity, world); });
	pEditor->DrawAddPrefabMenu(ECS::NullEntity, world);
	if (ImGui::MenuItem(ICON_FA_VIDEO " Add Camera"))
		pEditor->Defer([pEditor]() { pEditor->AddCamera(); });
	ImGui::SetItemTooltip("Add a camera that sees what the Canvas shows.");
	pEditor->DrawAddLightMenu(ECS::NullEntity, world);
	pEditor->DrawAddUIMenu(ECS::NullEntity, world);

	const EditorSelection& selection = pEditor->GetSelection();
	if (selection.kind == EditorSelection::Kind::Entity && !selection.HasSeveral())
	{
		const ECS::Entity parent = selection.entity;
		if (ImGui::MenuItem(ICON_FA_IMAGE " Add Child Sprite Here"))
			pEditor->Defer([pEditor, parent, world]() { pEditor->AddEntity("Sprite", true, parent, world); });
		if (Level* pLevel = pEditor->GetLevel(); pLevel && pLevel->GetRegistry().TryGet<CameraComponent>(selection.entity))
		{
			if (ImGui::MenuItem(ICON_FA_VIDEO " Align Camera to View"))
				pEditor->Defer([this, parent]() { AlignCameraToView(parent); });
			ImGui::SetItemTooltip("Move and turn the selected camera so that it sees what the Canvas shows.");
		}
	}
	ImGui::Separator();
	pEditor->DrawSelectionMenuItems(world);
	ImGui::EndPopup();
}

void RSE::Canvas::DrawUIContextItems()
{
	Editor* pEditor = Editor::Get();
	const ECS::Entity selected = GetSelectedElement();
	ImGui::SeparatorText("Add to the Picture");
	ImGui::PushID("Picture");
	pEditor->DrawAddUIItems(ECS::NullEntity, m_ContextMenuUI);
	ImGui::PopID();
	ImGui::Separator();
	if (!selected.IsNull() && !pEditor->GetSelection().HasSeveral() &&
		ImGui::BeginMenu((ICON_FA_CIRCLE_PLUS " Add to \"" + pEditor->GetLevel()->GetEntityName(selected) + "\"###AddChild").c_str()))
	{
		pEditor->DrawAddUIItems(selected, m_ContextMenuUI);
		ImGui::EndMenu();
	}
	pEditor->DrawSelectionMenuItems();
}

void RSE::Canvas::DrawWorldLine(ImDrawList* pDrawList, const glm::mat4& viewProjection, const glm::vec3& a, const glm::vec3& b, ImU32 color, float thickness) const
{
	WorldOverlay{ pDrawList, viewProjection, m_ImageMin, m_ImageSize }.DrawLine(a, b, color, thickness);
}

void RSE::Canvas::DrawAxes(ImDrawList* pDrawList) const
{
	const ImGuizmo::Style& style = ImGuizmo::GetStyle();
	constexpr float Length = 58.f;		// Pixels.
	constexpr float HeadLength = 16.f;
	constexpr float HeadRadius = 6.f;
	constexpr float LabelDistance = 11.f;
	constexpr float Margin = 16.f;
	constexpr float Extent = Length + LabelDistance + Margin;
	if (m_ImageSize.x < Extent * 2.f || m_ImageSize.y < Extent * 2.f)
		return;
	const ImVec2 origin(m_ImageMin.x + Extent, m_ImageMin.y + m_ImageSize.y - Extent);

	// Without perspective. In the view's space X is right, Y up and Z toward the viewer.
	const glm::mat3 toView(m_Camera.GetView());
	const auto toScreen = [&](const glm::vec3& p) { return ImVec2(origin.x + p.x, origin.y - p.y); };
	int order[3] = { 0, 1, 2 };	// The one nearest to the viewer last.
	std::sort(order, order + 3, [&](int a, int b) { return toView[a].z < toView[b].z; });

	const auto drawCenter = [&]() { pDrawList->AddCircleFilled(origin, style.CenterCircleSize * 0.6f, IM_COL32(225, 225, 225, 255)); };
	bool isCenterDrawn = false;
	for (const int axis : order)
	{
		const glm::vec3 direction = toView[axis];
		if (!isCenterDrawn && direction.z >= 0.f)
		{
			drawCenter();
			isCenterDrawn = true;
		}
		const ImVec4 styleColor = style.Colors[ImGuizmo::DIRECTION_X + axis];
		// The gizmo's color, a bit lighter: it has to be seen against the dark canvas.
		const glm::vec3 base = glm::mix(glm::vec3(styleColor.x, styleColor.y, styleColor.z), glm::vec3(1.f), 0.18f);
		const auto toColor = [](const glm::vec3& c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, 1.f)); };
		const ImU32 color = toColor(base);

		// The head is a cone: its round bottom, and a triangle from the bottom's widest line to the tip.
		const glm::vec3 bottom = direction * (Length - HeadLength);
		const glm::vec3 side = glm::normalize(std::abs(direction.z) < 0.99f ? glm::cross(direction, glm::vec3(0.f, 0.f, 1.f)) : glm::vec3(1.f, 0.f, 0.f));
		const glm::vec3 otherSide = glm::cross(direction, side);
		constexpr int BottomPoints = 20;
		ImVec2 circle[BottomPoints];
		for (int i = 0; i < BottomPoints; ++i)
		{
			const float angle = glm::two_pi<float>() * (float)i / (float)BottomPoints;
			circle[i] = toScreen(bottom + (side * std::cos(angle) + otherSide * std::sin(angle)) * HeadRadius);
		}
		const ImVec2 tip[3] = { toScreen(direction * Length), toScreen(bottom + side * HeadRadius), toScreen(bottom - side * HeadRadius) };

		// A dark edge around all of it, to be seen on any ground.
		const ImU32 edgeColor = IM_COL32(0, 0, 0, 150);
		pDrawList->AddLine(origin, toScreen(bottom), edgeColor, style.TranslationLineThickness + 2.f);
		pDrawList->AddPolyline(circle, BottomPoints, edgeColor, ImDrawFlags_Closed, 2.5f);
		if (glm::length(glm::vec2(direction)) * HeadLength > 1.f)
			pDrawList->AddTriangle(tip[0], tip[1], tip[2], edgeColor, 2.5f);

		const auto drawShaft = [&]() { pDrawList->AddLine(origin, toScreen(bottom), color, style.TranslationLineThickness); };
		const auto drawBottom = [&](ImU32 bottomColor) { pDrawList->AddConvexPolyFilled(circle, BottomPoints, bottomColor); };
		const auto drawTip = [&]()
			{
				if (glm::length(glm::vec2(direction)) * HeadLength > 1.f)
					pDrawList->AddTriangleFilled(tip[0], tip[1], tip[2], color);
			};
		if (direction.z >= 0.f)
		{
			drawShaft();
			drawBottom(color);
			drawTip();
		}
		else // It points away: the bottom is what one sees.
		{
			drawTip();
			drawBottom(toColor(base * 0.7f));
			drawShaft();
		}

		const char pLabel[2] = { (char)('X' + axis), 0 };
		const ImVec2 size = ImGui::CalcTextSize(pLabel);
		const ImVec2 middle = toScreen(direction * (Length + LabelDistance));
		const ImVec2 position(middle.x - size.x * 0.5f, middle.y - size.y * 0.5f);
		pDrawList->AddText(ImVec2(position.x + 1.f, position.y + 1.f), IM_COL32(0, 0, 0, 200), pLabel);
		pDrawList->AddText(position, IM_COL32(235, 235, 235, 255), pLabel);
	}
	if (!isCenterDrawn)
		drawCenter();
}

void RSE::Canvas::DrawEntityMarkers(ImDrawList* pDrawList) const
{
	// Entities without a sprite have nothing to see, so mark their origin with a small diamond.
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return;
	const ECS::Registry& registry = pLevel->GetRegistry();
	const ECS::Entity activeCamera = FindActiveCamera(*pLevel);
	if (!activeCamera.IsNull() && !Editor::Get()->GetSelection().IsEntity(activeCamera))
		DrawCameraFrustum(pDrawList, activeCamera, IM_COL32(255, 255, 255, 70), 1.f);
	pLevel->ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
		{
			const bool isCamera = registry.Has<CameraComponent>(entity);
			const LightComponent* pLight = registry.TryGet<LightComponent>(entity);
			if (!layer.visible || registry.Has<UIElementComponent>(entity) ||
				((registry.Has<SpriteComponent>(entity) || registry.Has<TextComponent>(entity)) && !isCamera && !pLight))
				return;
			const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
			glm::vec2 pixel;
			if (!pWorld || !m_Camera.WorldToViewport(glm::vec3(pWorld->matrix[3]), pixel))
				return;
			const ImVec2 p = ViewportToScreen(pixel);
			const auto drawIcon = [&](const char* pIcon, ImU32 color)
				{
					const ImVec2 size = ImGui::CalcTextSize(pIcon);
					const ImVec2 position(p.x - size.x * 0.5f, p.y - size.y * 0.5f);
					pDrawList->AddText(ImVec2(position.x + 1.f, position.y + 1.f), IM_COL32(0, 0, 0, 200), pIcon);
					pDrawList->AddText(position, color, pIcon);
				};
			if (isCamera)
			{
				drawIcon(ICON_FA_VIDEO, entity == activeCamera ? IM_COL32(255, 255, 255, 230) : IM_COL32(150, 150, 160, 200));
				return;
			}
			if (pLight)
			{
				drawIcon(pLight->type == LightType::Directional ? ICON_FA_SUN : ICON_FA_LIGHTBULB, pLight->enabled
					? ImGui::GetColorU32(ImVec4(pLight->color.r, pLight->color.g, pLight->color.b, 0.95f)) : IM_COL32(150, 150, 160, 200));
				return;
			}
			if (registry.Has<SoundComponent>(entity) && !registry.Has<MeshComponent>(entity))
			{
				drawIcon(ICON_FA_VOLUME_HIGH, IM_COL32(170, 215, 255, 230));
				return;
			}
			const float r = 5.f;
			const ImVec2 points[4] = { ImVec2(p.x, p.y - r), ImVec2(p.x + r, p.y), ImVec2(p.x, p.y + r), ImVec2(p.x - r, p.y) };
			pDrawList->AddConvexPolyFilled(points, 4, layer.locked ? IM_COL32(150, 150, 150, 120) : IM_COL32(200, 200, 220, 180));
		});
}

void RSE::Canvas::DrawCameraFrustum(ImDrawList* pDrawList, ECS::Entity camera, ImU32 color, float thickness) const
{
	const Level* pLevel = Editor::Get()->GetLevel();
	const std::optional<SceneView> view = pLevel ? MakeCameraView(*pLevel, camera, Editor::Get()->GetGameAspect()) : std::nullopt;
	if (!view)
		return;

	const glm::mat4 toWorld = glm::inverse(view->GetViewProjection());
	const auto corner = [&](int index, float depth)
		{
			static const glm::vec2 s_Corners[4] = { {-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f} };
			const glm::vec4 world = toWorld * glm::vec4(s_Corners[index], depth, 1.f);
			return glm::vec3(world) / world.w;
		};
	const glm::mat4 viewProjection = m_Camera.GetViewProjection();
	const bool noDepth = pLevel->GetSettings().Is2D() && pLevel->GetRegistry().TryGet<CameraComponent>(camera)->orthographic;
	for (int i = 0; i < 4; ++i)
	{
		const int next = (i + 1) % 4;
		if (noDepth)
		{
			// It sees every depth: only the frame of the picture, halfway, where the camera is.
			DrawWorldLine(pDrawList, viewProjection, corner(i, 0.5f), corner(next, 0.5f), color, thickness);
			continue;
		}
		DrawWorldLine(pDrawList, viewProjection, corner(i, 1.f), corner(next, 1.f), color, thickness);	// Near
		DrawWorldLine(pDrawList, viewProjection, corner(i, 0.f), corner(next, 0.f), color, thickness);	// Far
		DrawWorldLine(pDrawList, viewProjection, corner(i, 1.f), corner(i, 0.f), color, thickness);
	}
}

void RSE::Canvas::AlignCameraToView(ECS::Entity camera)
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel || !pLevel->IsValid(camera))
		return;
	ECS::Registry& registry = pLevel->GetRegistry();
	CameraComponent* pCamera = registry.TryGet<CameraComponent>(camera);
	if (!pCamera)
		return;

	const EditorCamera& editorCamera = GetCamera();
	const float visibleHeight = editorCamera.GetVisibleHeight();
	glm::vec3 position = editorCamera.GetPosition();
	if (editorCamera.Is2D())
	{
		// The 2D view has no distance. A perspective camera gets the one from which it sees as much of the plane Z = 0.
		const float currentZ = registry.Get<WorldTransformComponent>(camera).matrix[3].z;
		if (!pCamera->orthographic)
			position.z = visibleHeight * 0.5f / std::tan(glm::radians(std::clamp(pCamera->fieldOfView, 1.f, 179.f)) * 0.5f);
		else
			position.z = currentZ > 0.f ? currentZ : s_CameraHeight2D;
	}
	if (pCamera->orthographic)
		pCamera->orthographicSize = visibleHeight;

	const glm::mat4 world(glm::vec4(editorCamera.GetRight(), 0.f), glm::vec4(editorCamera.GetUp(), 0.f), glm::vec4(-editorCamera.GetForward(), 0.f), glm::vec4(position, 1.f));
	TransformSystem::SetWorldMatrix(registry, camera, world, true, false);
}

void RSE::Canvas::DrawSelection(ImDrawList* pDrawList) const
{
	const Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return;
	const EditorSelection& selection = Editor::Get()->GetSelection();
	for (const ECS::Entity entity : selection.entities) // The main one is last, so on top.
	{
		if (pLevel->IsValid(entity) && !pLevel->GetRegistry().Has<UIElementComponent>(entity))
			DrawSelected(pDrawList, entity, entity == selection.entity ? s_SelectionColor : s_AlsoSelectedColor);
	}
}

void RSE::Canvas::DrawSelected(ImDrawList* pDrawList, ECS::Entity entity, ImU32 color) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	glm::vec3 corners[4];
	if (GetFlatCorners(pLevel->GetRegistry(), entity, corners))
	{
		const glm::mat4 viewProjection = m_Camera.GetViewProjection();
		for (int i = 0; i < 4; ++i)
			DrawWorldLine(pDrawList, viewProjection, corners[i], corners[(i + 1) % 4], color, 2.f);
	}

	DrawCameraFrustum(pDrawList, entity, color, 1.5f);

	// A mesh: its bounding box.
	const ECS::Registry& registry = pLevel->GetRegistry();
	const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
	glm::vec3 boxCorners[8];
	if (pMesh && pMesh->visible && GetMeshCorners(registry, entity, boxCorners))
	{
		const glm::mat4 viewProjection = m_Camera.GetViewProjection();
		for (int i = 0; i < 8; ++i)
			for (int bit : { 1, 2, 4 })
				if (!(i & bit))
					DrawWorldLine(pDrawList, viewProjection, boxCorners[i], boxCorners[i | bit], color, 1.5f);
	}

	// The entity's origin, also for entities without a sprite.
	if (const WorldTransformComponent* pWorld = pLevel->GetRegistry().TryGet<WorldTransformComponent>(entity))
	{
		glm::vec2 pixel;
		if (m_Camera.WorldToViewport(glm::vec3(pWorld->matrix[3]), pixel))
		{
			const ImVec2 origin = ViewportToScreen(pixel);
			pDrawList->AddLine(ImVec2(origin.x - 6.f, origin.y), ImVec2(origin.x + 6.f, origin.y), color, 1.5f);
			pDrawList->AddLine(ImVec2(origin.x, origin.y - 6.f), ImVec2(origin.x, origin.y + 6.f), color, 1.5f);
		}
	}
}

std::vector<ECS::Entity> RSE::Canvas::GetMovable() const
{
	const Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return {};
	std::vector<ECS::Entity> entities = EntityGroup::GetTopmost(*pLevel, Editor::Get()->GetSelection().entities);
	std::erase_if(entities, [&](ECS::Entity entity)
		{
			const ECS::Registry& registry = pLevel->GetRegistry();
			return !IsEntityEditable(entity) || registry.Has<UIElementComponent>(entity) || !registry.Has<WorldTransformComponent>(entity);
		});
	return entities;
}

void RSE::Canvas::DrawGroupGizmo(const std::vector<ECS::Entity>& entities, const std::function<bool(glm::mat4& matrix)>& manipulate)
{
	ECS::Registry& registry = Editor::Get()->GetLevel()->GetRegistry();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	if (!ImGuizmo::IsUsing() || m_GizmoSelectionVersion != selection.version)
	{
		m_GizmoSelectionVersion = selection.version;
		m_GizmoGroup.clear();
		glm::vec3 min(FLT_MAX), max(-FLT_MAX);
		for (const ECS::Entity entity : entities)
		{
			m_GizmoGroup.push_back({ entity, registry.Get<WorldTransformComponent>(entity).matrix });
			min = glm::min(min, glm::vec3(m_GizmoGroup.back().second[3]));
			max = glm::max(max, glm::vec3(m_GizmoGroup.back().second[3]));
		}
		m_GizmoStart = glm::mat4(1.f);
		if (const WorldTransformComponent* pMain = registry.TryGet<WorldTransformComponent>(selection.entity); pMain && m_GizmoLocal)
			m_GizmoStart = glm::mat4_cast(DecomposeTransform(pMain->matrix).pose.rotation);
		m_GizmoStart[3] = glm::vec4((min + max) * 0.5f, 1.f);
		m_GizmoMatrix = m_GizmoStart;
	}

	if (!manipulate(m_GizmoMatrix))
		return;
	const glm::mat4 change = m_GizmoMatrix * glm::inverse(m_GizmoStart);
	for (const auto& [entity, start] : m_GizmoGroup)
	{
		if (!registry.IsValid(entity))
			continue;
		glm::mat4 world = change * start;
		if (m_GizmoEach)
			world[3] = start[3] + m_GizmoMatrix[3] - m_GizmoStart[3];
		TransformSystem::SetWorldMatrix(registry, entity, world, m_GizmoOperation == GizmoOperation::Rotate, m_GizmoOperation == GizmoOperation::Scale);
	}
}

void RSE::Canvas::DrawGizmo()
{
	Level* pLevel = Editor::Get()->GetLevel();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	const std::vector<ECS::Entity> entities = m_IsUI ? std::vector<ECS::Entity>() : GetMovable();
	const bool show = !entities.empty();
	ImGuizmo::Enable(show);
	if (!show)
	{
		m_GizmoHot = false;
		return;
	}

	ImGuizmo::SetDrawlist();
	ImGuizmo::SetRect(m_ImageMin.x, m_ImageMin.y, m_ImageSize.x, m_ImageSize.y);
	const bool is2D = m_Camera.Is2D();
	ImGuizmo::SetOrthographic(is2D);

	// In 2D only the handles that keep the entity in its XY plane.
	ImGuizmo::OPERATION operation = ImGuizmo::TRANSLATE;
	float snapValue = m_SnapTranslate;
	switch (m_GizmoOperation)
	{
	case GizmoOperation::Translate:
		operation = is2D ? (ImGuizmo::TRANSLATE_X | ImGuizmo::TRANSLATE_Y) : ImGuizmo::TRANSLATE;
		snapValue = m_SnapTranslate;
		break;
	case GizmoOperation::Rotate:
		operation = is2D ? ImGuizmo::ROTATE_Z : ImGuizmo::ROTATE;
		snapValue = m_SnapRotate;
		break;
	case GizmoOperation::Scale:
		operation = is2D ? (ImGuizmo::SCALE_X | ImGuizmo::SCALE_Y) : ImGuizmo::SCALE;
		snapValue = m_SnapScale;
		break;
	}
	const ImGuizmo::MODE mode = (m_GizmoLocal || m_GizmoOperation == GizmoOperation::Scale) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
	const bool snap = m_GizmoSnap != ImGui::GetIO().KeyCtrl;
	const float snapValues[3] = { snapValue, snapValue, snapValue };

	const glm::mat4 view = m_Camera.GetView();
	const glm::mat4 projection = m_Camera.GetGizmoProjection();
	const auto manipulate = [&](glm::mat4& matrix)
		{
			return ImGuizmo::Manipulate(&view[0][0], &projection[0][0], operation, mode, &matrix[0][0], nullptr, snap ? snapValues : nullptr);
		};
	if (entities.size() == 1)
	{
		ECS::Registry& registry = pLevel->GetRegistry();
		ImGuizmo::PushID((int)entities[0].index);
		glm::mat4 world = registry.Get<WorldTransformComponent>(entities[0]).matrix;
		if (manipulate(world))
			TransformSystem::SetWorldMatrix(registry, entities[0], world, m_GizmoOperation == GizmoOperation::Rotate, m_GizmoOperation == GizmoOperation::Scale);
	}
	else
	{
		ImGuizmo::PushID((int)selection.entity.index);
		DrawGroupGizmo(entities, manipulate);
	}
	ImGuizmo::PopID();
	m_GizmoHot = ImGuizmo::IsOver() || ImGuizmo::IsUsing();
}

std::vector<ECS::Entity> RSE::Canvas::FindInBox(const glm::vec2& min, const glm::vec2& max) const
{
	const Level* pLevel = Editor::Get()->GetLevel();
	const ECS::Registry& registry = pLevel->GetRegistry();
	std::vector<ECS::Entity> found;
	pLevel->ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
		{
			const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
			if (!layer.visible || layer.locked || !pWorld || registry.Has<UIElementComponent>(entity))
				return;

			// The outline on the screen: of its sprite or text, else around its mesh, else its marker.
			std::vector<glm::vec3> corners(4);
			const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
			const TextComponent* pText = registry.TryGet<TextComponent>(entity);
			const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
			glm::vec3 meshCorners[8];
			bool isFlat = false;
			if (GetFlatCorners(registry, entity, corners.data()))
			{
				if (!((pSprite && pSprite->visible) || (pText && pText->visible)))
					return;
				isFlat = true;
			}
			else if (pMesh && pMesh->visible && GetMeshCorners(registry, entity, meshCorners))
				corners.assign(std::begin(meshCorners), std::end(meshCorners));
			else
				corners = { glm::vec3(pWorld->matrix[3]) };

			std::vector<glm::vec2> pixels(corners.size());
			for (size_t i = 0; i < corners.size(); ++i)
			{
				if (!m_Camera.WorldToViewport(corners[i], pixels[i]))
					return; // Partly behind the camera.
			}
			// They do not touch if a line along a side of one of them is between them.
			const auto isApart = [&](const glm::vec2& axis)
				{
					const glm::vec2 box[4] = { min, { max.x, min.y }, max, { min.x, max.y } };
					float boxMin = FLT_MAX, boxMax = -FLT_MAX, shapeMin = FLT_MAX, shapeMax = -FLT_MAX;
					for (const glm::vec2& p : box)
					{
						boxMin = std::min(boxMin, glm::dot(p, axis));
						boxMax = std::max(boxMax, glm::dot(p, axis));
					}
					for (const glm::vec2& p : pixels)
					{
						shapeMin = std::min(shapeMin, glm::dot(p, axis));
						shapeMax = std::max(shapeMax, glm::dot(p, axis));
					}
					return shapeMax < boxMin || boxMax < shapeMin;
				};
			if (isApart({ 1.f, 0.f }) || isApart({ 0.f, 1.f }))
				return;
			for (size_t i = 0; isFlat && i < pixels.size(); ++i)
			{
				const glm::vec2 side = pixels[(i + 1) % pixels.size()] - pixels[i];
				if (isApart({ -side.y, side.x }))
					return;
			}
			found.push_back(entity);
		});
	return found;
}

glm::vec2 RSE::Canvas::ScreenToViewport(const ImVec2& screen) const
{
	return glm::vec2(screen.x - m_ImageMin.x, screen.y - m_ImageMin.y);
}

ImVec2 RSE::Canvas::ViewportToScreen(const glm::vec2& viewport) const
{
	return ImVec2(m_ImageMin.x + viewport.x, m_ImageMin.y + viewport.y);
}

glm::vec3 RSE::Canvas::GetPointOnGround(const glm::vec2& viewportPixel) const
{
	const Ray ray = m_Camera.GetRay(viewportPixel);
	float t = 0.f;
	// Too far away (looking almost along the plane) is no use for placing things.
	const glm::vec3 normal = m_Camera.Is2D() ? glm::vec3(0.f, 0.f, 1.f) : glm::vec3(0.f, 1.f, 0.f);
	if (IntersectPlane(ray, glm::vec3(0.f), normal, t) && (m_Camera.Is2D() || t < m_Camera.distance * 50.f))
		return ray.origin + ray.direction * t;
	return m_Camera.GetFocus();
}

bool RSE::Canvas::IsEntityEditable(ECS::Entity entity) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel || !pLevel->IsValid(entity))
		return false;
	const Layer* pLayer = pLevel->GetLayer(pLevel->GetLayerOf(entity));
	return pLayer && pLayer->visible && !pLayer->locked;
}

RSE::Canvas::PickResult RSE::Canvas::PickEntity(const glm::vec2& viewportPixel) const
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return {};

	const ECS::Registry& registry = pLevel->GetRegistry();
	const Ray ray = m_Camera.GetRay(viewportPixel);
	const bool is2D = m_Camera.Is2D();

	// Sprites: the ray against each sprite's rectangle, in the sprite's own space. In 2D the last hit in draw order
	// is on top; in 3D the nearest hit is (the later one in draw order when they are as near).
	PickResult picked;
	float pickedT = std::numeric_limits<float>::max();
	ECS::Entity nearestMarker;
	float nearestMarkerDistance = std::numeric_limits<float>::max();
	pLevel->ForEachInDrawOrder([&](ECS::Entity entity, const Layer& layer, uint32)
		{
			if (!layer.visible || layer.locked)
				return;
			const WorldTransformComponent* pWorld = registry.TryGet<WorldTransformComponent>(entity);
			if (!pWorld || registry.Has<UIElementComponent>(entity))
				return;

			// Meshes: the ray against the triangles, in the mesh's own space.
			const MeshComponent* pMesh = registry.TryGet<MeshComponent>(entity);
			bool hasMesh = false;
			if (pMesh && pMesh->visible && std::abs(glm::determinant(pWorld->matrix)) >= 1e-12f)
			{
				if (const std::shared_ptr<const MeshAsset> pAsset = ColliderMeshes::Get(pMesh->mesh))
				{
					hasMesh = true;
					const glm::mat4 toLocal = glm::inverse(pWorld->matrix);
					const glm::vec3 localOrigin = glm::vec3(toLocal * glm::vec4(ray.origin, 1.f));
					const glm::vec3 localDirection = glm::vec3(toLocal * glm::vec4(ray.direction, 0.f));
					float t = 0.f; // Same scale as the world ray: comparable with the sprites.
					if (IntersectMesh(localOrigin, localDirection, *pAsset, GetPose(registry, entity, *pAsset), GetMeshBounds(registry, entity), t) && (is2D || t <= pickedT * 1.0001f))
					{
						picked.entity = entity;
						picked.point = ray.origin + ray.direction * t;
						pickedT = std::min(t, pickedT);
					}
				}
			}

			glm::vec2 flatMin, flatMax;
			if (!GetFlatBounds(registry, entity, flatMin, flatMax))
			{
				if (hasMesh)
					return; // Picked by its triangles, not its marker.
				glm::vec2 pixel;
				if (m_Camera.WorldToViewport(glm::vec3(pWorld->matrix[3]), pixel))
				{
					const float pixelDistance = glm::length(pixel - viewportPixel);
					const float radius = registry.Has<CameraComponent>(entity) || registry.Has<LightComponent>(entity) || registry.Has<SoundComponent>(entity)
						? s_CameraPickRadius : s_MarkerPickRadius;
					if (pixelDistance <= radius && pixelDistance <= nearestMarkerDistance)
					{
						nearestMarkerDistance = pixelDistance;
						nearestMarker = entity;
					}
				}
				return;
			}
			const SpriteComponent* pSprite = registry.TryGet<SpriteComponent>(entity);
			const TextComponent* pText = registry.TryGet<TextComponent>(entity);
			if (!((pSprite && pSprite->visible) || (pText && pText->visible)) || std::abs(glm::determinant(pWorld->matrix)) < 1e-12f)
				return;

			const glm::mat4 toLocal = glm::inverse(pWorld->matrix);
			const glm::vec3 localOrigin = glm::vec3(toLocal * glm::vec4(ray.origin, 1.f));
			const glm::vec3 localDirection = glm::vec3(toLocal * glm::vec4(ray.direction, 0.f));
			if (std::abs(localDirection.z) < 1e-9f)
				return;
			const float t = -localOrigin.z / localDirection.z; // Same scale as the world ray: comparable between sprites.
			if (t < 0.f)
				return;
			const glm::vec2 hit = glm::vec2(localOrigin + localDirection * t);
			if (hit.x < flatMin.x || hit.y < flatMin.y || hit.x > flatMax.x || hit.y > flatMax.y)
				return;

			if (is2D || t <= pickedT * 1.0001f)
			{
				picked.entity = entity;
				picked.point = ray.origin + ray.direction * t;
				pickedT = std::min(t, pickedT);
			}
		});

	// Sprites first: an empty parent often sits in the middle of its child sprites.
	if (!picked.entity && nearestMarker)
	{
		picked.entity = nearestMarker;
		picked.point = glm::vec3(registry.Get<WorldTransformComponent>(nearestMarker).matrix[3]);
	}
	return picked;
}

void RSE::Canvas::FrameSelection()
{
	Level* pLevel = Editor::Get()->GetLevel();
	const EditorSelection& selection = Editor::Get()->GetSelection();
	if (!pLevel || selection.kind != EditorSelection::Kind::Entity || !pLevel->IsValid(selection.entity))
		return;

	const ECS::Entity element = GetSelectedElement();
	SetUI(!element.IsNull());
	if (m_IsUI)
	{
		const UILayout layout = UIEditing::MakeLayout(*pLevel);
		if (const UILayout::Item* pItem = layout.Find(element))
			m_Camera.FitBox(glm::vec3(pItem->rect.min.x, -pItem->rect.max.y, 0.f), glm::vec3(pItem->rect.max.x, -pItem->rect.min.y, 0.f), 0.6f, 100.f);
		m_WasUIFramed = true;
		return;
	}
	Bounds bounds;
	for (const ECS::Entity entity : selection.entities)
	{
		if (!pLevel->GetRegistry().Has<UIElementComponent>(entity))
			AddEntityBounds(*pLevel, entity, bounds, true);
	}
	FitBounds(bounds);
}

void RSE::Canvas::FrameLevel()
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel)
		return;
	if (m_IsUI)
	{
		FrameUI();
		return;
	}

	Bounds bounds;
	for (bool visibleOnly : { true, false })
	{
		for (const Layer& layer : pLevel->GetLayers())
		{
			if (visibleOnly && !layer.visible)
				continue;
			for (ECS::Entity root : layer.roots)
				AddEntityBounds(*pLevel, root, bounds, true);
		}
		if (bounds.IsValid())
			break;
	}

	if (bounds.IsValid())
		FitBounds(bounds);
	else
	{
		m_Camera.Reset();
		if (!m_Camera.Is2D())
		{
			m_Camera.SetDefaultAngle();
			m_Camera.FitBox(glm::vec3(-200.f), glm::vec3(200.f));
		}
	}
}

void RSE::Canvas::FitBounds(const Bounds& bounds)
{
	if (!bounds.IsValid())
		return;
	// Something without a size (an empty entity) is shown about as big as a new sprite.
	m_Camera.FitBox(bounds.min, bounds.max, 0.85f, 100.f);
	m_DraggedEntity = ECS::NullEntity;
}

void RSE::Canvas::FollowLevel()
{
	Level* pLevel = Editor::Get()->GetLevel();
	if (!pLevel || m_ImageSize.x < 1.f || m_ImageSize.y < 1.f)
		return;

	SceneManager* pScenes = SceneManager::Get();
	const uint64 generation = pScenes->GetLevelGeneration();
	const LevelDimension dimension = pLevel->GetSettings().dimension;
	// A game that starts its level over does not move the view.
	const bool newLevel = generation != m_LevelGeneration && !(pScenes->IsPlaying() && pScenes->GetActiveLevelPath() == m_LevelPath);
	m_LevelGeneration = generation;
	m_LevelPath = pScenes->GetActiveLevelPath();
	if (!newLevel && dimension == m_LevelDimension)
		return;
	m_LevelDimension = dimension;

	// A new level gets a fresh view; a changed setting keeps the view's angle but shows the level the other way.
	SetCameraMode(dimension == LevelDimension::TwoD ? EditorCamera::Mode::View2D : EditorCamera::Mode::View3D);
	if (newLevel)
		m_Camera.SetDefaultAngle();
	FrameLevel();
}

void RSE::Canvas::CreateRenderTargets(uint32 width, uint32 height)
{
	m_pRenderTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::RenderTarget("Canvas Texture", width, height, Editor::SceneColorFormat,
		RHI::ClearValue::Color(s_ClearColor.r, s_ClearColor.g, s_ClearColor.b, 1.f)));
	if (!m_pRenderTarget)
		RS_LOG_ERROR("Canvas: failed to create the render target ({}x{}).", width, height);

	// Reversed depth: cleared to 0 (far).
	m_pDepthTarget = RHI::GetDevice()->CreateTexture(RHI::TextureDesc::ReadableDepthStencil("Canvas Depth", width, height, Editor::SceneDepthFormat, 0.f));
	if (!m_pDepthTarget)
		RS_LOG_ERROR("Canvas: failed to create the depth target ({}x{}). The 3D view draws without a depth test.", width, height);
}

nlohmann::json RSE::Canvas::GetHistoryState() const
{
	// Both views' values: switching back to the other view finds it as it was.
	return {
		{"camera", CameraToJson(m_Camera)},
		{"otherCamera", CameraToJson(m_OtherCamera)},
		{"ui", m_IsUI},
		{"grid", m_ShowGrid},
		{"colliders", m_ShowColliders},
		{"gizmo", {
			{"operation", ToString(m_GizmoOperation)},
			{"local", m_GizmoLocal},
			{"each", m_GizmoEach},
			{"snap", m_GizmoSnap},
		}},
	};
}

void RSE::Canvas::SetHistoryState(const nlohmann::json& state)
{
	m_IsUI = state.value("ui", false);
	if (const auto camera = state.find("camera"); camera != state.end() && camera->is_object())
		CameraFromJson(m_Camera, *camera);
	if (const auto camera = state.find("otherCamera"); camera != state.end() && camera->is_object())
		CameraFromJson(m_OtherCamera, *camera);
	m_UIEditing.Reset();
	m_ShowGrid = state.value("grid", m_ShowGrid);
	m_ShowColliders = state.value("colliders", m_ShowColliders);
	if (const auto gizmo = state.find("gizmo"); gizmo != state.end() && gizmo->is_object())
	{
		const std::string operation = gizmo->value("operation", std::string("translate"));
		m_GizmoOperation = operation == "rotate" ? GizmoOperation::Rotate : operation == "scale" ? GizmoOperation::Scale : GizmoOperation::Translate;
		m_GizmoLocal = gizmo->value("local", m_GizmoLocal);
		m_GizmoEach = gizmo->value("each", m_GizmoEach);
		m_GizmoSnap = gizmo->value("snap", m_GizmoSnap);
	}
	m_DraggedEntity = ECS::NullEntity;
	m_Orbiting = false;
	m_IsBox = false;

	// The level may have been restored (a new generation): it is the same level, so it is not framed again.
	if (Level* pLevel = Editor::Get()->GetLevel())
	{
		m_LevelGeneration = SceneManager::Get()->GetLevelGeneration();
		m_LevelPath = SceneManager::Get()->GetActiveLevelPath();
		m_LevelDimension = pLevel->GetSettings().dimension;
	}
}

std::string RSE::Canvas::DescribeHistoryChange(const nlohmann::json& before, const nlohmann::json& after) const
{
	const auto member = [](const nlohmann::json& object, const char* pKey) -> nlohmann::json
		{
			return object.is_object() && object.contains(pKey) ? object[pKey] : nlohmann::json();
		};
	if (member(before, "ui") != member(after, "ui"))
		return member(after, "ui") == true ? "Switch to the UI view" : "Leave the UI view";
	const nlohmann::json cameraBefore = member(before, "camera");
	const nlohmann::json cameraAfter = member(after, "camera");
	if (cameraBefore != cameraAfter)
	{
		if (member(cameraBefore, "mode") != member(cameraAfter, "mode"))
			return member(cameraAfter, "mode") == "2d" ? "Switch to the 2D view" : "Switch to the 3D view";
		if (member(cameraBefore, "zoom") != member(cameraAfter, "zoom") || member(cameraBefore, "distance") != member(cameraAfter, "distance"))
			return "Zoom camera"; // Zooming around the cursor also moves the view.
		if (member(cameraBefore, "yaw") != member(cameraAfter, "yaw") || member(cameraBefore, "pitch") != member(cameraAfter, "pitch"))
			return "Orbit camera";
		return "Pan camera";
	}
	if (member(before, "grid") != member(after, "grid"))
		return member(after, "grid") == true ? "Show grid" : "Hide grid";
	if (member(before, "colliders") != member(after, "colliders"))
		return member(after, "colliders") == true ? "Show colliders" : "Hide colliders";
	const nlohmann::json gizmoBefore = member(before, "gizmo");
	const nlohmann::json gizmoAfter = member(after, "gizmo");
	if (member(gizmoBefore, "operation") != member(gizmoAfter, "operation"))
		return "Gizmo: " + member(gizmoAfter, "operation").get<std::string>();
	if (member(gizmoBefore, "local") != member(gizmoAfter, "local"))
		return member(gizmoAfter, "local") == true ? "Gizmo: local axes" : "Gizmo: world axes";
	if (member(gizmoBefore, "each") != member(gizmoAfter, "each"))
		return member(gizmoAfter, "each") == true ? "Gizmo: each around its origin" : "Gizmo: around the middle";
	if (member(gizmoBefore, "snap") != member(gizmoAfter, "snap"))
		return member(gizmoAfter, "snap") == true ? "Gizmo: snap on" : "Gizmo: snap off";
	return "Canvas settings";
}

nlohmann::json RSE::Canvas::GetViewJson() const
{
	const glm::vec3 position = m_Camera.GetPosition();
	nlohmann::json result = {
		{"mode", m_IsUI ? "ui" : m_Camera.Is2D() ? "2d" : "3d"},
		{"center", { m_Camera.center.x, m_Camera.center.y }},
		{"zoom", m_Camera.zoom},
		{"target", { m_Camera.target.x, m_Camera.target.y, m_Camera.target.z }},
		{"distance", m_Camera.distance},
		{"yaw", m_Camera.yaw},
		{"pitch", m_Camera.pitch},
		{"cameraPosition", { position.x, position.y, position.z }},
		{"viewPixels", { m_ImageSize.x, m_ImageSize.y }},
		{"colliders", m_ShowColliders},
	};
	if (m_Camera.Is2D())
	{
		const glm::vec2 halfExtent = glm::vec2(m_ImageSize.x, m_ImageSize.y) * 0.5f / m_Camera.zoom;
		result["visibleMin"] = { m_Camera.center.x - halfExtent.x, m_Camera.center.y - halfExtent.y };
		result["visibleMax"] = { m_Camera.center.x + halfExtent.x, m_Camera.center.y + halfExtent.y };
	}
	return result;
}

void RSE::Canvas::RegisterRemoteCommands()
{
#if RS_REMOTE_CONTROL_ENABLED
	RemoteControl::RegisterCommand({ "editor.canvas_view",
		"The editor canvas camera. 'mode' is '2d' (orthographic, looking down -Z; 'center' is the world XY point in the "
		"middle of the view and 'zoom' pixels per world unit, 1 = 100%) or '3d' (perspective, orbiting 'target' at "
		"'distance', turned by 'yaw' around +Y and 'pitch' up/down, in degrees; yaw 0 and pitch 0 look down -Z). "
		"Switching mode keeps the same view of the XY plane. 'ui' shows only the game's UI: as '2d', where a unit is one of the UI, the top left corner of the "
		"picture is at the origin and Y goes up. 'colliders' shows the outlines of all colliders. Give any field to change it; the answer is the view after "
		"the change (in 2D with the visible world rectangle).",
		R"({"type":"object","properties":{"mode":{"type":"string","enum":["2d","3d","ui"]},)"
		R"("center":{"type":"array","items":{"type":"number"},"minItems":2,"maxItems":2},"zoom":{"type":"number"},)"
		R"("target":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3},"distance":{"type":"number"},)"
		R"("yaw":{"type":"number"},"pitch":{"type":"number"},"colliders":{"type":"boolean"}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			if (params.contains("mode"))
			{
				const std::string mode = params["mode"].get<std::string>();
				if (mode != "2d" && mode != "3d" && mode != "ui")
				{
					reply.Error("'mode' must be '2d', '3d' or 'ui'.");
					return;
				}
				if (mode == "ui")
					SetUI(true);
				else
					SetCameraMode(mode == "2d" ? EditorCamera::Mode::View2D : EditorCamera::Mode::View3D);
			}
			if (params.contains("center"))
				m_Camera.center = glm::vec2(params["center"][0].get<float>(), params["center"][1].get<float>());
			if (params.contains("zoom"))
				m_Camera.zoom = params["zoom"].get<float>();
			if (params.contains("target"))
				m_Camera.target = glm::vec3(params["target"][0].get<float>(), params["target"][1].get<float>(), params["target"][2].get<float>());
			if (params.contains("distance"))
				m_Camera.distance = params["distance"].get<float>();
			if (params.contains("yaw"))
				m_Camera.yaw = params["yaw"].get<float>();
			if (params.contains("pitch"))
				m_Camera.pitch = params["pitch"].get<float>();
			if (params.contains("colliders"))
				m_ShowColliders = params["colliders"].get<bool>();
			m_Camera.Validate();
			reply.Ok(GetViewJson());
		});

	RemoteControl::RegisterCommand({ "editor.frame",
		"Fits something in the editor canvas, as the F key and the Frame Level button do: 'entity' (with its children), "
		"or the whole level (its visible layers) without it. The answer is the view afterwards, as editor_canvas_view gives it.",
		R"({"type":"object","properties":{"entity":{"type":"integer"}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			Level* pLevel = Editor::Get()->GetLevel();
			if (!pLevel)
			{
				reply.Error("No level is open.");
				return;
			}
			if (params.contains("entity") && !params["entity"].is_null())
			{
				const ECS::Entity entity = SceneRemote::ReadEntity(*pLevel, params["entity"]);
				SetUI(false);
				Bounds bounds;
				AddEntityBounds(*pLevel, entity, bounds, true);
				FitBounds(bounds);
			}
			else
				FrameLevel();
			reply.Ok(GetViewJson());
		});

	RemoteControl::RegisterCommand({ "editor.pick",
		"What a click in the editor canvas would select, without selecting it: the entity at 'x' and 'y', in pixels from the top left "
		"corner of the picture ('viewPixels' of editor.canvas_view is its size), and the point in the world that is hit. Null if there is nothing. Not in the UI view.",
		R"({"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"}},"required":["x","y"]})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			Level* pLevel = Editor::Get()->GetLevel();
			if (!pLevel || m_IsUI)
				throw std::runtime_error("The canvas shows no level.");
			const PickResult picked = PickEntity({ params.at("x").get<float>(), params.at("y").get<float>() });
			if (!picked.entity)
				reply.Ok({ {"entity", nullptr} });
			else
				reply.Ok({ {"entity", pLevel->GetId(picked.entity)}, {"name", pLevel->GetEntityName(picked.entity)}, {"point", { picked.point.x, picked.point.y, picked.point.z }} });
		});

	RemoteControl::RegisterCommand({ "editor.align_camera",
		"Moves and turns an entity with a Camera component so that it sees what the editor canvas shows, as Align Camera to View "
		"does. An orthographic camera also gets the canvas's height. The answer is the entity afterwards.",
		R"({"type":"object","properties":{"entity":{"type":"integer"}},"required":["entity"]})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			Level* pLevel = Editor::Get()->GetLevel();
			if (!pLevel)
				throw std::runtime_error("No level is open.");
			const ECS::Entity entity = SceneRemote::ReadEntity(*pLevel, params.at("entity"));
			if (!pLevel->GetRegistry().TryGet<CameraComponent>(entity))
				throw std::runtime_error("The entity has no Camera component.");
			AlignCameraToView(entity);
			reply.Ok(SceneRemote::EntityToJson(*pLevel, entity, true));
		});

	RemoteControl::RegisterCommand({ "editor.gizmo",
		"The gizmo the editor canvas shows on the selected entity: 'operation' (translate, rotate or scale), 'space' "
		"(world or local axes; scale always uses local), 'snap' (on or off) and the snap steps 'snapTranslate' (world "
		"units), 'snapRotate' (degrees) and 'snapScale'. Give any field to change it; the answer is the state after "
		"the change, with whether the mouse is over the gizmo ('hovered') and whether a handle is being dragged ('inUse').",
		R"({"type":"object","properties":{"operation":{"type":"string","enum":["translate","rotate","scale"]},)"
		R"("space":{"type":"string","enum":["world","local"]},"snap":{"type":"boolean"},)"
		R"("snapTranslate":{"type":"number"},"snapRotate":{"type":"number"},"snapScale":{"type":"number"}}})" },
		[this](const nlohmann::json& params, RemoteControl::Reply reply)
		{
			if (params.contains("operation"))
			{
				const std::string operation = params["operation"].get<std::string>();
				if (operation == "translate") m_GizmoOperation = GizmoOperation::Translate;
				else if (operation == "rotate") m_GizmoOperation = GizmoOperation::Rotate;
				else if (operation == "scale") m_GizmoOperation = GizmoOperation::Scale;
				else { reply.Error("'operation' must be translate, rotate or scale."); return; }
			}
			if (params.contains("space"))
			{
				const std::string space = params["space"].get<std::string>();
				if (space != "world" && space != "local") { reply.Error("'space' must be world or local."); return; }
				m_GizmoLocal = space == "local";
			}
			if (params.contains("snap"))
				m_GizmoSnap = params["snap"].get<bool>();
			if (params.contains("snapTranslate"))
				m_SnapTranslate = std::max(params["snapTranslate"].get<float>(), 0.001f);
			if (params.contains("snapRotate"))
				m_SnapRotate = std::max(params["snapRotate"].get<float>(), 0.001f);
			if (params.contains("snapScale"))
				m_SnapScale = std::max(params["snapScale"].get<float>(), 0.001f);
			reply.Ok({
				{"operation", ToString(m_GizmoOperation)},
				{"space", m_GizmoLocal ? "local" : "world"},
				{"snap", m_GizmoSnap},
				{"snapTranslate", m_SnapTranslate},
				{"snapRotate", m_SnapRotate},
				{"snapScale", m_SnapScale},
				{"hovered", ImGuizmo::IsOver()},
				{"inUse", ImGuizmo::IsUsingAny()},
			});
		});
#endif
}
