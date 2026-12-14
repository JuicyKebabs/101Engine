#include "MeshMaterialInterface.hlsli"

#if MATERIAL_LIT && !defined(MATERIAL_ALPHA_ONLY)
#include "MeshLighting.hlsli"
#endif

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
#if defined(MATERIAL_ALPHA_ONLY)
    return float4(0, 0, 0, SampleMaterialTexture(input.uv).a * BaseColor.a * input.color.a);
#else
    float4 surface = SampleMaterialTexture(input.uv) * BaseColor * input.color;
#if MATERIAL_LIT
    surface.rgb = EvaluateLighting(surface.rgb, input);
#endif
    return surface;
#endif
}

float GetAlphaCutoff()
{
    return AlphaCutoff;
}
