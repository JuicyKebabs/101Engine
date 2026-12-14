#include "Common.hlsli"

#include "MaterialParams.hlsli"

Texture2D BaseTexture : register(t0);
SamplerState LinearWrap : register(s0);
float4 main(PixelInput input) : SV_TARGET
{
    float4 base = BaseTexture.Sample(LinearWrap, input.uv) * BaseColor * input.color;
    return float4(EvaluateLambertLighting(base.rgb, input.worldPosition, input.normal), base.a);
}
