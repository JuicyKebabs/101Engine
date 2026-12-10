#include "MaterialImplementation.hlsli"
#include "MeshPassVertex.hlsli"

#if MATERIAL_LIT
#include "MeshLighting.hlsli"
#endif

float4 PSMain(PixelInput input) : SV_Target
{
    float4 surface = EvaluateSurface(GetSurfaceInput(input));
    ApplyAlphaMask(surface.a, GetAlphaCutoff());
    
#if MATERIAL_LIT
    surface.rgb = EvaluateLighting(surface.rgb, input);
#endif
    
    return surface;
}