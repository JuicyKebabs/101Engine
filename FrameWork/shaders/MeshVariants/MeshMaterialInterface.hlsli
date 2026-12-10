#ifndef ENGINE_MESH_MATERIAL_INTERFACE
#define ENGINE_MESH_MATERIAL_INTERFACE

#include "Common.hlsli"

struct MaterialVertex
{
    float3 positionOS;
    float3 normalOS;
    float2 uv;
    float4 color;
};

struct SurfaceInput
{
    float2 uv;
    float4 color;
};

PixelInput ProjectMaterialVertex(MaterialVertex vertex)
{
    PixelInput output;
    float4 worldPosition = mul(float4(vertex.positionOS, 1), world);
    output.position = mul(mul(worldPosition, view), projection);
    output.worldPosition = worldPosition.xyz;
    output.normal = mul(float4(vertex.normalOS, 0), normalMatrix).xyz;
    output.uv = vertex.uv;
    output.color = vertex.color * tint;
    
    return output;
}

SurfaceInput GetSurfaceInput(PixelInput pixel)
{
    SurfaceInput input;
    input.uv = pixel.uv;
    input.color = pixel.color;
    
    return input;
}

void ApplyAlphaMask(float alpha, float cutoff)
{
    if (cutoff > 0.0f)
    {
        clip(alpha - cutoff);
    }
}

#endif