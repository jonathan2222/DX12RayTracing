#pragma once

#include <RSEngine.h>

#include "Camera2D.h"
#include "Graphics/RHI/RHI.h"

#include "Entity.h"

#include "Maths/GLMDefines.h"
#include "glm/vec2.hpp"
#include "glm/vec3.hpp"

#include "Audio/Sound.h"
#include "Graphics/TextRenderer.h"

class Game1App : public RS::IDisplaySizeChange
{
public:
	Game1App();
	virtual ~Game1App();

    void FixedTick();
    void Tick(const RS::FrameStats& frameStats);

public:
	void OnSizeChange(uint32 width, uint32 height, bool isFullscreen, bool windowed) override;

private:
	void Init();
	void CreateBindingLayout();
	RS::RHI::Ref<RS::RHI::GraphicsPipeline> CreatePipeline(const std::string& shaderPath, const std::string& name);
	void CreateRenderTargets(uint32 width, uint32 height);

	void UpdateEntities(const RS::FrameStats& frameStats);

	struct DrawData;
	void UpdatePlayer(DrawData& drawData);
	// Recorded on the render thread, so they only read the frame's DrawData.
	static void DrawEntities(RS::RHI::CommandContext& context, const DrawData& data, const RS::RHI::Ref<RS::RHI::GraphicsPipeline>& pPipeline,
		const RS::RHI::Ref<RS::RHI::Buffer>& pQuad, uint32 numVertices);
	static void DrawPlayer(RS::RHI::CommandContext& context, const DrawData& data, const RS::RHI::Ref<RS::RHI::GraphicsPipeline>& pPipeline,
		const RS::RHI::Ref<RS::RHI::Buffer>& pQuad, uint32 numVertices);

	void SpawnEnemy(Entity::Type type, float initialSpeed);
	void SpawnBit(const glm::vec2& pos, const glm::vec2& initialSpeed);

	void UpdateEntitiesInstanceData();

	void FindOverlappingEnemiesWithPlayer();

private:
	RS::RHI::Ref<RS::RHI::BindingLayout> m_pBindingLayout;
	RS::RHI::Ref<RS::RHI::GraphicsPipeline> m_pEntitiesPipeline;
	RS::RHI::Ref<RS::RHI::GraphicsPipeline> m_pPlayerPipeline;
	RS::RHI::Ref<RS::RHI::Buffer> m_pQuadVertexBuffer;
	RS::RHI::Ref<RS::RHI::Texture> m_pColorTarget;

	struct RootParameter
	{
		static const uint32 CBVs = 0;
		static const uint32 SRVs = 1;
	};

	uint32 m_NumVertices = 0;

	RS::Camera2D m_Camera;

	// Instande data
	struct InstanceData
	{
		glm::mat4 transform;
		glm::vec3 color;
		uint type;
		float scale = 1.f;
		uint padding0;
		uint padding1;
		uint padding2;
	};
	std::vector<InstanceData> m_InstanceData; // Uploaded every frame.

	// One frame's drawing, copied into the render pass.
	struct DrawData
	{
		glm::mat4 camera;
		std::vector<InstanceData> instances;
		bool drawPlayer = false;
		glm::mat4 playerTransform;
		float playerBorderWidth = 0.f;
		std::vector<RS::TextRenderer::RenderItem> text;
	};

	// Game data
	glm::vec2 m_WorldSize;
	std::vector<Entity> m_Entities;
	std::vector<uint> m_EntitiesThatOverlapPlayer;
	uint m_ActiveEntities = 0;

	glm::vec2 m_PlayerPosition;
	glm::vec2 m_PlayerSize = glm::vec2(3.f, 3.f);

	uint m_PlayerMaxHealth = 100;
	int m_PlayerCurrentHealth = 100;

	// Sounds
	RS::Sound* pButtonOnSound = nullptr;
	RS::Sound* pBackgroundSound = nullptr;
};
