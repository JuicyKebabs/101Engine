#include "MeshMaterialInterface.hlsli"

Texture2D BaseTexture : register(t0);
SamplerState LinearWrap : register(s0);

void EvaluateVertex(inout MaterialVertex vertex)
{
}

float4 EvaluateSurface(SurfaceInput input)
{
    return BaseTexture.Sample(LinearWrap, input.uv);
}

float GetAlphaCutoff()
{
    return 0.0f;
}
