#define MATERIAL_ALPHA_ONLY 1
#include "MaterialImplementation.hlsli"
#include "MeshPassVertex.hlsli"

void PSMain(PixelInput input)
{
    float cutoff = GetAlphaCutoff();
    
    if (cutoff > 0.0f)
    {
        float alpha = EvaluateSurface(GetSurfaceInput(input)).a;
        ApplyAlphaMask(alpha, cutoff);
    }
}
