#define MATERIAL_ALPHA_ONLY 1
#include "MaterialImplementation.hlsli"
#include "MeshPassVertex.hlsli"
#include "EditorSelectionId.hlsli"

void ApplySelectionAlphaMask(PixelInput input)
{
    float cutoff = GetAlphaCutoff();

    if (cutoff > 0.0f)
    {
        float alpha = EvaluateSurface(GetSurfaceInput(input)).a;
        ApplyAlphaMask(alpha, cutoff);
    }
}

uint PickingPS(PixelInput input) : SV_Target0
{
#if defined(MATERIAL_QUAD)
    if (SampleMaterialTexture(input.uv).a == 0.0f)
    {
        discard;
    }
#else
    ApplySelectionAlphaMask(input);
#endif
    return SelectionId;

}

float4 SelectionMaskPS(PixelInput input) : SV_Target0
{
#if defined(MATERIAL_QUAD)
    clip(EvaluateSurface(GetSurfaceInput(input)).a - 0.05f);
#else
    ApplySelectionAlphaMask(input);
#endif
    return float4(1.0, 1.0, 1.0, 1.0);
}
