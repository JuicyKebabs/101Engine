
#include "MeshMaterialInterface.hlsli"

#define MATERIAL_PARAMETER()

cbuffer MaterialParameters : register(b5, space0)
{
    MATERIAL_PARAMETER() float WaveAmplitude = 0.1f;
    MATERIAL_PARAMETER() float WaveFrequency = 3.0f;
    MATERIAL_PARAMETER() float WaveSpeed = 2.0f;
    MATERIAL_PARAMETER() float2 UVScrollSpeed = float2(0.1f, 0.0f);
};

MATERIAL_PARAMETER() Texture2D BaseTexture : register(t3);
SamplerState LinearWrap : register(s0);

void EvaluateVertex(inout MaterialVertex vertex)
{
    float phase = vertex.positionOS.x * WaveFrequency - time * WaveSpeed;
    vertex.positionOS.y += WaveAmplitude * sin(phase);
}

float4 EvaluateSurface(SurfaceInput input)
{
    float2 uv = input.uv + time * UVScrollSpeed;
    return BaseTexture.Sample(LinearWrap, uv);
}

float GetAlphaCutoff()
{
    return 0.0f;
}
