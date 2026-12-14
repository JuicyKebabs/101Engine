float3 EvaluateLighting(float3 baseColor, SurfaceInput input)
{
    return EvaluateLambertLighting(baseColor, input.worldPosition, input.worldNormal);
}
