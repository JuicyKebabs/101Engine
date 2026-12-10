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

float4 SampleMaterialTexture(float2 uv)
{
    return BaseTexture.Sample(LinearWrap, ApplyMaterialUV(uv, UVTransform));
}

float4 EvaluateSurface(SurfaceInput input)
{
    return SampleMaterialTexture(input.uv) * BaseColor * input.color;
}

float GetAlphaCutoff()
{
    return AlphaCutoff;
}
