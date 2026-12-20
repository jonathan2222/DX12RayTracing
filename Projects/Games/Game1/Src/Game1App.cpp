#include "Game1App.h"

#include "Core/CorePlatform.h"

#include "Maths/RSMatrix.h"

#include "Loaders/openfbx/FBXLoader.h"

//#define GLM_FORCE_LEFT_HANDED 
#include "Maths/GLMDefines.h"
#include "glm/vec4.hpp"
#include "glm/mat4x4.hpp"
#include "glm/ext/matrix_transform.hpp"
#include "glm/ext/matrix_clip_space.hpp"
#include <glm/gtx/norm.hpp>

#include "Core/Console.h"

#include "Graphics/TextRenderer.h"
#include "Graphics/RenderCore.h"
#include "Render/ImGuiRenderer.h"
#include "Render/Renderer.h"

#include "Audio/AudioSystem.h"
#include "Audio/Filters/LowpassFilter.h"
#include "Profiler/Profiler.h"

RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.player.borderWidth", g_PlayerBorderWidth, 0.1f, "Player Border Width");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.player.attackSpeed", g_PlayerAttackSpeed, 1.5f, "Player Attack Speed in Seconds");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.player.attackDuration", g_PlayerAttackDuration, 0.4f, "Player Attack Duration in Seconds");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.player.attackDamage", g_PlayerAttackDamage, 50.f, "Player Attack Damage");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.bits.spread", g_BitSpread, 2.f, "Bit spread");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.bits.friction", g_BitFriction, 1.25f, "Bit friction");
RS_ADD_GLOBAL_CONSOLE_VAR(float, "Game1App.bits.maxPickupSpeed", g_BitMaxPickupSpeed, 1.25f, "Bit max pickup speed");
RS_ADD_GLOBAL_READONLY_CONSOLE_VAR(uint, "Game1App.activeEntities", g_ActiveEntities, 0, "Active entities");
RS_ADD_GLOBAL_READONLY_CONSOLE_VAR(uint, "Game1App.killCount", g_killCount, 0, "Number of kills");
RS_ADD_GLOBAL_READONLY_CONSOLE_VAR(uint, "Game1App.bits.count", g_BitCount, 0, "Number of bits");

Game1App::Game1App()
{
    Init();
}

Game1App::~Game1App()
{
    // GPU resources are released when the GPU is done with them.
}

void Game1App::FixedTick()
{
}

