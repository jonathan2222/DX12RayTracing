// Sprites of a level (Scene/SpriteRenderer.cpp). Vertices are in world space; one draw per run of sprites that share a
// texture. The same shader is used with and without a depth test.

struct ViewData
{
    float4x4 viewProjection;
};

ConstantBuffer<ViewData> viewData : register(b0, space0);
Texture2D spriteTexture : register(t0, space0);
SamplerState linearSampler : register(s0, space0);

struct PSInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
    float2 uv : UV;
};

PSInput VertexMain(float3 position : POSITION, float4 color : COLOR, float2 uv : UV)
{
    PSInput result;
    result.position = mul(viewData.viewProjection, float4(position, 1.0)); // Row-major packing: the CPU transposes.
    result.color = color;
    result.uv = uv;
    return result;
}

float4 PixelMain(PSInput input) : SV_TARGET
{
    float4 color = spriteTexture.Sample(linearSampler, input.uv) * input.color;
    clip(color.a - 1.0 / 255.0); // Fully transparent pixels write no depth, so sprites behind them still show.
    return color;
}
