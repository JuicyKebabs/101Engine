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
    ApplySelectionAlphaMask(input);
    return SelectionId;
}

float4 SelectionMaskPS(PixelInput input) : SV_Target0
{
    ApplySelectionAlphaMask(input);
    return float4(1.0, 1.0, 1.0, 1.0);
}