void Game1App::Tick(const RS::FrameStats& frameStats)
{
    RS_PROFILE_SCOPE_G("Game1", "Tick", 0);
    static bool sCameraIsActive = false;
    if (RS::Input::Get()->IsKeyClicked(RS::Key::C))
    {
        sCameraIsActive ^= 1;
        if (sCameraIsActive) RS::Input::Get()->LockMouse();
        else                 RS::Input::Get()->UnlockMouse();
    }
    //if (sCameraIsActive)
    m_Camera.Update(frameStats.frame.currentDT);

    // == Update ==

    // Update enemy positions
    UpdateEntities(frameStats);

    g_ActiveEntities = m_ActiveEntities;

    // Spawn new enemies
    static float time = 0.f;
    time += frameStats.frame.currentDT;
    if (time > 1.f)
    {
        float r = RS::Utils::Rand01();
        Entity::Type type = Entity::Type::EASY_ENEMY;
        if (r < 0.6)
            type = Entity::Type::EASY_ENEMY;
        else
            type = Entity::Type::NORMAL_ENEMY;
        SpawnEnemy(type, 4.f);
        time = 0.f;
    }

    // == Render ==
    // What the pass draws is collected here and copied into it: it is recorded on the render thread.
    DrawData drawData;
    UpdateEntitiesInstanceData();
    drawData.camera = glm::transpose(m_Camera.GetProjection() * m_Camera.GetView());
    drawData.instances.assign(m_InstanceData.begin(), m_InstanceData.begin() + std::min<size_t>(m_ActiveEntities, m_InstanceData.size()));

    static bool isAttacking = false;
    bool firstAttackFrame = false;
    static float attackSpeedTime = 0.f;
    static float attackDuration = 0.f;
    if (!isAttacking)
    {
        attackSpeedTime += frameStats.frame.currentDT;
        if (attackSpeedTime > g_PlayerAttackSpeed)
        {
            isAttacking = true;
            attackSpeedTime = 0.f;
            firstAttackFrame = true;
        }
    }
    else
    {
        attackDuration += frameStats.frame.currentDT;
        if (attackDuration > g_PlayerAttackDuration)
        {
            isAttacking = false;
            attackDuration = 0.f;
        }
    }

    if (!isAttacking)
        UpdatePlayer(drawData);
    
    if (firstAttackFrame)
    {
        if (pButtonOnSound)
            pButtonOnSound->Play();
        // Damage entities
        for (uint i : m_EntitiesThatOverlapPlayer)
        {
            Entity& ent = m_Entities[i];
            if (Entity::IsEnemy(ent.m_Type))
            {
                ent.m_Health -= g_PlayerAttackDamage;

                Entity::EntityInfo info = Entity::GetEntityInfoFromType(ent.m_Type);

                m_PlayerCurrentHealth -= info.attack;
                if (m_PlayerCurrentHealth <= 0)
                {
                    // Player is dead!
                }

                // Spawn Bits!
                if (ent.m_Health <= 0)
                {
                    for (uint bitIndex = 0; bitIndex < info.bitCount; bitIndex++)
                        SpawnBit(ent.m_Position, ent.m_Velocity);
                }
            }
        }

        // Initialize scree shake.
    }

    // Gather bits
    for (uint i : m_EntitiesThatOverlapPlayer)
    {
        Entity& ent = m_Entities[i];
        if (ent.m_Type == Entity::Type::BIT)
        {
            float v2 = glm::length2(ent.m_Velocity);
            if (v2 > g_BitMaxPickupSpeed)
                continue;
            g_BitCount++;
            ent.m_Health = 0;
        }
    }

    std::string score = RS::Utils::Format("Kills: {}", g_killCount);
    RS::TextRenderer::Get()->RenderText(score, 50, (uint)(RS::Display::Get()->GetHeight() * 0.9f), 1.f, glm::vec3(0.f, 0.f, 1.f));
    std::string health = RS::Utils::Format("Health: {}", m_PlayerCurrentHealth);
    RS::TextRenderer::Get()->RenderText(health, 50, (uint)(RS::Display::Get()->GetHeight() * 0.9f - 50), 1.f, glm::vec3(0.f, 0.f, 1.f));
    std::string bits = RS::Utils::Format("Bits: {}", g_BitCount);
    RS::TextRenderer::Get()->RenderText(bits, 50, (uint)(RS::Display::Get()->GetHeight() * 0.9f - 100), 1.f, glm::vec3(0.f, 0.f, 1.f));

    drawData.text = RS::TextRenderer::Get()->TakeRenderItems();

    auto pDrawData = std::make_shared<const DrawData>(std::move(drawData));
    RS::RenderGraph& graph = RS::Renderer::Get()->GetGraph();
    const RS::RGTexture color = graph.Import(m_pColorTarget);
    graph.AddPass("Game1", RS::RGQueue::Graphics,
        [&](RS::RGBuilder& builder)
        {
            builder.WriteRenderTarget(color);
            builder.Read(m_pQuadVertexBuffer, RS::RHI::ResourceState::VertexAndConstantBuffer);
            RS::TextRenderer::Get()->DeclareReads(builder, pDrawData->text);
        },
        [pDrawData, color, pEntities = m_pEntitiesPipeline, pPlayer = m_pPlayerPipeline, pQuad = m_pQuadVertexBuffer,
         numVertices = m_NumVertices](RS::RGContext& ctx)
        {
            RS::RHI::CommandContext& context = ctx.GetCommandContext();
            RS::RHI::Texture& target = ctx.Get(color);
            context.SetRenderTarget(&target);
            context.ClearColor(target);
            context.SetViewportAndScissor(0, 0, target.GetWidth(), target.GetHeight());
            DrawEntities(context, *pDrawData, pEntities, pQuad, numVertices);
            DrawPlayer(context, *pDrawData, pPlayer, pQuad, numVertices);
            RS::TextRenderer::Get()->Render(context, ctx.GetRef(color), pDrawData->text);
        });

    // Console and notifications on top.
    if (RS::Console::Get()->IsEnabled() || ImGui::HasToastNotifications())
    {
        RS::ImGuiRenderer::Get()->Draw([&]()
            {
                RS::Console::Get()->Render();

                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.f);
                ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(43.f / 255.f, 43.f / 255.f, 43.f / 255.f, 100.f / 255.f));
                ImGui::RenderNotifications();
                ImGui::PopStyleVar(1);
                ImGui::PopStyleColor(1);
            });
    }
    // ImGui is drawn on top before it is presented.
    RS::Renderer::Get()->Present(m_pColorTarget);
}

