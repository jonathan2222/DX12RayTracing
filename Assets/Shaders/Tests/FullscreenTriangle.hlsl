// Unit test shader (UnitTests/Src/Tests/RHIGPUTests.cpp): one triangle that covers the whole target, in a solid color.

struct Constants
{
    float4 color;
};
ConstantBuffer<Constants> constants : register(b0);

float4 VertexMain(uint vertexID : SV_VertexID) : SV_POSITION
{
    // (-1,-1), (-1,3), (3,-1): covers the [-1,1] clip square.
    float2 uv = float2((vertexID << 1) & 2, vertexID & 2);
    return float4(uv * 2.0f - 1.0f, 0.0f, 1.0f);
}

float4 PixelMain() : SV_TARGET
{
    return constants.color;
}
