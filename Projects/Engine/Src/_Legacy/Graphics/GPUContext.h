#pragma once

#include "Graphics/Backend/Shader.h"

namespace RS
{
	// TODO:
	// [ ] Make a DXRenderCore and use the normal RenderCore for more non-api specific data.
	// [ ] Create structs for the normal objects like VertexBuffer, IndexBuffer, Texture, Buffer, RenderTarget, etc. That internally are using the DX12 objects.
	// [ ] Create a global root signature, such that we do not need to specify root index and it can instead be implied by the object type.
	// [ ] Do some reflection of the shader, might need to add some metadata for figuring out which bind point to use.

	/*
		Similar to DXGraphicsContext in that one can record commands to the GPU for the graphics pipeline.
		Difference being that we use a global root signature and should have more user friendly arguments.
	*/
	class GPUGraphicsContext
	{
	public:
		static GPUGraphicsContext Begin(const std::string& id = "");

		//void SetTexture(uint referenceIndex, Texture& texture);
		//void SetRWTexture(uint referenceIndex, Texture& texture);
		//
		//void SetVertexBuffer(uint32 slot, VertexBuffer& vertexBuffer);
		//void SetIndexBuffer(IndexBuffer& indexBuffer);

		void SetShader(const Shader& shader);

		void Draw(uint32 vertexCount, uint32 vertexStartOffset = 0u);
		void DrawIndexed(uint32 indexCount, uint32 startIndexLocation = 0u, int32 baseVertexLocation = 0);
		void DrawInstanced(uint32 vertexCountPerInstance, uint32 instanceCount = 0u, uint32 startVertexLocation = 0u, uint32 startInstanceLocation = 0u);
		void DrawIndexedInstanced(uint32 indexCountPerInstance, uint32 instanceCount, uint32 startIndexLocation, int32 baseVertexLocation, uint32 startInstanceLocation);

		void Finish();

	private:
		GPUGraphicsContext(void* pInternalContext);

	private:
		void* m_pInternalContext = nullptr;
	};
}