void Game1App::OnSizeChange(uint32 width, uint32 height, bool isFullscreen, bool windowed)
{
    RS_UNUSED(isFullscreen);
    RS_UNUSED(windowed);
    if (width == 0 || height == 0)
        return;
    CreateRenderTargets(width, height);
}

void Game1App::CreateRenderTargets(uint32 width, uint32 height)
{
    m_pColorTarget = RS::RHI::GetDevice()->CreateTexture(RS::RHI::TextureDesc::RenderTarget("Game1 Color", width, height, RS::Format::RGBA8_UNORM,
        RS::RHI::ClearValue::Color(0.02f, 0.02f, 0.02f, 1.0f)));
    RS_ASSERT(m_pColorTarget, "Game1: failed to create the color target ({}x{}).", width, height);
}

void Game1App::Init()
{
    float aspect = RS::Display::Get()->GetAspectRatio();
    m_WorldSize = glm::vec2(20 * aspect, 20);
    m_Camera.Init(-m_WorldSize.x * .5f, m_WorldSize.x * .5f, -m_WorldSize.y*.5f, m_WorldSize.y*.5f, -10.f, 10.f, { 0.f, 0.f, 1.f });

    CreateBindingLayout();
    m_pEntitiesPipeline = CreatePipeline("Game/EntityShader.hlsl", "Game1 Entities Pipeline");
    m_pPlayerPipeline = CreatePipeline("Game/PlayerShader.hlsl", "Game1 Player Pipeline");
    RS_ASSERT(m_pEntitiesPipeline && m_pPlayerPipeline, "Game1: failed to create the pipelines. See the log for the reason.");

    // A quad, made of two triangles.
    struct Vertex
    {
        glm::vec3 position;
        glm::vec2 uv;
    };
    Vertex quadVertices[] =
    {
        { { -.5f, +.5f, 0.0f }, { 0.0f, 1.0f } }, // TL
        { { +.5f, +.5f, 0.0f }, { 1.0f, 1.0f } }, // TR
        { { -.5f, -.5f, 0.0f }, { 0.0f, 0.0f } }, // BL

        { { +.5f, +.5f, 0.0f }, { 1.0f, 1.0f } }, // TR
        { { +.5f, -.5f, 0.0f }, { 1.0f, 0.0f } }, // BR
        { { -.5f, -.5f, 0.0f }, { 0.0f, 0.0f } }  // BL
    };
    m_NumVertices = 6;
    m_pQuadVertexBuffer = RS::RHI::GetDevice()->CreateBuffer(RS::RHI::BufferDesc::VertexBuffer("Game1 Quad", m_NumVertices, sizeof(Vertex)), quadVertices);

    CreateRenderTargets(RS::Display::Get()->GetWidth(), RS::Display::Get()->GetHeight());

    // Audio
    std::string audioBasePath = RS::Engine::GetDataFilePath(false) + RS_AUDIO_PATH;
    pButtonOnSound = RS::AudioSystem::Get()->CreateSound(audioBasePath + "SoundEffects/ButtonOn.mp3");
    if (pButtonOnSound)
        pButtonOnSound->SetVolume(0.015f);

    pBackgroundSound = RS::AudioSystem::Get()->CreateSound(audioBasePath + "Music/MedievalMusic.mp3");
    if (pBackgroundSound)
    {
        pBackgroundSound->SetVolume(0.018f);
        pBackgroundSound->SetLoop(true);
        pBackgroundSound->AddFilter(new RS::LowpassFilter());
        pBackgroundSound->Play();
    }
}

