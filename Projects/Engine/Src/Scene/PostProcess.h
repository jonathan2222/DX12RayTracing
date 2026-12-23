#pragma once

#include "Graphics/RHI/RHI.h"

#include <string>
#include <vector>

namespace RS
{
	/*
		A game's own look: a shader that makes the picture of the meshes, instead of Tonemap.rshader. A module registers its
		effects in RegisterSystems, and the first enabled Post Process component of the level chooses one:

			PostProcesses::Register("Ink", "Ink.rshader");			// In the Shaders folder of the game.

		The shader has a VertexMain that covers the target with three vertices, and a PixelMain. It gets PostProcessBindings:

			bindings PostProcessBindings
			{
				Texture2D<float4> color;		// The lit meshes: linear, HDR. Alpha is that of the Mesh's color, and 0 without a mesh.
				Texture2D<float> depth;			// 1 is near, and 0 is far or no mesh.
				Texture2D<float4> surface;		// The normal in the world in xy (see below), and the UV of the mesh in zw.
				Texture2D<float4> picture;		// The component's texture. White without one.
			}

		It writes every pixel, as shown (sRGB). Sprites, text and the UI are drawn over it. It is only for views with depth, not
		for the 2D ones. The normal is octahedral: Mesh.rshader has EncodeNormal, and this is the way back:

			float3 n = float3(e, 1.0 - abs(e.x) - abs(e.y));
			const float t = saturate(-n.z);
			n.xy += n.xy >= 0.0 ? -t : t;
			return normalize(n);
	*/
	struct PostProcessBindings : public RHI::ShaderBindings
	{
		RSE_TEXTURE_BINDING(color);
		RSE_TEXTURE_BINDING(depth);
		RSE_TEXTURE_BINDING(surface);
		RSE_TEXTURE_BINDING(picture);
		RSE_SCALAR_BINDING(glm::mat4, viewProjection);
		RSE_SCALAR_BINDING(glm::mat4, inverseViewProjection);	// From a position on the screen, with depth, to the world.
		RSE_SCALAR_BINDING(glm::vec4, eye);						// xyz: where the camera is.
		RSE_SCALAR_BINDING(glm::vec4, forward);					// xyz: where it looks.
		RSE_SCALAR_BINDING(glm::vec4, clearColor);				// Of the camera.
		RSE_SCALAR_BINDING(glm::vec4, parametersA);				// Of the component. What they mean is up to the shader.
		RSE_SCALAR_BINDING(glm::vec4, parametersB);
		RSE_SCALAR_BINDING(glm::vec4, parametersC);
		RSE_SCALAR_BINDING(glm::vec4, parametersD);
		RSE_SCALAR_BINDING(glm::vec2, size);					// Of the picture, in pixels.
		RSE_SCALAR_BINDING(float, exposure);					// What to multiply 'color' with.
	};

	class PostProcesses
	{
	public:
		struct Effect
		{
			std::string name;
			std::string shader;
			bool		isInternal = false;	// The shader is the engine's.
		};

		// A name that is registered again gets the new shader. The pipelines are made in the next SceneRenderer::Render, all of
		// them, so they are in a packaged game's shaders.
		static void Register(const std::string& name, const std::string& shader, bool isInternal = false);
		static const std::vector<Effect>& GetAll();
		static void Reset();
		// Another number each time the effects change.
		static uint32 GetVersion();
	};
}
