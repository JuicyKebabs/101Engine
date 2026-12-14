#include "MaterialImplementation.hlsli"
#include "MeshPassVertex.hlsli"

float4 PSMain(PixelInput input) : SV_Target
{
    float4 surface = EvaluateSurface(GetSurfaceInput(input));
    ApplyAlphaMask(surface.a, GetAlphaCutoff());
    return surface;
}