void Game1App::CreateBindingLayout()
{
    // Matches the registers in EntityShader.hlsl and PlayerShader.hlsl.
    const uint32 srvSpace = 1;
    RS::RHI::BindingLayoutDesc layoutDesc;
    layoutDesc.name = "Game1 Binding Layout";
    layoutDesc.parameters.resize(2);
    layoutDesc.parameters[RootParameter::CBVs] = RS::RHI::BindingParameter::ConstantBuffer(0);
    layoutDesc.parameters[RootParameter::SRVs] = RS::RHI::BindingParameter::BufferSRV(0, srvSpace, RS::RHI::ShaderVisibility::Vertex);
    m_pBindingLayout = RS::RHI::GetDevice()->CreateBindingLayout(layoutDesc);
}

RS::RHI::Ref<RS::RHI::GraphicsPipeline> Game1App::CreatePipeline(const std::string& shaderPath, const std::string& name)
{
    RS::RHI::Device* pDevice = RS::RHI::GetDevice();
    if (!m_pBindingLayout)
        return nullptr;

    RS::RHI::ShaderDesc shaderDesc;
    shaderDesc.path = shaderPath;
    shaderDesc.typeFlags = RS::ShaderTypeFlag::Pixel | RS::ShaderTypeFlag::Vertex;
    RS::RHI::Ref<RS::RHI::Shader> pShader = pDevice->CreateShader(shaderDesc);
    if (!pShader)
        return nullptr;

    RS::RHI::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.name = name;
    pipelineDesc.shader = pShader;
    pipelineDesc.bindingLayout = m_pBindingLayout;
    pipelineDesc.rasterizerState.cullMode = RS::RHI::RasterizerState::CullMode::None;
    pipelineDesc.rasterizerState.winding = RS::RHI::RasterizerState::Winding::CW;
    pipelineDesc.depthStencilState = RS::RenderCore::DepthStateDisabled;
    pipelineDesc.blendState = RS::RenderCore::BlendDisable;
    pipelineDesc.inputLayout = {
        { "SV_POSITION", 0, RS::Format::RGB32_FLOAT, 0, 0, RS::RHI::InputClassification::PerVertex, 0 },
        { "UV", 0, RS::Format::RG32_FLOAT, 0, 12, RS::RHI::InputClassification::PerVertex, 0 },
    };
    pipelineDesc.renderTargetFormats = { RS::Format::RGBA8_UNORM };
    return pDevice->CreateGraphicsPipeline(pipelineDesc);
}

void Game1App::DrawEntities(RS::RHI::CommandContext& context, const DrawData& data, const RS::RHI::Ref<RS::RHI::GraphicsPipeline>& pPipeline,
    const RS::RHI::Ref<RS::RHI::Buffer>& pQuad, uint32 numVertices)
{
    if (data.instances.empty() || !pPipeline)
        return;

    RS_PROFILE_GPU_SCOPE(context, "Entities");
    context.SetPipeline(*pPipeline);
    context.SetVertexBuffer(0, *pQuad);

    struct VertexConstantBufferData
    {
        glm::mat4 camera;
    } vertexViewData;
    vertexViewData.camera = data.camera;
    context.SetDynamicConstantBuffer(RootParameter::CBVs, vertexViewData);
    context.SetDynamicBufferSRV(RootParameter::SRVs, data.instances.size() * sizeof(InstanceData), data.instances.data());
    context.DrawInstanced(numVertices, (uint32)data.instances.size(), 0, 0);
}

void Game1App::UpdatePlayer(DrawData& drawData)
{
    glm::vec2 mousePos = RS::Input::Get()->GetMousePos() / RS::Display::Get()->GetSize();
    mousePos.y = 1.f - mousePos.y;
    mousePos *= m_WorldSize;
    mousePos -= m_WorldSize * 0.5f;
    m_PlayerPosition = mousePos;

    drawData.drawPlayer = true;
    drawData.playerTransform = glm::transpose(m_Camera.GetProjection() * m_Camera.GetView() * glm::translate(glm::vec3(mousePos, 0.f)) * glm::scale(glm::vec3(m_PlayerSize, 1.f)));
    drawData.playerBorderWidth = g_PlayerBorderWidth;
}

