#include "PreCompiled.h"
#include "Scene/SceneRenderer.h"

#include "Graphics/RenderCore.h"
#include "Profiler/Profiler.h"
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
	}

	void SceneRenderer::Render(RenderGraph& graph, const Level* pLevel, const std::vector<SceneTarget>& targets)
	{
		RS_PROFILE_SCOPE_G("Scene", "Render", 0);

		std::vector<MeshView> meshViews;
		for (const SceneTarget& target : targets)
		{
			if (pLevel && target.view && target.drawLevel)
				meshViews.push_back({ target.view->GetViewProjection(), target.view->depthSorted && target.pDepth });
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
			glm::vec3 clearColor(0.f);
			if (target.view)
				clearColor = target.view->clearColor;
			if (pLevel && target.view && target.drawLevel)
			{
				depthTest = meshViews[meshView].depthTest;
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
			struct MeshPassData { RGTexture color, depth; };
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
						context.SetRenderTarget(&color, pDepth);
						context.SetViewportAndScissor(0, 0, color.GetWidth(), color.GetHeight());
						MeshRenderer::Draw(ctx, *pMeshes);
					});
			}

			struct PassData { RGTexture color, depth, hdr; };
			graph.AddPass<PassData>(target.name, RGQueue::Graphics,
				[&](RGBuilder& builder, PassData& data)
				{
					data.color = builder.Write(target.pColor, RHI::ResourceState::RenderTarget);
					if (depthTest)
						data.depth = builder.Write(target.pDepth, RHI::ResourceState::DepthWrite);
					if (pSprites)
						SpriteRenderer::DeclareReads(builder, *pSprites);
					if (hasMeshes)
						data.hdr = builder.Read(meshPass.color);
					if (pUI)
						SpriteRenderer::DeclareReads(builder, *pUI);
				},
				[pSprites, pUI, clearColor, hasGrid, drawGrid, pTonemapPipeline = m_pTonemapPipeline, exposure = pLevel ? std::exp2(pLevel->GetSettings().lighting.exposure) : 1.f,
					width = target.pColor->GetWidth(), height = target.pColor->GetHeight()](const PassData& data, RGContext& ctx)
				{
					RHI::CommandContext& context = ctx.GetCommandContext();
					RHI::Texture& color = ctx.Get(data.color);
					RHI::Texture* pDepth = data.depth.IsValid() ? &ctx.Get(data.depth) : nullptr;
					const float clear[4] = { clearColor.r, clearColor.g, clearColor.b, 1.f };
					context.ClearColor(color, clear);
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
					else if (pDepth)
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
