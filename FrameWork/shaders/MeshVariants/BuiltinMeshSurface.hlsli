#include "MeshMaterialInterface.hlsli"

cbuffer MeshMaterialParameter : register(b5)
{
    float4 BaseColor;
    float4 UVTransform;
    float4 LocalQuadTransform;
    float WaveAmplitude;
    float WaveFrequency;
    float AlphaCutoff;
};

Texture2D BaseTexture : register(t0);
SamplerState LinearWrap : register(s0);

float4 EvaluateSurface(SurfaceInput input)
{
    float2 uv = ApplyMaterialUV(input.uv, UVTransform);
    return BaseTexture.Sample(LinearWrap, uv) * BaseColor * input.color;
}

float GetAlphaCutoff()
{
    return AlphaCutoff;
}
