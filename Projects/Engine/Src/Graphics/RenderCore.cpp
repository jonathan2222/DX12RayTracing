#include "PreCompiled.h"
#include "RenderCore.h"

void RS::RenderCore::InitCommonStates()
{
    using namespace RHI;

    // Samplers
    SamplerLinearWrap = SamplerDesc::Create(SamplerDesc::Filter::Linear, SamplerDesc::AddressMode::Wrap);
    SamplerLinearClamp = SamplerDesc::Create(SamplerDesc::Filter::Linear, SamplerDesc::AddressMode::Clamp);
    SamplerPointClamp = SamplerDesc::Create(SamplerDesc::Filter::Point, SamplerDesc::AddressMode::Clamp);
    SamplerLinearBorder = SamplerDesc::Create(SamplerDesc::Filter::Linear, SamplerDesc::AddressMode::Border);
    SamplerLinearBorder.SetBorderColor(0.f, 0.f, 0.f, 0.f);
    SamplerPointBorder = SamplerDesc::Create(SamplerDesc::Filter::Point, SamplerDesc::AddressMode::Border);
    SamplerPointBorder.SetBorderColor(0.f, 0.f, 0.f, 0.f);

    // Rasterizers
    RasterizerDefault = RasterizerState{};
    RasterizerDefaultMSAA = RasterizerDefault;
    RasterizerDefaultMSAA.multisampleEnabled = true;

    RasterizerDefaultCW = RasterizerDefault;
    RasterizerDefaultCW.winding = RasterizerState::Winding::CW;

    RasterizerDefaultCWMSAA = RasterizerDefaultCW;
    RasterizerDefaultCWMSAA.multisampleEnabled = true;

    RasterizerTwoSided = RasterizerDefault;
    RasterizerTwoSided.cullMode = RasterizerState::CullMode::None;

    RasterizerTwoSidedMSAA = RasterizerTwoSided;
    RasterizerTwoSidedMSAA.multisampleEnabled = true;

    // Depth stencil (reversed depth)
    DepthStateDisabled = DepthStencilState{};

    DepthStateReadWrite = DepthStateDisabled;
    DepthStateReadWrite.depthEnabled = true;
    DepthStateReadWrite.depthWriteEnabled = true;
    DepthStateReadWrite.depthFunc = ComparisonFunc::GreaterEqual;

    DepthStateReadOnly = DepthStateReadWrite;
    DepthStateReadOnly.depthWriteEnabled = false;

    DepthStateReadOnlyReversed = DepthStateReadOnly;
    DepthStateReadOnlyReversed.depthFunc = ComparisonFunc::Less;

    DepthStateTestEqual = DepthStateReadOnly;
    DepthStateTestEqual.depthFunc = ComparisonFunc::Equal;

    // Blend
    BlendState::RenderTarget target;
    target.enableBlend = false;
    target.srcBlend = Blend::SrcAlpha;
    target.destBlend = Blend::InvSrcAlpha;
    target.blendOp = BlendOp::Add;
    target.srcBlendAlpha = Blend::One;
    target.destBlendAlpha = Blend::InvSrcAlpha;
    target.blendOpAlpha = BlendOp::Add;
    target.writeMask = ColorWriteMask::None;

    auto Make = [](const BlendState::RenderTarget& rt) { BlendState state; state.SetAll(rt); return state; };

    BlendNoColorWrite = Make(target);

    target.writeMask = ColorWriteMask::All;
    BlendDisable = Make(target);

    target.enableBlend = true;
    BlendTraditional = Make(target);

    target.srcBlend = Blend::One;
    BlendPreMultiplied = Make(target);

    target.destBlend = Blend::One;
    BlendAdditive = Make(target);

    target.srcBlend = Blend::SrcAlpha;
    BlendTraditionalAdditive = Make(target);
}
