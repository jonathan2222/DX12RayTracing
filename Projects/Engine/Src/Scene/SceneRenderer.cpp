#include "PreCompiled.h"
#include "Scene/SceneRenderer.h"

#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"
#include "Render/Renderer.h"
#include "Scene/PostProcess.h"
#include "Scene/UI.h"

namespace RS
{
	namespace
	{
		struct TonemapBindings : public RHI::ShaderBindings
		{
			RSE_TEXTURE_BINDING(hdr);
			RSE_SCALAR_BINDING(float, exposure);
		};

		struct StretchBindings : public RHI::ShaderBindings
		{
			RSE_TEXTURE_BINDING(picture);
		};
	}

	void SceneRenderer::Init(Format colorFormat, Format depthFormat)
	{
		m_ColorFormat = colorFormat;
		m_DepthFormat = depthFormat;
		m_SpriteRenderer.Init(colorFormat, depthFormat);
		if (!m_MeshRenderer.Init(HdrFormat, depthFormat))
			return;

		RHI::Device* pDevice = RHI::GetDevice();
		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Tonemap.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<TonemapBindings>();
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Tonemap Pipeline";
		pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
		pipelineDesc.blendState = RenderCore::BlendDisable;
		pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.renderTargetFormats = { colorFormat };
		if (pipelineDesc.shader)
			m_pTonemapPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		if (!m_pTonemapPipeline)
			RS_LOG_ERROR("SceneRenderer: failed to create the pipeline from '{}'. Meshes will not render.", shaderDesc.path);
	}

	void SceneRenderer::Release()
	{
		m_SpriteRenderer.Release();
		m_MeshRenderer.Release();
		m_GridRenderer.Release();
		m_pTonemapPipeline.reset();
		m_pStretchPipeline.reset();
		m_PostProcesses.clear();
		m_PostProcessVersion = 0;
	}

	void SceneRenderer::InitStretch()
	{
		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Stretch.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<StretchBindings>();
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Stretch Pipeline";
		pipelineDesc.shader = RHI::GetDevice()->CreateShader(shaderDesc);
		pipelineDesc.blendState = RenderCore::BlendDisable;
		pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.renderTargetFormats = { m_ColorFormat };
		if (pipelineDesc.shader)
			m_pStretchPipeline = RHI::GetDevice()->CreateGraphicsPipeline(pipelineDesc);
		if (!m_pStretchPipeline)
			RS_LOG_ERROR("SceneRenderer: failed to create the pipeline from '{}'.", shaderDesc.path);
	}

	void SceneRenderer::UpdatePostProcesses()
	{
		if (m_PostProcessVersion == PostProcesses::GetVersion())
			return;
		m_PostProcessVersion = PostProcesses::GetVersion();
		m_PostProcesses.clear();
		if (PostProcesses::GetAll().empty() || !m_MeshRenderer.IsReady() || !m_MeshRenderer.InitSurface())
			return;
		for (const PostProcesses::Effect& effect : PostProcesses::GetAll())
		{
			RHI::ShaderDesc shaderDesc;
			shaderDesc.path = effect.shader;
			shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<PostProcessBindings>();
			shaderDesc.isInternalPath = effect.isInternal;
			shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
			RHI::GraphicsPipelineDesc pipelineDesc;
			pipelineDesc.name = "Post Process " + effect.name;
			pipelineDesc.shader = RHI::GetDevice()->CreateShader(shaderDesc);
			pipelineDesc.blendState = RenderCore::BlendDisable;
			pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
			pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
			pipelineDesc.renderTargetFormats = { m_ColorFormat };
			RHI::Ref<RHI::GraphicsPipeline> pPipeline;
			if (pipelineDesc.shader)
				pPipeline = RHI::GetDevice()->CreateGraphicsPipeline(pipelineDesc);
			if (pPipeline)
				m_PostProcesses[effect.name] = pPipeline;
			else
				RS_LOG_ERROR("SceneRenderer: failed to create the post process '{}' from '{}'. It is not used.", effect.name, effect.shader);
		}
	}

