#include "PreCompiled.h"
#include "Scene/SceneRenderer.h"

#include "Profiler/Profiler.h"

namespace RS
{
	void SceneRenderer::Init(Format colorFormat, Format depthFormat)
	{
		m_SpriteRenderer.Init(colorFormat, depthFormat);
		m_MeshRenderer.Init(colorFormat, depthFormat);
	}

	void SceneRenderer::Release()
	{
		m_SpriteRenderer.Release();
		m_MeshRenderer.Release();
	}

	void SceneRenderer::Render(RenderGraph& graph, const Level* pLevel, const std::vector<SceneTarget>& targets)
	{
		RS_PROFILE_SCOPE_G("Scene", "Render", 0);

		std::vector<MeshView> meshViews;
		for (const SceneTarget& target : targets)
		{
			if (pLevel && target.view)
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
				if (pLevel && target.view)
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
			if (pLevel && target.view)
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

			struct PassData { RGTexture color, depth; };
			graph.AddPass<PassData>(target.name, RGQueue::Graphics,
				[&](RGBuilder& builder, PassData& data)
				{
					data.color = builder.Write(target.pColor, RHI::ResourceState::RenderTarget);
					if (depthTest)
						data.depth = builder.Write(target.pDepth, RHI::ResourceState::DepthWrite);
					if (pSprites)
						SpriteRenderer::DeclareReads(builder, *pSprites);
					if (pMeshes)
						MeshRenderer::DeclareReads(builder, *pMeshes);
				},
				[pSprites, pMeshes, clearColor, width = target.pColor->GetWidth(), height = target.pColor->GetHeight()](const PassData& data, RGContext& ctx)
				{
					RHI::CommandContext& context = ctx.GetCommandContext();
					RHI::Texture& color = ctx.Get(data.color);
					RHI::Texture* pDepth = data.depth.IsValid() ? &ctx.Get(data.depth) : nullptr;
					const float clear[4] = { clearColor.r, clearColor.g, clearColor.b, 1.f };
					context.ClearColor(color, clear);
					if (pDepth)
						context.ClearDepth(*pDepth);
					context.SetRenderTarget(&color, pDepth);
					context.SetViewportAndScissor(0, 0, width, height);
					if (pMeshes)
						MeshRenderer::Draw(ctx, *pMeshes);
					if (pSprites)
						SpriteRenderer::Draw(context, *pSprites);
				});
		}
	}
}
