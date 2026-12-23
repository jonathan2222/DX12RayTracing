#include "PreCompiled.h"
#include "Scene/GridRenderer.h"

#include "Graphics/RenderCore.h"

namespace RS
{
	namespace
	{
		// What Grid.rshader reads.
		struct GridBindings : public RHI::ShaderBindings
		{
			RSE_SCALAR_BINDING(glm::vec4, depthFromView);
			// The ray of the pixel (0, 0), and how it changes per pixel to the right and down.
			RSE_SCALAR_BINDING(glm::vec3, rayOrigin);
			RSE_SCALAR_BINDING(glm::vec3, rayOriginX);
			RSE_SCALAR_BINDING(glm::vec3, rayOriginY);
			RSE_SCALAR_BINDING(glm::vec3, rayDirection);
			RSE_SCALAR_BINDING(glm::vec3, rayDirectionX);
			RSE_SCALAR_BINDING(glm::vec3, rayDirectionY);
			RSE_SCALAR_BINDING(glm::vec3, axisU);
			RSE_SCALAR_BINDING(glm::vec3, axisV);
			RSE_SCALAR_BINDING(glm::vec3, colorU);
			RSE_SCALAR_BINDING(glm::vec3, colorV);
			RSE_SCALAR_BINDING(glm::vec3, colorUp);
			RSE_SCALAR_BINDING(float, nearDepth);
			// How large a pixel is, facing the camera.
			RSE_SCALAR_BINDING(float, unitsPerPixelAtDepth0);
			RSE_SCALAR_BINDING(float, unitsPerPixelPerDepth);
			RSE_SCALAR_BINDING(bool, isUpAxis);
		};

		glm::vec3 GetAxisColor(const glm::vec3& axis)
		{
			const glm::vec3 a = glm::abs(axis);
			return a.x * glm::vec3(0.86f, 0.25f, 0.25f) + a.y * glm::vec3(0.3f, 0.8f, 0.3f) + a.z * glm::vec3(0.3f, 0.45f, 0.95f);
		}
	}

	void GridRenderer::Init(Format colorFormat, Format depthFormat)
	{
		m_IsInitialized = true;
		RHI::Device* pDevice = RHI::GetDevice();
		RHI::ShaderDesc shaderDesc;
		shaderDesc.path = "Grid.rshader";
		shaderDesc.bindings = &RHI::ShaderBindingLayout::Get<GridBindings>();
		shaderDesc.isInternalPath = true;
		shaderDesc.typeFlags = ShaderTypeFlag::Pixel | ShaderTypeFlag::Vertex;
		RHI::GraphicsPipelineDesc pipelineDesc;
		pipelineDesc.name = "Grid Pipeline";
		pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
		pipelineDesc.blendState = RenderCore::BlendTraditional;
		pipelineDesc.depthStencilState = RenderCore::DepthStateDisabled;
		pipelineDesc.rasterizerState = RenderCore::RasterizerTwoSided;
		pipelineDesc.renderTargetFormats = { colorFormat };
		if (pipelineDesc.shader)
			m_pPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		if (depthFormat != Format::UNKNOWN)
		{
			shaderDesc.defines = { "GRID_DEPTH" };
			pipelineDesc.name = "Grid Pipeline (Depth)";
			pipelineDesc.shader = pDevice->CreateShader(shaderDesc);
			pipelineDesc.depthStencilState = RenderCore::DepthStateReadOnly;
			pipelineDesc.depthStencilFormat = depthFormat;
			if (pipelineDesc.shader)
				m_pDepthPipeline = pDevice->CreateGraphicsPipeline(pipelineDesc);
		}
		if (!m_pPipeline || (depthFormat != Format::UNKNOWN && !m_pDepthPipeline))
			RS_LOG_ERROR("GridRenderer: failed to create the pipelines from '{}'. The grid will not render.", shaderDesc.path);
	}

	void GridRenderer::Release()
	{
		m_pPipeline.reset();
		m_pDepthPipeline.reset();
		m_IsInitialized = false;
	}

	void GridRenderer::Draw(RHI::CommandContext& context, const SceneGrid& grid, const SceneView& view, uint32 width, uint32 height, bool depthTest) const
	{
		const RHI::Ref<RHI::GraphicsPipeline>& pPipeline = depthTest ? m_pDepthPipeline : m_pPipeline;
		if (!pPipeline || width == 0 || height == 0)
			return;

		const glm::mat4& p = view.projection;
		const glm::mat4 toWorld = glm::inverse(view.view);
		const glm::vec3 right(toWorld[0]), up(toWorld[1]), back(toWorld[2]), position(toWorld[3]);
		const glm::vec2 ndcPerPixel(2.f / (float)width, -2.f / (float)height);
		const glm::vec2 viewPerPixel = ndcPerPixel / glm::vec2(p[0][0], p[1][1]);

		GridBindings bindings;
		bindings.depthFromView = glm::vec4(p[2][2], p[3][2], p[2][3], p[3][3]);

		const bool isOrthographic = p[3][3] != 0.f;
		if (isOrthographic)
		{
			const glm::vec2 corner = (glm::vec2(-1.f, 1.f) - glm::vec2(p[3][0], p[3][1])) / glm::vec2(p[0][0], p[1][1]);
			bindings.rayOrigin = position + right * corner.x + up * corner.y;
			bindings.rayOriginX = right * viewPerPixel.x;
			bindings.rayOriginY = up * viewPerPixel.y;
			bindings.rayDirection = -back;
			bindings.rayDirectionX = glm::vec3(0.f);
			bindings.rayDirectionY = glm::vec3(0.f);
		}
		else
		{
			const glm::vec2 corner = (glm::vec2(-1.f, 1.f) + glm::vec2(p[2][0], p[2][1])) / glm::vec2(p[0][0], p[1][1]);
			bindings.rayOrigin = position;
			bindings.rayOriginX = glm::vec3(0.f);
			bindings.rayOriginY = glm::vec3(0.f);
			bindings.rayDirection = right * corner.x + up * corner.y - back;
			bindings.rayDirectionX = right * viewPerPixel.x;
			bindings.rayDirectionY = up * viewPerPixel.y;
		}
		bindings.axisU = grid.axisU;
		bindings.axisV = grid.axisV;
		bindings.colorU = GetAxisColor(grid.axisU);
		bindings.colorV = GetAxisColor(grid.axisV);
		bindings.colorUp = GetAxisColor(glm::cross(grid.axisU, grid.axisV));
		// Where the depth is 1 (it is reversed).
		bindings.nearDepth = (p[3][2] - p[3][3]) / (p[2][2] - p[2][3]);
		const float pixelSize = std::abs(viewPerPixel.y);
		bindings.unitsPerPixelAtDepth0 = isOrthographic ? pixelSize : 0.f;
		bindings.unitsPerPixelPerDepth = isOrthographic ? 0.f : pixelSize;

		context.SetPipeline(*pPipeline);
		context.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);
		for (const bool isUpAxis : { false, true })
		{
			if (isUpAxis && !grid.showUpAxis)
				continue;
			bindings.isUpAxis = isUpAxis;
			context.SetBindings(bindings);
			context.Draw(3);
		}
	}
}