void Game1App::DrawPlayer(RS::RHI::CommandContext& context, const DrawData& data, const RS::RHI::Ref<RS::RHI::GraphicsPipeline>& pPipeline,
    const RS::RHI::Ref<RS::RHI::Buffer>& pQuad, uint32 numVertices)
{
    if (!data.drawPlayer || !pPipeline)
        return;

    RS_PROFILE_GPU_SCOPE(context, "Player");
    context.SetPipeline(*pPipeline);
    context.SetVertexBuffer(0, *pQuad);

    struct VertexConstantBufferData
    {
        glm::mat4 camera;
        float uvBorderWidth;
    } vertexViewData;
    vertexViewData.camera = data.playerTransform;
    vertexViewData.uvBorderWidth = data.playerBorderWidth;
    context.SetDynamicConstantBuffer(RootParameter::CBVs, vertexViewData);
    context.Draw(numVertices);
}

void Game1App::UpdateEntities(const RS::FrameStats& frameStats)
{
    for (uint i = 0; i < m_ActiveEntities; i++)
    {
        Entity& ent = m_Entities[i];
        ent.m_Position += ent.m_Velocity * frameStats.frame.currentDT;

        float v2 = glm::length2(ent.m_Velocity);
        if (ent.m_Friction > FLT_EPSILON)
        {
            if (v2 > 0.005)
                ent.m_Velocity -= ent.m_Velocity * ent.m_Friction * frameStats.frame.currentDT;
            else
                ent.m_Velocity = glm::vec2(0.f, 0.f);
        }

        if (ent.m_Type == Entity::Type::BIT)
        {
            ent.m_Scale = RS::Utils::Lerp(1.f, 1.5f, RS::Utils::Smoothstep(0.005f, 5.f, v2));
        }

        // Remove entities outside of bounds and only when they are going away from the playing area.
        bool isHeadingOutside = glm::dot(ent.m_Position, ent.m_Velocity) > 0.f;
        bool isOutsideWorld =   std::abs(ent.m_Position.x) > m_WorldSize.x * 0.5f * 1.1f &&
                                std::abs(ent.m_Position.y) > m_WorldSize.y * 0.5f * 1.1f;
        bool isDead = ent.m_Health < FLT_EPSILON;
        if (isDead)
            g_killCount++;

        bool shouldBeRemoved = (isHeadingOutside && isOutsideWorld) || isDead;
        if (shouldBeRemoved)
        {
            m_ActiveEntities--;
            if (i != (int)m_ActiveEntities)
            {
                m_Entities[i] = m_Entities[m_ActiveEntities];
                i--;
            }
            m_Entities.pop_back();
        }
    }

    FindOverlappingEnemiesWithPlayer();
}

void Game1App::SpawnEnemy(Entity::Type type, float initialSpeed)
{
    // == Add enemy ==
    
    // Spawn the enemy outside the view, pick position from a random angle around the unit circle.
    float angle = RS::Utils::RandRad();
    glm::vec2 spawnPoint(std::cos(angle), std::sin(angle));
    spawnPoint *= std::max(m_WorldSize.x, m_WorldSize.y) * 0.5f;
    spawnPoint *= 1.1f; // Add extra distance such that we cannot see them being spawned in.
    
    // Pick the velocity to point towards an area around the center of the screen.
    angle = RS::Utils::RandRad();
    glm::vec2 velocity(std::cos(angle), std::sin(angle));
    velocity *= std::min(m_WorldSize.x, m_WorldSize.y) * 0.5f * 0.5f;
    velocity = glm::normalize(velocity - spawnPoint) * initialSpeed;
    m_Entities.emplace_back(type, spawnPoint, velocity);

    m_ActiveEntities++;
    
    // Add entity to instance data
    Entity::EntityInfo info = Entity::GetEntityInfoFromType(type);
    InstanceData instanceData;
    instanceData.transform = glm::transpose(glm::translate(glm::vec3(spawnPoint, 0.f)) * glm::scale(glm::vec3(info.size, 1.f)));
    instanceData.type = (uint)type;
    instanceData.color = info.color;
    
    if (m_ActiveEntities > (uint)m_InstanceData.size())
    {
        m_InstanceData.push_back(instanceData);
    }
    else
    {
        m_InstanceData[m_ActiveEntities - 1] = instanceData;
    }
}