	RHI::Ref<RHI::GraphicsPipeline> SceneRenderer::FindPostProcess(const Level& level, const PostProcessComponent*& pOutComponent) const
	{
		RHI::Ref<RHI::GraphicsPipeline> pPipeline;
		if (m_PostProcesses.empty() || level.GetRegistry().Count<PostProcessComponent>() == 0)
			return pPipeline;
		level.ForEachInDrawOrder([&](ECS::Entity entity, const Layer&, uint32)
			{
				const PostProcessComponent* pComponent = pPipeline ? nullptr : level.GetRegistry().TryGet<PostProcessComponent>(entity);
				if (!pComponent || !pComponent->enabled)
					return;
				const auto it = m_PostProcesses.find(pComponent->effect);
				if (it == m_PostProcesses.end())
					return;
				pPipeline = it->second;
				pOutComponent = pComponent;
			});
		return pPipeline;
	}

	void SceneRenderer::Render(RenderGraph& graph, const Level* pLevel, const std::vector<SceneTarget>& targets)
	{
		RS_PROFILE_SCOPE_G("Scene", "Render", 0);

		UpdatePostProcesses();
		const PostProcessComponent* pPostProcess = nullptr;
		const RHI::Ref<RHI::GraphicsPipeline> pPostPipeline = pLevel ? FindPostProcess(*pLevel, pPostProcess) : nullptr;

		std::vector<MeshView> meshViews;
		for (const SceneTarget& target : targets)
		{
			if (pLevel && target.view && target.drawLevel)
			{
				const bool hasDepth = target.view->depthSorted && target.pDepth;
				meshViews.push_back({ target.view->GetViewProjection(), hasDepth, hasDepth && pPostPipeline && RHI::HasAnyFlag(target.pDepth->GetDesc().usage, RHI::TextureUsage::ShaderResource) });
			}
		}
		std::vector<std::shared_ptr<const MeshDrawList>> meshLists;
		if (!meshViews.empty())
			meshLists = m_MeshRenderer.Extract(graph, *pLevel, meshViews);

		size_t meshView = 0;
		for (const SceneTarget& target : targets)
		{
			if (!target.pColor)
			{
				if (pLevel && target.view && target.drawLevel)
					++meshView;
				continue;
			}

			// Collected now; the pass draws them on the render thread while the level changes for the next frame.
			std::shared_ptr<const MeshDrawList> pMeshes;
			std::shared_ptr<const SpriteDrawList> pSprites;
			bool depthTest = false;
			bool isPostProcessed = false;
			glm::vec3 clearColor(0.f);
			if (target.view)
				clearColor = target.view->clearColor;
			if (pLevel && target.view && target.drawLevel)
			{
				depthTest = meshViews[meshView].depthTest;
				isPostProcessed = meshViews[meshView].surface;
				pMeshes = meshLists[meshView++];
				SpriteRenderOptions options;
				if (target.view->depthSorted)
				{
					options.order = SpriteRenderOptions::Order::BackToFront;
					options.cameraPosition = target.view->position;
					options.cameraForward = target.view->forward;
					options.depthTest = depthTest;
				}
				pSprites = std::make_shared<const SpriteDrawList>(m_SpriteRenderer.Extract(*pLevel, target.view->GetViewProjection(), options));
			}

			// Copies: the pass may run after the renderer is gone.
			const bool hasGrid = target.grid && target.view;
			if (hasGrid && !m_GridRenderer.IsInitialized())
				m_GridRenderer.Init(m_ColorFormat, m_DepthFormat);
			const auto drawGrid = [grid = target.grid.value_or(SceneGrid{}), view = target.view.value_or(SceneView{}), renderer = hasGrid ? m_GridRenderer : GridRenderer{},
				width = target.pColor->GetWidth(), height = target.pColor->GetHeight()](RHI::CommandContext& context, bool depthTest)
				{
					renderer.Draw(context, grid, view, width, height, depthTest);
				};

			std::shared_ptr<const SpriteDrawList> pUI;
			if (pLevel && target.ui)
			{
				const UILayout layout = UI::MakeLayout(*pLevel, target.ui->pictureSize, target.ui->shown);
				if (!layout.items.empty())
					pUI = std::make_shared<const SpriteDrawList>(m_SpriteRenderer.ExtractUI(*pLevel, layout, target.ui->viewProjection.value_or(UI::GetProjection(layout))));
			}

			// The meshes, in HDR. They clear the depth and leave theirs for the sprites.
			const bool hasMeshes = pMeshes && !pMeshes->IsEmpty() && m_pTonemapPipeline;
			isPostProcessed &= hasMeshes;
			struct MeshPassData { RGTexture color, depth, surface; };
			MeshPassData meshPass;
			if (hasMeshes)
			{
				meshPass = graph.AddPass<MeshPassData>(target.name + " Meshes", RGQueue::Graphics,
					[&](RGBuilder& builder, MeshPassData& data)
					{
						data.color = builder.WriteRenderTarget(builder.Create(RHI::TextureDesc::RenderTarget("Scene HDR",
							target.pColor->GetWidth(), target.pColor->GetHeight(), HdrFormat)));
						if (depthTest)
							data.depth = builder.Write(target.pDepth, RHI::ResourceState::DepthWrite);
						if (isPostProcessed)
							data.surface = builder.WriteRenderTarget(builder.Create(RHI::TextureDesc::RenderTarget("Scene Surface",
								target.pColor->GetWidth(), target.pColor->GetHeight(), MeshRenderer::SurfaceFormat)));
						MeshRenderer::DeclareReads(builder, *pMeshes);
					},
					[pMeshes](const MeshPassData& data, RGContext& ctx)
					{
						RHI::CommandContext& context = ctx.GetCommandContext();
						RHI::Texture& color = ctx.Get(data.color);
						RHI::Texture* pDepth = data.depth.IsValid() ? &ctx.Get(data.depth) : nullptr;
						const float clear[4] = {};
						context.ClearColor(color, clear);
						if (pDepth)
							context.ClearDepth(*pDepth);
						if (data.surface.IsValid())
						{
							RHI::Texture& surface = ctx.Get(data.surface);
							context.ClearColor(surface, clear);
							RHI::Texture* const colorTargets[] = { &color, &surface };
							context.SetRenderTargets(colorTargets, pDepth);
						}
						else
							context.SetRenderTarget(&color, pDepth);
						context.SetViewportAndScissor(0, 0, color.GetWidth(), color.GetHeight());
						MeshRenderer::Draw(ctx, *pMeshes);
					});
			}

			// The game's own look. It makes every pixel, so the pass after it only adds to it.
			const float exposure = pLevel ? std::exp2(pLevel->GetSettings().lighting.exposure) : 1.f;
			if (isPostProcessed)
			{
				PostProcessBindings bindings;
				bindings.viewProjection = target.view->GetViewProjection();
				bindings.inverseViewProjection = glm::inverse(target.view->GetViewProjection());
				bindings.eye = glm::vec4(target.view->position, 1.f);
				bindings.forward = glm::vec4(target.view->forward, 0.f);
				bindings.clearColor = glm::vec4(clearColor, 1.f);
				bindings.parametersA = pPostProcess->parametersA;
				bindings.parametersB = pPostProcess->parametersB;
				bindings.parametersC = pPostProcess->parametersC;
				bindings.parametersD = pPostProcess->parametersD;
				bindings.size = glm::vec2((float)target.pColor->GetWidth(), (float)target.pColor->GetHeight());
				bindings.exposure = exposure;
				TextureCache& textures = Renderer::Get()->GetTextures();
				bindings.picture = pPostProcess->texture.empty() ? textures.GetWhite() : textures.GetWithMips(pPostProcess->texture);
				struct PostPassData { RGTexture target, color, depth, surface; };
				graph.AddPass<PostPassData>(target.name + " Post Process", RGQueue::Graphics,
					[&](RGBuilder& builder, PostPassData& data)
					{
						data.target = builder.Write(target.pColor, RHI::ResourceState::RenderTarget);
						data.color = builder.Read(meshPass.color);
						data.depth = builder.Read(meshPass.depth);
						data.surface = builder.Read(meshPass.surface);
						builder.Read(pPostProcess->texture.empty() ? textures.GetWhite() : textures.GetWithMips(pPostProcess->texture));
					},
					[bindings, pPostPipeline](const PostPassData& data, RGContext& ctx)
					{
						RHI::CommandContext& context = ctx.GetCommandContext();
						RHI::Texture& color = ctx.Get(data.target);
						PostProcessBindings passBindings = bindings;
						passBindings.color = ctx.GetRef(data.color);
						passBindings.depth = ctx.GetRef(data.depth);
						passBindings.surface = ctx.GetRef(data.surface);
						context.SetRenderTarget(&color, nullptr);
						context.SetViewportAndScissor(0, 0, color.GetWidth(), color.GetHeight());
						context.SetPipeline(*pPostPipeline);
						context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
						context.SetBindings(passBindings);
						context.Draw(3);
					});
			}

			const bool hasPicture = target.pPicture && !target.drawLevel;
			if (hasPicture && !m_pStretchPipeline)
				InitStretch();
			struct PassData { RGTexture color, depth, hdr, picture; };
			graph.AddPass<PassData>(target.name, RGQueue::Graphics,
				[&](RGBuilder& builder, PassData& data)
				{
					data.color = builder.Write(target.pColor, RHI::ResourceState::RenderTarget);
					if (depthTest)
						data.depth = builder.Write(target.pDepth, RHI::ResourceState::DepthWrite);
					if (pSprites)
						SpriteRenderer::DeclareReads(builder, *pSprites);
					if (hasMeshes && !isPostProcessed)
						data.hdr = builder.Read(meshPass.color);
					if (hasPicture && m_pStretchPipeline)
						data.picture = builder.Read(target.pPicture);
					if (pUI)
						SpriteRenderer::DeclareReads(builder, *pUI);
				},
				[pSprites, pUI, clearColor, hasGrid, drawGrid, isPostProcessed, exposure, pTonemapPipeline = m_pTonemapPipeline, pStretchPipeline = m_pStretchPipeline,
					width = target.pColor->GetWidth(), height = target.pColor->GetHeight()](const PassData& data, RGContext& ctx)
				{
					RHI::CommandContext& context = ctx.GetCommandContext();
					RHI::Texture& color = ctx.Get(data.color);
					RHI::Texture* pDepth = data.depth.IsValid() ? &ctx.Get(data.depth) : nullptr;
					const float clear[4] = { clearColor.r, clearColor.g, clearColor.b, 1.f };
					if (!isPostProcessed)
						context.ClearColor(color, clear);
					if (data.picture.IsValid())
					{
						context.SetRenderTarget(&color, nullptr);
						context.SetViewportAndScissor(0, 0, width, height);
						StretchBindings bindings;
						bindings.picture = ctx.GetRef(data.picture);
						context.SetPipeline(*pStretchPipeline);
						context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
						context.SetBindings(bindings);
						context.Draw(3);
					}
					if (hasGrid && !pDepth)
					{
						context.SetRenderTarget(&color, nullptr);
						context.SetViewportAndScissor(0, 0, width, height);
						drawGrid(context, false);
					}
					if (data.hdr.IsValid())
					{
						context.SetRenderTarget(&color, nullptr);
						context.SetViewportAndScissor(0, 0, width, height);
						TonemapBindings bindings;
						bindings.hdr = ctx.GetRef(data.hdr);
						bindings.exposure = exposure;
						context.SetPipeline(*pTonemapPipeline);
						context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
						context.SetBindings(bindings);
						context.Draw(3);
					}
					else if (pDepth && !isPostProcessed)
						context.ClearDepth(*pDepth);
					context.SetRenderTarget(&color, pDepth);
					context.SetViewportAndScissor(0, 0, width, height);
					if (pSprites)
						SpriteRenderer::Draw(context, *pSprites);
					if (hasGrid && pDepth)
						drawGrid(context, true);
					if (pUI && !pUI->IsEmpty())
					{
						context.SetRenderTarget(&color, nullptr);
						SpriteRenderer::Draw(context, *pUI);
					}
				});
		}
	}
}
