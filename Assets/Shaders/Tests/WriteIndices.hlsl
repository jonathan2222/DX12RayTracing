// Unit test shader (UnitTests/Src/Tests/RHIGPUTests.cpp): output[i] = i * multiplier.

struct Constants
{
    uint count;
    uint multiplier;
};
ConstantBuffer<Constants> constants : register(b0);
RWStructuredBuffer<uint> output : register(u0);

[numthreads(64, 1, 1)]
void ComputeMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x < constants.count)
        output[id.x] = id.x * constants.multiplier;
}