void Game1App::SpawnBit(const glm::vec2& pos, const glm::vec2& initialSpeed)
{
    float spread = g_BitSpread; // In world space

    // Spawn the bit in a unit circle around the given position.
    float angle = RS::Utils::RandRad();
    glm::vec2 velocity(std::cos(angle), std::sin(angle));
    velocity *= spread;
    velocity += initialSpeed;
    float friction = g_BitFriction;
    m_Entities.emplace_back(Entity::Type::BIT, pos, velocity, friction);

    m_ActiveEntities++;

    // Add entity to instance data
    Entity::EntityInfo info = Entity::GetEntityInfoFromType(Entity::Type::BIT);
    InstanceData instanceData;
    instanceData.transform = glm::transpose(glm::translate(glm::vec3(pos, 0.f)) * glm::scale(glm::vec3(info.size, 1.f)));
    instanceData.type = (uint)Entity::Type::BIT;
    instanceData.color = info.color;

    if (m_ActiveEntities > (uint)m_InstanceData.size())
    {
        m_InstanceData.push_back(instanceData);
    }
    else
    {
        m_InstanceData[m_ActiveEntities - 1] = instanceData;
    }
}

void Game1App::UpdateEntitiesInstanceData()
{
    if (m_InstanceData.empty())
        return;

    //RS_ASSERT(m_InstanceData.size() == m_Enemies.size(), "Cannot update buffer if the data sizes differ!");

    // Transfer enemy data
    uint counter = 0;
    for (uint i = 0; i < m_ActiveEntities; i++)
    {
        Entity& entity = m_Entities[i];
        Entity::EntityInfo info = Entity::GetEntityInfoFromType(entity.m_Type);

        InstanceData& instance = m_InstanceData[i];
        instance.transform = glm::transpose(glm::translate(glm::vec3(entity.m_Position, 0.f)) * glm::scale(glm::vec3(info.size, 1.f)));
        instance.type = (uint)entity.m_Type;
        instance.scale = entity.m_Scale;

        bool isOverlapping = false;
        uint overlappingEntityIdx = counter < m_EntitiesThatOverlapPlayer.size() ? m_EntitiesThatOverlapPlayer[counter] : (uint)-1;
        if (overlappingEntityIdx != (uint)-1)
        {
            if (overlappingEntityIdx == i)
            {
                isOverlapping = true;
                counter++;
            }
        }

        instance.color = isOverlapping ? glm::vec3(1.f, 1.f, 0.f) : info.color;
    }
    // The data is uploaded to the GPU when drawing (DrawEntites).
}

void Game1App::FindOverlappingEnemiesWithPlayer()
{
    struct AABB
    {
        glm::vec2 minP;
        glm::vec2 maxP;
        AABB(const glm::vec2& center, const glm::vec2& size)
            : minP(center-size*.5f), maxP(center+size*.5f) {}
        bool IsOverlapping(const AABB& other)
        {
            bool overlap = (minP.x < other.maxP.x && maxP.x > other.minP.x) && (minP.y < other.maxP.y && maxP.y > other.minP.y);
            bool aContainsB = (minP.x < other.minP.x && maxP.x > other.maxP.x) && (minP.y < other.minP.y && maxP.y > other.maxP.y);
            bool bContainsA = (minP.x > other.minP.x && maxP.x < other.maxP.x) && (minP.y > other.minP.y && maxP.y < other.maxP.y);
            return overlap || aContainsB || bContainsA;
        }
    };

    AABB playerAABB(m_PlayerPosition, m_PlayerSize);
    m_EntitiesThatOverlapPlayer.clear();
    for (uint i = 0; i < (uint)m_Entities.size(); i++)
    {
        Entity& ent = m_Entities[i];
        Entity::EntityInfo info = Entity::GetEntityInfoFromType(ent.m_Type);
        AABB aabb(ent.m_Position, info.size);
        if (aabb.IsOverlapping(playerAABB))
            m_EntitiesThatOverlapPlayer.push_back(i);
    }
}
